// sichttest_control.hpp — small header for C++ on top of the C interface S.
//
// Loads the DLL at run time (specification §8): with the full path from the folder of
// the executable, never through the search path, and only where the application asks for it.
// The application does not link against the DLL; this header is compiled in the
// application and needs only C++17.
//
//     auto session = sichttest::Session::load("MyApp", "1.0.0", &reason);
//     if (session) {
//         session->registerAction("do_something", "Does something", "value=<number>",
//             [](const char* arguments_json) { return sichttest::ok(); });
//         session->setWaker([] { /* post a nudge into the GUI thread */ });
//         session->connect();
//     }
//     …in the GUI thread, after the nudge:  session->pump();
//
// For Qt there is sichttest_control_qt.hpp; it delivers the callbacks by itself.

#ifndef SICHTTEST_CONTROL_HPP
#define SICHTTEST_CONTROL_HPP

#include "sichttest_control.h"

#include <exception>
#include <functional>
#include <list>
#include <memory>
#include <string>
#include <utility>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#endif

namespace sichttest
{
    // What an action returns: status and a text for the tester.
    struct Result
    {
        sts_status status = STS_OK;
        std::string text;
    };

    inline Result ok() { return {}; }
    inline Result ok(const char* text) { return { STS_OK, text ? text : "" }; }
    inline Result ok(const std::string& text) { return { STS_OK, text }; }
    inline Result error(const char* text) { return { STS_ERROR, text ? text : "" }; }
    inline Result error(const std::string& text) { return { STS_ERROR, text }; }
    inline Result invalid(const char* text) { return { STS_INVALID, text ? text : "" }; }
    inline Result invalid(const std::string& text) { return { STS_INVALID, text }; }

    // What the loaded DLL says about itself (sts_version): S, the range of P, the product.
    struct Version
    {
        uint16_t sMajor = 0;
        uint16_t sMinor = 0;
        uint16_t pMin = 0;
        uint16_t pMax = 0;
        std::string product;   // tag of the repository without "v", e.g. "0.4.0"
    };

    class Session
    {
    public:
        // Receives the arguments as a JSON object in UTF-8. Runs in the thread that calls pump().
        using Action = std::function<Result(const char* arguments_json)>;

        // Loads the DLL and creates the session. Returns empty if the DLL is missing
        // or the version of S does not fit; reason then holds a sentence about it.
        // dllPath: full path; without it SichttestControl<S>.dll in the folder of the executable.
        static std::unique_ptr<Session> load(const char* application, const char* version,
                                             std::string* reason = nullptr, const wchar_t* dllPath = nullptr,
                                             const char* projectFile = nullptr)
        {
            auto say = [reason](std::string text) { if (reason) *reason = std::move(text); };
#ifdef _WIN32
            const std::wstring path = dllPath ? std::wstring(dllPath) : defaultPath();
            const HMODULE dll = LoadLibraryExW(path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
            if (!dll)
            {
                say("The Sichttest control DLL could not be loaded: " + utf8(path) + " (Windows error "
                    + std::to_string(GetLastError()) + ")");
                return nullptr;
            }
            std::unique_ptr<Session> s(new Session);
            s->m_dll = dll;
            const bool all = s->resolve("sts_open", s->m_f.open)
                          && s->resolve("sts_register_action", s->m_f.register_action)
                          && s->resolve("sts_set_waker", s->m_f.set_waker) && s->resolve("sts_connect", s->m_f.connect)
                          && s->resolve("sts_pump", s->m_f.pump) && s->resolve("sts_set_reply_text", s->m_f.set_reply_text)
                          && s->resolve("sts_notify", s->m_f.notify) && s->resolve("sts_state", s->m_f.state)
                          && s->resolve("sts_last_error", s->m_f.last_error)
                          && s->resolve("sts_version", s->m_f.version) && s->resolve("sts_close", s->m_f.close)
                          && s->resolve("sts_report_state", s->m_f.report_state)
                          && s->resolve("sts_on_end", s->m_f.on_end);
            if (!all)
            {
                say("The Sichttest control DLL lacks an entry point: " + utf8(path));
                return nullptr;
            }
            sts_config c{};
            c.size = sizeof c;
            c.s_major = STS_S_MAJOR;
            c.s_minor = STS_S_MINOR;
            c.application = application;
            c.version = version;
            c.project_file = projectFile;
            if (s->m_f.open(&c, &s->m_s) != STS_OK)
            {
                say(s->m_f.last_error(nullptr));
                return nullptr;
            }
            return s;
#else
            (void)application; (void)version; (void)dllPath; (void)projectFile;
            say("The Sichttest control exists only on Windows.");
            return nullptr;
#endif
        }

        ~Session()
        {
            if (m_s) m_f.close(m_s);
#ifdef _WIN32
            if (m_dll) FreeLibrary(static_cast<HMODULE>(m_dll));
#endif
        }
        Session(const Session&) = delete;
        Session& operator=(const Session&) = delete;

        // Before or after connect(). false: name invalid or already taken (lastError()).
        bool registerAction(const char* name, const char* description, const char* parameters, Action action,
                            uint32_t flags = 0)
        {
            m_actions.push_back({ this, std::move(action) });
            sts_action entry{};
            entry.size = sizeof entry;
            entry.name = name;
            entry.description = description;
            entry.parameters = parameters;
            entry.flags = flags;
            entry.callback = &Session::run;
            entry.user = &m_actions.back();
            if (m_f.register_action(m_s, &entry) == STS_OK) return true;
            m_actions.pop_back();
            return false;
        }

        // Set it before connect(). The waker runs in the reader thread of the DLL and may
        // only post a nudge into the GUI thread, which calls pump() there.
        void setWaker(std::function<void()> waker)
        {
            m_waker = std::move(waker);
            m_f.set_waker(m_s, m_waker ? &Session::wake : nullptr, this);
        }

        // Returns at once; the result shows in state().
        bool connect() { return m_f.connect(m_s) == STS_OK; }
        // In the GUI thread: carry out waiting calls. Returns their number.
        int pump() { return m_f.pump(m_s); }
        // Free message, shown in the status line of the tester.
        bool notify(const char* text) { return m_f.notify(m_s, text) == STS_OK; }
        // STS_DISCONNECTED, STS_CONNECTING, STS_CONNECTED or STS_REJECTED
        int state() const { return m_f.state(m_s); }
        // Reason of the last failure; stays until a new one replaces it (a success does not clear it).
        std::string lastError() const { return m_f.last_error(m_s); }
        // Report a named state that the application sets up and tears down again. At any time,
        // also before connect(): the DLL keeps the latest value per name and sends it on every
        // change and after every connect.
        bool reportState(const char* name, bool standing, const char* text = nullptr)
        {
            return m_f.report_state(m_s, name, standing ? 1 : 0, text) == STS_OK;
        }
        // Called in pump() when an existing connection to the tester ends; orderly: the tester
        // was closed (otherwise the connection was lost). After that only connect() reconnects.
        void onEnd(std::function<void(bool orderly)> callback)
        {
            m_end = std::move(callback);
            m_f.on_end(m_s, m_end ? &Session::ended : nullptr, this);
        }
        // Version of the loaded DLL, for example for the log of the application.
        Version version() const
        {
            Version v;
            const char* product = nullptr;
            m_f.version(&v.sMajor, &v.sMinor, &v.pMin, &v.pMax, &product);
            if (product) v.product = product;
            return v;
        }

    private:
        Session() = default;

        struct Entry
        {
            Session* session;
            Action action;
        };

        // The entry points of the DLL, fetched one by one.
        struct EntryPoints
        {
            decltype(&sts_open) open = nullptr;
            decltype(&sts_register_action) register_action = nullptr;
            decltype(&sts_set_waker) set_waker = nullptr;
            decltype(&sts_connect) connect = nullptr;
            decltype(&sts_pump) pump = nullptr;
            decltype(&sts_set_reply_text) set_reply_text = nullptr;
            decltype(&sts_notify) notify = nullptr;
            decltype(&sts_state) state = nullptr;
            decltype(&sts_last_error) last_error = nullptr;
            decltype(&sts_version) version = nullptr;
            decltype(&sts_close) close = nullptr;
            decltype(&sts_report_state) report_state = nullptr;
            decltype(&sts_on_end) on_end = nullptr;
        };

        static sts_status run(void* user, const char*, const char* arguments_json, sts_reply* reply)
        {
            auto* e = static_cast<Entry*>(user);
            Result r;
            // Nothing may be thrown across the boundary of the DLL.
            try
            {
                r = e->action(arguments_json);
            }
            catch (const std::exception& x)
            {
                r = error(std::string("Exception in the action: ") + x.what());
            }
            catch (...)
            {
                r = error("Exception in the action");
            }
            e->session->m_f.set_reply_text(reply, r.text.c_str());
            return r.status;
        }

        static void wake(void* user)
        {
            auto* s = static_cast<Session*>(user);
            if (s->m_waker) s->m_waker();
        }

        static void ended(void* user, int orderly)
        {
            auto* s = static_cast<Session*>(user);
            // Nothing may be thrown across the boundary of the DLL.
            try
            {
                if (s->m_end) s->m_end(orderly != 0);
            }
            catch (...)
            {
            }
        }

#ifdef _WIN32
        template <typename F>
        bool resolve(const char* name, F& target)
        {
            target = reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(m_dll), name)));
            return target != nullptr;
        }

        // The major version of S is in the file name: an incompatible DLL is not even loaded (§5).
        static std::wstring defaultPath()
        {
            wchar_t buffer[32768];
            const DWORD n = GetModuleFileNameW(nullptr, buffer, 32768);
            std::wstring path(buffer, n);
            const size_t cut = path.find_last_of(L"\\/");
            path = cut == std::wstring::npos ? std::wstring() : path.substr(0, cut + 1);
            return path + L"SichttestControl" + std::to_wstring(STS_S_MAJOR) + L".dll";
        }

        static std::string utf8(const std::wstring& w)
        {
            if (w.empty()) return {};
            const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr,
                                              nullptr);
            std::string s(static_cast<size_t>(n), '\0');
            WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), &s[0], n, nullptr, nullptr);
            return s;
        }
#endif

        void* m_dll = nullptr;          // HMODULE
        EntryPoints m_f;
        sts_session* m_s = nullptr;
        std::list<Entry> m_actions;     // a list: the addresses of the entries stay valid
        std::function<void()> m_waker;
        std::function<void(bool)> m_end;
    };
}

#endif // SICHTTEST_CONTROL_HPP
