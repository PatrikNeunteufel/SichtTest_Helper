// Interface S (sichttest_control.h) and protocol P on the channel.
//
// One thread per session: it connects, exchanges hello/welcome and then reads
// messages of the tester. It puts calls into a queue; they are carried out only in
// sts_pump(), that is in the thread of the application (specification §3).

#include "sichttest_control.h"

#include "Json.hpp"
#include "Channel.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <atomic>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct sts_reply
{
    std::string text;
};

namespace
{
    using sts::ChannelStatus;
    namespace json = sts::json;

    struct Action
    {
        std::string name;
        std::string description;
        std::string parameters;
        uint32_t flags = 0;
        sts_callback callback = nullptr;
        void* user = nullptr;
        bool reported = false;
    };

    struct Call
    {
        std::string id;          // raw text, goes into the reply unchanged
        std::string action;
        std::string arguments;   // raw text of the JSON object
    };

    // Reason why sts_open() failed — then there is no session that could hold it.
    thread_local std::string t_openError;

    std::string utf8(const std::wstring& w)
    {
        if (w.empty()) return {};
        const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
        std::string s(static_cast<size_t>(n), '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
        return s;
    }

    std::wstring environment(const wchar_t* name)
    {
        wchar_t buffer[32768];
        const DWORD n = GetEnvironmentVariableW(name, buffer, 32768);
        return n > 0 && n < 32768 ? std::wstring(buffer, n) : std::wstring();
    }

    // The same name as ChannelServer::channelName() in the tester. SICHTTEST_CHANNEL
    // replaces it (development and self-test); up to v0.4.0 it was SICHTTEST_KANAL.
    std::wstring channelName()
    {
        for (const wchar_t* variable : { L"SICHTTEST_CHANNEL", L"SICHTTEST_KANAL" })
        {
            const std::wstring named = environment(variable);
            if (!named.empty()) return named;
        }
        std::wstring name = L"sichttest-" + environment(L"USERNAME");
        for (wchar_t& c : name)
            if (c == L'\\') c = L'_';
        return name;
    }

    std::wstring modulePath(HMODULE module)
    {
        wchar_t buffer[32768];
        const DWORD n = GetModuleFileNameW(module, buffer, 32768);
        return std::wstring(buffer, n);
    }

    // Search rule §7.1: SICHTTEST_EXE, otherwise <folder of the DLL>\sichttest\Sichttest.exe.
    std::wstring testerExe()
    {
        std::wstring exe = environment(L"SICHTTEST_EXE");
        if (!exe.empty()) return exe;
        HMODULE dll = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&sts_version), &dll);
        exe = modulePath(dll);
        const size_t cut = exe.find_last_of(L"\\/");
        exe = cut == std::wstring::npos ? std::wstring() : exe.substr(0, cut + 1);
        return exe + L"sichttest\\Sichttest.exe";
    }

    bool startTester(std::string& reason)
    {
        const std::wstring exe = testerExe();
        if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES)
        {
            reason = "and Sichttest.exe is not at " + utf8(exe);
            return false;
        }
        std::wstring commandLine = L"\"" + exe + L"\" --control";
        STARTUPINFOW si{};
        si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(exe.c_str(), commandLine.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
        {
            reason = "and Sichttest.exe cannot be started (Windows error " + std::to_string(GetLastError()) + ")";
            return false;
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return true;
    }

    bool isValidName(const char* name)
    {
        if (!name || !*name) return false;
        for (const char* p = name; *p; ++p)
            if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_' || *p == '.')) return false;
        return true;
    }

    std::string toJson(const Action& a)
    {
        std::string flags;
        auto add = [&](uint32_t bit, const char* word) {
            if (!(a.flags & bit)) return;
            if (!flags.empty()) flags += ",";
            flags += json::quoted(word);
        };
        add(STS_ASKS_FIRST, "asks_first");
        add(STS_FIRST_RUN_ONLY, "first_run_only");
        add(STS_WAITS_FOR_HUMAN, "waits_for_human");
        add(STS_ENDS_APPLICATION, "ends_application");
        return "{\"name\":" + json::quoted(a.name) + ",\"description\":" + json::quoted(a.description)
             + ",\"parameters\":" + json::quoted(a.parameters) + ",\"flags\":[" + flags + "]}";
    }

    const char* statusWord(sts_status st)
    {
        switch (st)
        {
        case STS_OK: return "ok";
        case STS_UNKNOWN: return "unknown";
        case STS_INVALID: return "invalid";
        default: return "error";
        }
    }
}

struct sts_session
{
    std::string application;
    std::string version;
    std::string projectFile;

    std::mutex m;                       // protects the members below, up to endUser
    std::vector<Action> actions;
    std::deque<Call> pending;
    std::string error;
    void (*wake)(void*) = nullptr;
    void* wakeUser = nullptr;
    std::map<std::string, std::pair<bool, std::string>> states;   // last state per name
    void (*endCallback)(void*, int) = nullptr;                           // sts_on_end
    void* endUser = nullptr;

    std::atomic<int> endPending{ 0 };   // 0 nothing, 1 broken off, 2 orderly — delivered in sts_pump()
    std::string errorOut;          // what sts_last_error() returned last
    std::atomic<int> state{ STS_DISCONNECTED };
    std::atomic<bool> ending{ false };    // sts_close() is running
    std::atomic<bool> broken{ false }; // a write has failed, the connection is lost
    std::atomic<bool> inCallback{ false };

    std::mutex sendMutex;              // protects writing and the opening/closing of the channel
    sts::Channel channel;
    std::thread worker;
};

namespace
{
    void setError(sts_session* s, const std::string& text)
    {
        const std::lock_guard<std::mutex> lock(s->m);
        s->error = text;
    }

    bool send(sts_session* s, const std::string& message)
    {
        const std::lock_guard<std::mutex> lock(s->sendMutex);
        if (!s->channel.isOpen()) return false;
        if (s->channel.send(message) == ChannelStatus::Ok) return true;
        s->broken = true;
        return false;
    }

    void closeChannel(sts_session* s)
    {
        const std::lock_guard<std::mutex> lock(s->sendMutex);
        s->channel.close();
    }

    // Sends what was added since hello or the last late registration.
    void reportNewActions(sts_session* s)
    {
        std::string list;
        {
            const std::lock_guard<std::mutex> lock(s->m);
            for (Action& a : s->actions)
            {
                if (a.reported) continue;
                if (!list.empty()) list += ",";
                list += toJson(a);
                a.reported = true;
            }
        }
        if (!list.empty()) send(s, "{\"message\":\"actions\",\"actions\":[" + list + "]}");
    }

    std::string stateMessage(const std::string& name, bool standing, const std::string& text)
    {
        return "{\"message\":\"state\",\"name\":" + json::quoted(name) + ",\"standing\":" + (standing ? "true" : "false")
             + ",\"text\":" + json::quoted(text) + "}";
    }

    // After connecting: the tester learns what stands at the moment and what does not.
    void reportStates(sts_session* s)
    {
        std::vector<std::string> messages;
        {
            const std::lock_guard<std::mutex> lock(s->m);
            for (const auto& z : s->states)
                messages.push_back(stateMessage(z.first, z.second.first, z.second.second));
        }
        for (const std::string& n : messages) send(s, n);
    }

    // `nachricht` and `anwendung` are the names of P 1: a tester up to v0.4.0 reads them and refuses with
    // its reason; without them it would not recognise the message and stay silent.
    std::string hello(sts_session* s)
    {
        std::string list;
        {
            const std::lock_guard<std::mutex> lock(s->m);
            for (Action& a : s->actions)
            {
                if (!list.empty()) list += ",";
                list += toJson(a);
                a.reported = true;
            }
        }
        std::string n = "{\"message\":\"hello\",\"nachricht\":\"hallo\",\"p_min\":" + std::to_string(STS_P_MAJOR)
                      + ",\"p_max\":" + std::to_string(STS_P_MAJOR)
                      + ",\"s\":\"" + std::to_string(STS_S_MAJOR) + "." + std::to_string(STS_S_MINOR) + "\""
                      + ",\"product\":" + json::quoted(STS_PRODUCT)
                      + ",\"application\":" + json::quoted(s->application)
                      + ",\"anwendung\":" + json::quoted(s->application)
                      + ",\"version\":" + json::quoted(s->version)
                      + ",\"exe\":" + json::quoted(utf8(modulePath(nullptr)))
                      + ",\"pid\":" + std::to_string(GetCurrentProcessId());
        if (!s->projectFile.empty()) n += ",\"project_file\":" + json::quoted(s->projectFile);
        return n + ",\"actions\":[" + list + "]}";
    }

    std::string fieldText(const std::map<std::string, std::string>& fields, const char* name)
    {
        std::string text;
        const auto it = fields.find(name);
        if (it != fields.end()) json::asText(it->second, text);
        return text;
    }

    // Connect; if nobody listens, start the tester and retry for up to 10 s (§4).
    bool connect(sts_session* s)
    {
        const std::wstring name = channelName();
        bool started = false;
        const ULONGLONG until = GetTickCount64() + 10000;
        for (;;)
        {
            if (s->ending) return false;
            ChannelStatus st;
            {
                const std::lock_guard<std::mutex> lock(s->sendMutex);
                st = s->channel.connect(name, 0);
                if (st == ChannelStatus::Error) setError(s, s->channel.writeError());
            }
            if (st == ChannelStatus::Ok) return true;
            if (st == ChannelStatus::Error) return false;
            if (!started)
            {
                std::string reason;
                if (!startTester(reason))
                {
                    setError(s, "no tester is listening, " + reason);
                    return false;
                }
                started = true;
            }
            if (GetTickCount64() >= until)
            {
                setError(s, "the tester was started but is not listening after 10 s");
                return false;
            }
            Sleep(100);
        }
    }

    // Send hello and wait for welcome or rejected. Returns the new state.
    int greet(sts_session* s)
    {
        if (!send(s, hello(s)))
        {
            setError(s, "hello could not be sent");
            return STS_DISCONNECTED;
        }
        std::string text;
        const ULONGLONG until = GetTickCount64() + 5000;
        for (;;)
        {
            const ChannelStatus st = s->channel.read(text, 200);
            if (st == ChannelStatus::Ok) break;
            if (st == ChannelStatus::Timeout && GetTickCount64() < until && !s->ending) continue;
            setError(s, st == ChannelStatus::Timeout ? "the tester does not answer hello" : s->channel.readError());
            return STS_DISCONNECTED;
        }
        std::map<std::string, std::string> fields;
        json::parse(text, fields);
        const std::string message = fieldText(fields, "message");
        const bool old = message.empty();   // a tester up to v0.4.0 answers in P 1
        if (message == "rejected" || (old && fieldText(fields, "nachricht") == "abgelehnt"))
        {
            setError(s, "rejected by the tester: " + fieldText(fields, old ? "grund" : "reason"));
            return STS_REJECTED;
        }
        if (message != "welcome")
        {
            setError(s, "unexpected answer of the tester to hello");
            return STS_DISCONNECTED;
        }
        return STS_CONNECTED;
    }

    // true: the tester has said goodbye (orderly end).
    bool read(sts_session* s)
    {
        std::string text;
        while (!s->ending && !s->broken)
        {
            const ChannelStatus st = s->channel.read(text, 200);
            if (st == ChannelStatus::Timeout) continue;
            if (st != ChannelStatus::Ok)
            {
                setError(s, s->channel.readError());
                return false;
            }
            std::map<std::string, std::string> fields;
            json::parse(text, fields);
            const std::string message = fieldText(fields, "message");
            if (message == "goodbye")
            {
                setError(s, "the tester said goodbye");
                return true;
            }
            const auto id = fields.find("id");
            if (message == "call")
            {
                Call a;
                a.id = id != fields.end() ? id->second : "null";
                a.action = fieldText(fields, "action");
                const auto arg = fields.find("arguments");
                a.arguments = arg != fields.end() ? arg->second : "{}";
                void (*wake)(void*) = nullptr;
                void* user = nullptr;
                {
                    const std::lock_guard<std::mutex> lock(s->m);
                    s->pending.push_back(std::move(a));
                    wake = s->wake;
                    user = s->wakeUser;
                }
                if (wake) wake(user);
                continue;
            }
            // §5: an unknown message is answered, never met with an abort.
            send(s, std::string("{\"message\":\"reply\"") + (id != fields.end() ? ",\"id\":" + id->second : "")
                         + ",\"status\":\"unknown\",\"text\":"
                         + json::quoted("unknown message: " + message) + "}");
        }
        return false;
    }

    void run(sts_session* s)
    {
        int state = STS_DISCONNECTED;
        int ending = 0;   // 1 broken off, 2 orderly: an existing connection has ended
        if (connect(s))
        {
            state = greet(s);
            if (state == STS_CONNECTED)
            {
                s->state = STS_CONNECTED;
                reportNewActions(s);
                reportStates(s);
                const bool orderly = read(s);
                if (!s->ending) ending = orderly ? 2 : 1;   // not for our own sts_close()
                state = STS_DISCONNECTED;
            }
        }
        closeChannel(s);
        void (*wake)(void*) = nullptr;
        void* user = nullptr;
        {
            const std::lock_guard<std::mutex> lock(s->m);
            s->pending.clear();
            wake = s->wake;
            user = s->wakeUser;
        }
        s->state = state;
        if (ending != 0)
        {
            // Delivered in the thread of the application: sts_pump() calls the callback of sts_on_end.
            s->endPending = ending;
            if (wake) wake(user);
        }
    }
}

extern "C" {

void sts_version(uint16_t* s_major, uint16_t* s_minor, uint16_t* p_major_min, uint16_t* p_major_max,
                 const char** product)
{
    if (s_major) *s_major = STS_S_MAJOR;
    if (s_minor) *s_minor = STS_S_MINOR;
    if (p_major_min) *p_major_min = STS_P_MAJOR;
    if (p_major_max) *p_major_max = STS_P_MAJOR;
    if (product) *product = STS_PRODUCT;
}

sts_status sts_open(const sts_config* k, sts_session** s)
{
    try
    {
        t_openError.clear();
        if (s) *s = nullptr;
        if (!k || !s || k->size < sizeof(sts_config) || !k->application || !*k->application)
        {
            t_openError = "sts_open: the configuration is missing or names no application";
            return STS_INVALID;
        }
        if (k->s_major != STS_S_MAJOR || k->s_minor > STS_S_MINOR)
        {
            t_openError = "interface S does not fit: the application is compiled with " + std::to_string(k->s_major) + "."
                           + std::to_string(k->s_minor) + ", the DLL offers " + std::to_string(STS_S_MAJOR)
                           + "." + std::to_string(STS_S_MINOR);
            return STS_INCOMPATIBLE;
        }
        auto* fresh = new sts_session;
        fresh->application = k->application;
        fresh->version = k->version ? k->version : "";
        fresh->projectFile = k->project_file ? k->project_file : "";
        *s = fresh;
        return STS_OK;
    }
    catch (...)
    {
        return STS_ERROR;
    }
}

sts_status sts_register_action(sts_session* s, const sts_action* a)
{
    try
    {
        if (!s) return STS_INVALID;
        if (!a || a->size < sizeof(sts_action) || !a->callback || !isValidName(a->name))
        {
            setError(s, "sts_register_action: name only from [a-z0-9_.]; callback and size must be set");
            return STS_INVALID;
        }
        const bool both = (a->flags & STS_ASKS_FIRST) && (a->flags & STS_WAITS_FOR_HUMAN);
        {
            const std::lock_guard<std::mutex> lock(s->m);
            bool duplicate = false;
            for (const Action& existing : s->actions) duplicate = duplicate || existing.name == a->name;
            if (duplicate || both)
            {
                s->error = duplicate ? std::string("action already registered: ") + a->name
                                    : std::string("action carries STS_ASKS_FIRST and STS_WAITS_FOR_HUMAN at once: ")
                                          + a->name;
                return STS_INVALID;
            }
            Action fresh;
            fresh.name = a->name;
            fresh.description = a->description ? a->description : "";
            fresh.parameters = a->parameters ? a->parameters : "";
            fresh.flags = a->flags;
            fresh.callback = a->callback;
            fresh.user = a->user;
            s->actions.push_back(std::move(fresh));
        }
        if (s->state == STS_CONNECTED) reportNewActions(s);
        return STS_OK;
    }
    catch (...)
    {
        return STS_ERROR;
    }
}

void sts_set_waker(sts_session* s, void (*wake)(void* user), void* user)
{
    if (!s) return;
    const std::lock_guard<std::mutex> lock(s->m);
    s->wake = wake;
    s->wakeUser = user;
}

sts_status sts_connect(sts_session* s)
{
    try
    {
        if (!s) return STS_INVALID;
        const int z = s->state;
        if (z == STS_CONNECTING || z == STS_CONNECTED) return STS_OK;
        if (s->worker.joinable()) s->worker.join();
        s->ending = false;
        s->broken = false;
        s->state = STS_CONNECTING;
        s->worker = std::thread(run, s);
        return STS_OK;
    }
    catch (...)
    {
        s->state = STS_DISCONNECTED;
        return STS_ERROR;
    }
}

int sts_pump(sts_session* s)
{
    if (!s) return 0;
    // At most one callback at a time: a call from within a callback carries out nothing.
    if (s->inCallback.exchange(true)) return 0;
    int count = 0;
    try
    {
        // The end of the connection, once per end.
        const int ending = s->endPending.exchange(0);
        if (ending != 0)
        {
            void (*callback)(void*, int) = nullptr;
            void* user = nullptr;
            {
                const std::lock_guard<std::mutex> lock(s->m);
                callback = s->endCallback;
                user = s->endUser;
            }
            if (callback)
            {
                try
                {
                    callback(user, ending == 2 ? 1 : 0);
                }
                catch (...)
                {
                }
            }
        }
        for (;;)
        {
            Call call;
            sts_callback callback = nullptr;
            void* user = nullptr;
            {
                const std::lock_guard<std::mutex> lock(s->m);
                if (s->pending.empty()) break;
                call = std::move(s->pending.front());
                s->pending.pop_front();
                for (const Action& a : s->actions)
                    if (a.name == call.action) { callback = a.callback; user = a.user; }
            }
            sts_reply answer;
            sts_status st = STS_UNKNOWN;
            if (!callback) answer.text = "the application does not know this action: " + call.action;
            else
            {
                try
                {
                    st = callback(user, call.action.c_str(), call.arguments.c_str(), &answer);
                }
                catch (...)
                {
                    st = STS_ERROR;
                    answer.text = "exception in the callback of the action";
                }
            }
            send(s, "{\"message\":\"reply\",\"id\":" + call.id + ",\"status\":\"" + statusWord(st)
                         + "\",\"text\":" + json::quoted(answer.text) + "}");
            ++count;
        }
    }
    catch (...)
    {
    }
    s->inCallback = false;
    return count;
}

void sts_set_reply_text(sts_reply* answer, const char* text)
{
    try
    {
        if (answer) answer->text = text ? text : "";
    }
    catch (...)
    {
    }
}

sts_status sts_notify(sts_session* s, const char* text)
{
    try
    {
        if (!s) return STS_INVALID;
        if (s->state != STS_CONNECTED) return STS_NO_TESTER;
        return send(s, "{\"message\":\"notice\",\"text\":" + json::quoted(text ? text : "") + "}") ? STS_OK
                                                                                                         : STS_ERROR;
    }
    catch (...)
    {
        return STS_ERROR;
    }
}

sts_status sts_report_state(sts_session* s, const char* name, int standing, const char* text)
{
    try
    {
        if (!s) return STS_INVALID;
        if (!isValidName(name))
        {
            setError(s, "sts_report_state: name only from [a-z0-9_.]");
            return STS_INVALID;
        }
        const std::string t = text ? text : "";
        {
            const std::lock_guard<std::mutex> lock(s->m);
            s->states[name] = { standing != 0, t };
        }
        // Without a connection it is only remembered; it is sent after connecting.
        if (s->state == STS_CONNECTED) send(s, stateMessage(name, standing != 0, t));
        return STS_OK;
    }
    catch (...)
    {
        return STS_ERROR;
    }
}

void sts_on_end(sts_session* s, void (*ending)(void* user, int orderly), void* user)
{
    if (!s) return;
    const std::lock_guard<std::mutex> lock(s->m);
    s->endCallback = ending;
    s->endUser = user;
}

int sts_state(sts_session* s)
{
    return s ? s->state.load() : STS_DISCONNECTED;
}

const char* sts_last_error(sts_session* s)
{
    if (!s) return t_openError.c_str();
    try
    {
        const std::lock_guard<std::mutex> lock(s->m);
        s->errorOut = s->error;
    }
    catch (...)
    {
    }
    return s->errorOut.c_str();
}

void sts_close(sts_session* s)
{
    if (!s) return;
    if (s->state == STS_CONNECTED) send(s, "{\"message\":\"goodbye\"}");
    s->ending = true;
    if (s->worker.joinable()) s->worker.join();
    delete s;
}

} // extern "C"
