// Interface S (sichttest_steuerung.h) and protocol P on the channel.
//
// One thread per session: it connects, exchanges hallo/willkommen and then reads
// messages of the tester. It puts calls into a queue; they are carried out only in
// sts_pumpe(), that is in the thread of the application (specification §3).

#include "sichttest_steuerung.h"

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

struct sts_antwort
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
        std::string beschreibung;
        std::string parameter;
        uint32_t schalter = 0;
        sts_rueckruf rueckruf = nullptr;
        void* nutzer = nullptr;
        bool reported = false;
    };

    struct Call
    {
        std::string id;          // raw text, goes into the reply unchanged
        std::string action;
        std::string arguments;   // raw text of the JSON object
    };

    // Reason why sts_oeffne() failed — then there is no session that could hold it.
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
                           reinterpret_cast<LPCWSTR>(&sts_fassung), &dll);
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
            reason = "und Sichttest.exe liegt nicht unter " + utf8(exe);
            return false;
        }
        std::wstring commandLine = L"\"" + exe + L"\" --control";
        STARTUPINFOW si{};
        si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(exe.c_str(), commandLine.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
        {
            reason = "und Sichttest.exe lässt sich nicht starten (Windows-Fehler " + std::to_string(GetLastError()) + ")";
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
        std::string schalter;
        auto add = [&](uint32_t bit, const char* word) {
            if (!(a.schalter & bit)) return;
            if (!schalter.empty()) schalter += ",";
            schalter += json::quoted(word);
        };
        add(STS_FRAGT_NACH, "fragt_nach");
        add(STS_NUR_ERSTLAUF, "nur_erstlauf");
        add(STS_WARTET_AUF_MENSCH, "wartet_auf_mensch");
        add(STS_BEENDET_ANWENDUNG, "beendet_anwendung");
        return "{\"name\":" + json::quoted(a.name) + ",\"beschreibung\":" + json::quoted(a.beschreibung)
             + ",\"parameter\":" + json::quoted(a.parameter) + ",\"schalter\":[" + schalter + "]}";
    }

    const char* statusWord(sts_status st)
    {
        switch (st)
        {
        case STS_OK: return "ok";
        case STS_UNBEKANNT: return "unbekannt";
        case STS_UNGUELTIG: return "ungueltig";
        default: return "fehler";
        }
    }
}

struct sts_sitzung
{
    std::string anwendung;
    std::string version;
    std::string projectFile;

    std::mutex m;                       // protects the members below, up to endUser
    std::vector<Action> actions;
    std::deque<Call> pending;
    std::string error;
    void (*wake)(void*) = nullptr;
    void* wakeUser = nullptr;
    std::map<std::string, std::pair<bool, std::string>> states;   // S 1.1: last state per name
    void (*endCallback)(void*, int) = nullptr;                           // S 1.1: sts_bei_ende
    void* endUser = nullptr;

    std::atomic<int> endPending{ 0 };   // 0 nothing, 1 broken off, 2 orderly — delivered in sts_pumpe()
    std::string errorOut;          // what sts_letzter_fehler() returned last
    std::atomic<int> state{ STS_GETRENNT };
    std::atomic<bool> ending{ false };    // sts_schliesse() is running
    std::atomic<bool> broken{ false }; // a write has failed, the connection is lost
    std::atomic<bool> inCallback{ false };

    std::mutex sendMutex;              // protects writing and the opening/closing of the channel
    sts::Channel channel;
    std::thread worker;
};

namespace
{
    void setError(sts_sitzung* s, const std::string& text)
    {
        const std::lock_guard<std::mutex> lock(s->m);
        s->error = text;
    }

    bool send(sts_sitzung* s, const std::string& message)
    {
        const std::lock_guard<std::mutex> lock(s->sendMutex);
        if (!s->channel.isOpen()) return false;
        if (s->channel.send(message) == ChannelStatus::Ok) return true;
        s->broken = true;
        return false;
    }

    void closeChannel(sts_sitzung* s)
    {
        const std::lock_guard<std::mutex> lock(s->sendMutex);
        s->channel.close();
    }

    // Sends what was added since hallo or the last late registration.
    void reportNewActions(sts_sitzung* s)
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
        if (!list.empty()) send(s, "{\"nachricht\":\"aktionen\",\"aktionen\":[" + list + "]}");
    }

    std::string stateMessage(const std::string& name, bool standing, const std::string& text)
    {
        return "{\"nachricht\":\"zustand\",\"name\":" + json::quoted(name) + ",\"steht\":" + (standing ? "true" : "false")
             + ",\"text\":" + json::quoted(text) + "}";
    }

    // After connecting: the tester learns what stands at the moment and what does not (P 1.1).
    void reportStates(sts_sitzung* s)
    {
        std::vector<std::string> messages;
        {
            const std::lock_guard<std::mutex> lock(s->m);
            for (const auto& z : s->states)
                messages.push_back(stateMessage(z.first, z.second.first, z.second.second));
        }
        for (const std::string& n : messages) send(s, n);
    }

    std::string hello(sts_sitzung* s)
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
        std::string n = "{\"nachricht\":\"hallo\",\"p_min\":" + std::to_string(STS_P_MAJOR)
                      + ",\"p_max\":" + std::to_string(STS_P_MAJOR)
                      + ",\"s\":\"" + std::to_string(STS_S_MAJOR) + "." + std::to_string(STS_S_MINOR) + "\""
                      + ",\"produkt\":" + json::quoted(STS_PRODUKT)
                      + ",\"anwendung\":" + json::quoted(s->anwendung)
                      + ",\"version\":" + json::quoted(s->version)
                      + ",\"exe\":" + json::quoted(utf8(modulePath(nullptr)))
                      + ",\"pid\":" + std::to_string(GetCurrentProcessId());
        if (!s->projectFile.empty()) n += ",\"projekt_datei\":" + json::quoted(s->projectFile);
        return n + ",\"aktionen\":[" + list + "]}";
    }

    std::string fieldText(const std::map<std::string, std::string>& fields, const char* name)
    {
        std::string text;
        const auto it = fields.find(name);
        if (it != fields.end()) json::asText(it->second, text);
        return text;
    }

    // Connect; if nobody listens, start the tester and retry for up to 10 s (§4).
    bool connect(sts_sitzung* s)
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
                    setError(s, "kein Tester lauscht, " + reason);
                    return false;
                }
                started = true;
            }
            if (GetTickCount64() >= until)
            {
                setError(s, "der gestartete Tester lauscht nach 10 s nicht");
                return false;
            }
            Sleep(100);
        }
    }

    // Send hallo and wait for willkommen or abgelehnt. Returns the new state.
    int greet(sts_sitzung* s)
    {
        if (!send(s, hello(s)))
        {
            setError(s, "hallo ließ sich nicht schicken");
            return STS_GETRENNT;
        }
        std::string text;
        const ULONGLONG until = GetTickCount64() + 5000;
        for (;;)
        {
            const ChannelStatus st = s->channel.read(text, 200);
            if (st == ChannelStatus::Ok) break;
            if (st == ChannelStatus::Timeout && GetTickCount64() < until && !s->ending) continue;
            setError(s, st == ChannelStatus::Timeout ? "der Tester antwortet nicht auf hallo" : s->channel.readError());
            return STS_GETRENNT;
        }
        std::map<std::string, std::string> fields;
        json::parse(text, fields);
        const std::string message = fieldText(fields, "nachricht");
        if (message == "abgelehnt")
        {
            setError(s, "vom Tester abgelehnt: " + fieldText(fields, "grund"));
            return STS_ABGELEHNT;
        }
        if (message != "willkommen")
        {
            setError(s, "unerwartete Antwort des Testers auf hallo");
            return STS_GETRENNT;
        }
        return STS_VERBUNDEN;
    }

    // true: the tester has said goodbye (orderly end).
    bool read(sts_sitzung* s)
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
            const std::string message = fieldText(fields, "nachricht");
            if (message == "tschuess")
            {
                setError(s, "der Tester hat sich verabschiedet");
                return true;
            }
            const auto id = fields.find("id");
            if (message == "aufruf")
            {
                Call a;
                a.id = id != fields.end() ? id->second : "null";
                a.action = fieldText(fields, "aktion");
                const auto arg = fields.find("argumente");
                a.arguments = arg != fields.end() ? arg->second : "{}";
                void (*wake)(void*) = nullptr;
                void* nutzer = nullptr;
                {
                    const std::lock_guard<std::mutex> lock(s->m);
                    s->pending.push_back(std::move(a));
                    wake = s->wake;
                    nutzer = s->wakeUser;
                }
                if (wake) wake(nutzer);
                continue;
            }
            // §5: an unknown message is answered, never met with an abort.
            send(s, std::string("{\"nachricht\":\"antwort\"") + (id != fields.end() ? ",\"id\":" + id->second : "")
                         + ",\"status\":\"unbekannt\",\"text\":"
                         + json::quoted("unbekannte Nachricht: " + message) + "}");
        }
        return false;
    }

    void run(sts_sitzung* s)
    {
        int state = STS_GETRENNT;
        int ending = 0;   // 1 broken off, 2 orderly: an existing connection has ended
        if (connect(s))
        {
            state = greet(s);
            if (state == STS_VERBUNDEN)
            {
                s->state = STS_VERBUNDEN;
                reportNewActions(s);
                reportStates(s);
                const bool orderly = read(s);
                if (!s->ending) ending = orderly ? 2 : 1;   // not for our own sts_schliesse()
                state = STS_GETRENNT;
            }
        }
        closeChannel(s);
        void (*wake)(void*) = nullptr;
        void* nutzer = nullptr;
        {
            const std::lock_guard<std::mutex> lock(s->m);
            s->pending.clear();
            wake = s->wake;
            nutzer = s->wakeUser;
        }
        s->state = state;
        if (ending != 0)
        {
            // Delivered in the thread of the application: sts_pumpe() calls the callback of sts_bei_ende.
            s->endPending = ending;
            if (wake) wake(nutzer);
        }
    }
}

extern "C" {

void sts_fassung(uint16_t* s_major, uint16_t* s_minor, uint16_t* p_major_min, uint16_t* p_major_max,
                 const char** produkt)
{
    if (s_major) *s_major = STS_S_MAJOR;
    if (s_minor) *s_minor = STS_S_MINOR;
    if (p_major_min) *p_major_min = STS_P_MAJOR;
    if (p_major_max) *p_major_max = STS_P_MAJOR;
    if (produkt) *produkt = STS_PRODUKT;
}

sts_status sts_oeffne(const sts_konfig* k, sts_sitzung** s)
{
    try
    {
        t_openError.clear();
        if (s) *s = nullptr;
        if (!k || !s || k->groesse < sizeof(sts_konfig) || !k->anwendung || !*k->anwendung)
        {
            t_openError = "sts_oeffne: Konfiguration fehlt oder nennt keine Anwendung";
            return STS_UNGUELTIG;
        }
        if (k->s_major != STS_S_MAJOR || k->s_minor > STS_S_MINOR)
        {
            t_openError = "Schnittstelle S passt nicht: die Anwendung ist mit " + std::to_string(k->s_major) + "."
                           + std::to_string(k->s_minor) + " übersetzt, die DLL bietet " + std::to_string(STS_S_MAJOR)
                           + "." + std::to_string(STS_S_MINOR);
            return STS_UNVERTRAEGLICH;
        }
        auto* fresh = new sts_sitzung;
        fresh->anwendung = k->anwendung;
        fresh->version = k->version ? k->version : "";
        fresh->projectFile = k->projekt_datei ? k->projekt_datei : "";
        *s = fresh;
        return STS_OK;
    }
    catch (...)
    {
        return STS_FEHLER;
    }
}

sts_status sts_melde_aktion(sts_sitzung* s, const sts_aktion* a)
{
    try
    {
        if (!s) return STS_UNGUELTIG;
        if (!a || a->groesse < sizeof(sts_aktion) || !a->rueckruf || !isValidName(a->name))
        {
            setError(s, "sts_melde_aktion: Name nur aus [a-z0-9_.], Rückruf und Größe müssen gesetzt sein");
            return STS_UNGUELTIG;
        }
        const bool both = (a->schalter & STS_FRAGT_NACH) && (a->schalter & STS_WARTET_AUF_MENSCH);
        {
            const std::lock_guard<std::mutex> lock(s->m);
            bool duplicate = false;
            for (const Action& existing : s->actions) duplicate = duplicate || existing.name == a->name;
            if (duplicate || both)
            {
                s->error = duplicate ? std::string("Aktion schon angemeldet: ") + a->name
                                    : std::string("Aktion trägt STS_FRAGT_NACH und STS_WARTET_AUF_MENSCH zugleich: ")
                                          + a->name;
                return STS_UNGUELTIG;
            }
            Action fresh;
            fresh.name = a->name;
            fresh.beschreibung = a->beschreibung ? a->beschreibung : "";
            fresh.parameter = a->parameter ? a->parameter : "";
            fresh.schalter = a->schalter;
            fresh.rueckruf = a->rueckruf;
            fresh.nutzer = a->nutzer;
            s->actions.push_back(std::move(fresh));
        }
        if (s->state == STS_VERBUNDEN) reportNewActions(s);
        return STS_OK;
    }
    catch (...)
    {
        return STS_FEHLER;
    }
}

void sts_setze_wecker(sts_sitzung* s, void (*wake)(void* nutzer), void* nutzer)
{
    if (!s) return;
    const std::lock_guard<std::mutex> lock(s->m);
    s->wake = wake;
    s->wakeUser = nutzer;
}

sts_status sts_verbinde(sts_sitzung* s)
{
    try
    {
        if (!s) return STS_UNGUELTIG;
        const int z = s->state;
        if (z == STS_VERBINDET || z == STS_VERBUNDEN) return STS_OK;
        if (s->worker.joinable()) s->worker.join();
        s->ending = false;
        s->broken = false;
        s->state = STS_VERBINDET;
        s->worker = std::thread(run, s);
        return STS_OK;
    }
    catch (...)
    {
        s->state = STS_GETRENNT;
        return STS_FEHLER;
    }
}

int sts_pumpe(sts_sitzung* s)
{
    if (!s) return 0;
    // At most one callback at a time: a call from within a callback carries out nothing.
    if (s->inCallback.exchange(true)) return 0;
    int count = 0;
    try
    {
        // S 1.1: the end of the connection, once per end.
        const int ending = s->endPending.exchange(0);
        if (ending != 0)
        {
            void (*callback)(void*, int) = nullptr;
            void* nutzer = nullptr;
            {
                const std::lock_guard<std::mutex> lock(s->m);
                callback = s->endCallback;
                nutzer = s->endUser;
            }
            if (callback)
            {
                try
                {
                    callback(nutzer, ending == 2 ? 1 : 0);
                }
                catch (...)
                {
                }
            }
        }
        for (;;)
        {
            Call call;
            sts_rueckruf rueckruf = nullptr;
            void* nutzer = nullptr;
            {
                const std::lock_guard<std::mutex> lock(s->m);
                if (s->pending.empty()) break;
                call = std::move(s->pending.front());
                s->pending.pop_front();
                for (const Action& a : s->actions)
                    if (a.name == call.action) { rueckruf = a.rueckruf; nutzer = a.nutzer; }
            }
            sts_antwort answer;
            sts_status st = STS_UNBEKANNT;
            if (!rueckruf) answer.text = "diese Aktion kennt die Anwendung nicht: " + call.action;
            else
            {
                try
                {
                    st = rueckruf(nutzer, call.action.c_str(), call.arguments.c_str(), &answer);
                }
                catch (...)
                {
                    st = STS_FEHLER;
                    answer.text = "Ausnahme im Rückruf der Aktion";
                }
            }
            send(s, "{\"nachricht\":\"antwort\",\"id\":" + call.id + ",\"status\":\"" + statusWord(st)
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

void sts_antwort_text(sts_antwort* answer, const char* text)
{
    try
    {
        if (answer) answer->text = text ? text : "";
    }
    catch (...)
    {
    }
}

sts_status sts_melde(sts_sitzung* s, const char* text)
{
    try
    {
        if (!s) return STS_UNGUELTIG;
        if (s->state != STS_VERBUNDEN) return STS_KEIN_TESTER;
        return send(s, "{\"nachricht\":\"meldung\",\"text\":" + json::quoted(text ? text : "") + "}") ? STS_OK
                                                                                                         : STS_FEHLER;
    }
    catch (...)
    {
        return STS_FEHLER;
    }
}

sts_status sts_melde_zustand(sts_sitzung* s, const char* name, int standing, const char* text)
{
    try
    {
        if (!s) return STS_UNGUELTIG;
        if (!isValidName(name))
        {
            setError(s, "sts_melde_zustand: Name nur aus [a-z0-9_.]");
            return STS_UNGUELTIG;
        }
        const std::string t = text ? text : "";
        {
            const std::lock_guard<std::mutex> lock(s->m);
            s->states[name] = { standing != 0, t };
        }
        // Without a connection it is only remembered; it is sent after connecting.
        if (s->state == STS_VERBUNDEN) send(s, stateMessage(name, standing != 0, t));
        return STS_OK;
    }
    catch (...)
    {
        return STS_FEHLER;
    }
}

void sts_bei_ende(sts_sitzung* s, void (*ending)(void* nutzer, int orderly), void* nutzer)
{
    if (!s) return;
    const std::lock_guard<std::mutex> lock(s->m);
    s->endCallback = ending;
    s->endUser = nutzer;
}

int sts_zustand(sts_sitzung* s)
{
    return s ? s->state.load() : STS_GETRENNT;
}

const char* sts_letzter_fehler(sts_sitzung* s)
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

void sts_schliesse(sts_sitzung* s)
{
    if (!s) return;
    if (s->state == STS_VERBUNDEN) send(s, "{\"nachricht\":\"tschuess\"}");
    s->ending = true;
    if (s->worker.joinable()) s->worker.join();
    delete s;
}

} // extern "C"
