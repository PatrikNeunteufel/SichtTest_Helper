// ControlProbe — small application without Qt. It loads the DLL the way an
// application under test does (specification §8): at run time, with the full path,
// without being linked against it. The self-test of Sichttest.exe starts it.
//
// Usage:   ControlProbe <dll> <scenario>
//            local      checks without a tester (versions, rejection by S, no tester)
//            application registers actions and runs until the tester calls "ende"
//            header     like application, but through sichttest_control.hpp
//            start      only connects — the DLL starts the tester if nobody listens
//            farewell   waits for the end of the tester
//            brief      reports states and ends at once
//          Exit = failed checks; 100 = DLL not loaded,
//          101 = wrong usage, 102 = an entry point is missing in the DLL
//
// The channel comes from SICHTTEST_CHANNEL, the tester from SICHTTEST_EXE (the DLL reads both).

#include <sichttest_control.hpp>

#include <shellapi.h>

#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>

#pragma comment(lib, "shell32")

namespace
{
    // The entry points of the DLL, fetched one by one (§8).
    struct Dll
    {
        decltype(&sts_version) version = nullptr;
        decltype(&sts_open) open = nullptr;
        decltype(&sts_register_action) register_action = nullptr;
        decltype(&sts_set_waker) set_waker = nullptr;
        decltype(&sts_connect) connect = nullptr;
        decltype(&sts_pump) pump = nullptr;
        decltype(&sts_set_reply_text) set_reply_text = nullptr;
        decltype(&sts_notify) notify = nullptr;
        decltype(&sts_state) state = nullptr;
        decltype(&sts_last_error) last_error = nullptr;
        decltype(&sts_close) close = nullptr;
        decltype(&sts_report_state) report_state = nullptr;
        decltype(&sts_on_end) on_end = nullptr;
    };

    Dll d;
    int g_testerGone = -1;   // sts_on_end: 1 orderly, 0 broken off
    int g_failures = 0;
    HANDLE g_wake = nullptr;
    bool g_quit = false;
    sts_session* g_session = nullptr;

    void check(bool good, const char* what)
    {
        std::printf("%s %s\n", good ? "ok  " : "FAIL", what);
        if (!good) ++g_failures;
    }

    template <typename F>
    bool resolve(HMODULE dll, const char* name, F& target)
    {
        target = reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(dll, name)));
        if (!target) std::fprintf(stderr, "%s fehlt in der DLL\n", name);
        return target != nullptr;
    }

    void wake(void*) { SetEvent(g_wake); }

    sts_status add(const char* name, const char* description, const char* parameters, uint32_t flags,
                     sts_callback callback)
    {
        sts_action a{};
        a.size = sizeof a;
        a.name = name;
        a.description = description;
        a.parameters = parameters;
        a.flags = flags;
        a.callback = callback;
        return d.register_action(g_session, &a);
    }

    sts_status echo(void*, const char*, const char* arguments, sts_reply* reply)
    {
        d.set_reply_text(reply, arguments);
        return STS_OK;
    }

    sts_status fails(void*, const char*, const char*, sts_reply* reply)
    {
        d.set_reply_text(reply, "absichtlich gescheitert");
        return STS_ERROR;
    }

    sts_status invalid(void*, const char*, const char*, sts_reply*) { return STS_INVALID; }

    sts_status sleeps(void*, const char*, const char*, sts_reply*)
    {
        Sleep(800);
        return STS_OK;
    }

    // Re-entry (§3): a callback that pumps itself must not trigger anything.
    sts_status pumps(void*, const char*, const char*, sts_reply* reply)
    {
        d.set_reply_text(reply, std::to_string(d.pump(g_session)).c_str());
        return STS_OK;
    }

    sts_status reports(void*, const char*, const char*, sts_reply*)
    {
        return d.notify(g_session, "Meldung aus der Aktion");
    }

    sts_status late(void*, const char*, const char*, sts_reply*)
    {
        return add("nachgemeldet", "Erst nach dem Verbinden angemeldet", "", 0, echo);
    }

    sts_status quit(void*, const char*, const char*, sts_reply*)
    {
        g_quit = true;
        return STS_OK;
    }

    // The state "probe". stellt_her reports it as standing and sends the arguments
    // back (like echo), raeumt reports it as cleared.
    sts_status establishes(void*, const char*, const char* arguments, sts_reply* reply)
    {
        d.set_reply_text(reply, arguments);
        return d.report_state(g_session, "probe", 1, "hergestellt");
    }

    sts_status clears(void*, const char*, const char*, sts_reply*)
    {
        return d.report_state(g_session, "probe", 0, "abgeräumt");
    }

    void testerGone(void*, int orderly) { g_testerGone = orderly; }

    sts_config config()
    {
        sts_config k{};
        k.size = sizeof k;
        k.s_major = STS_S_MAJOR;
        k.s_minor = STS_S_MINOR;
        k.application = "ControlProbe";
        k.version = "1.2.3";
        // For the self-test: name a project file explicitly (§7).
        static char project[1024];
        const DWORD n = GetEnvironmentVariableA("CONTROLPROBE_PROJECT", project, sizeof project);
        if (n > 0 && n < sizeof project) k.project_file = project;
        return k;
    }

    void local()
    {
        uint16_t sMajor = 0, sMinor = 0, pMin = 0, pMax = 0;
        const char* product = nullptr;
        d.version(&sMajor, &sMinor, &pMin, &pMax, &product);
        check(sMajor == STS_S_MAJOR && sMinor == STS_S_MINOR, "sts_version: S der DLL ist S des Kopfs");
        check(pMin == STS_P_MAJOR && pMax == STS_P_MAJOR && product && std::strcmp(product, STS_PRODUCT) == 0,
               "sts_version: P und Produkt der DLL sind die des Kopfs");

        sts_config k = config();
        k.s_major = STS_S_MAJOR - 1;   // an application with S 1
        check(d.open(&k, &g_session) == STS_INCOMPATIBLE && !g_session && *d.last_error(nullptr),
               "sts_open: andere große Fassung von S ist unverträglich, mit Klartext");
        std::printf("info %s\n", d.last_error(nullptr));
        k = config();
        k.s_minor = STS_S_MINOR + 1;
        check(d.open(&k, &g_session) == STS_INCOMPATIBLE && !g_session,
               "sts_open: kleine Fassung der Anwendung über der der DLL ist unverträglich");
        check(d.open(nullptr, &g_session) == STS_INVALID, "sts_open: ohne Konfiguration ungültig");
        k = config();
        check(d.open(&k, &g_session) == STS_OK && g_session, "sts_open: passende Fassung wird angenommen");
        if (!g_session) return;

        check(add("Mit Leerzeichen", "", "", 0, echo) == STS_INVALID,
               "sts_register_action: Name außerhalb [a-z0-9_.] ist ungültig");
        check(add("vorher", "", "", 0, echo) == STS_OK
               && std::strstr(d.last_error(g_session), "sts_register_action") != nullptr,
               "sts_last_error: ein Erfolg leert den Text des letzten Fehlschlags nicht");
        check(add("echo", "", "", 0, echo) == STS_OK && add("echo", "", "", 0, echo) == STS_INVALID,
               "sts_register_action: derselbe Name zweimal ist ungültig");
        check(add("beides", "", "", STS_ASKS_FIRST | STS_WAITS_FOR_HUMAN, echo) == STS_INVALID,
               "sts_register_action: asks_first und waits_for_human zugleich ist ungültig");
        check(d.state(g_session) == STS_DISCONNECTED && d.pump(g_session) == 0
               && d.notify(g_session, "x") == STS_NO_TESTER,
               "vor dem Verbinden: getrennt, nichts zu pumpen, sts_notify sagt kein Tester");
        check(d.report_state(g_session, "Mit Leerzeichen", 1, "") == STS_INVALID
               && d.report_state(g_session, "probe", 1, nullptr) == STS_OK,
               "sts_report_state: Name außerhalb [a-z0-9_.] ist ungültig; vor dem Verbinden wird gemerkt");

        check(d.connect(g_session) == STS_OK, "sts_connect kehrt sofort zurück");
        const ULONGLONG until = GetTickCount64() + 3000;
        while (d.state(g_session) == STS_CONNECTING && GetTickCount64() < until) Sleep(20);
        check(d.state(g_session) == STS_DISCONNECTED && *d.last_error(g_session),
               "ohne Tester: Zustand getrennt, mit Klartext");
        std::printf("info %s\n", d.last_error(g_session));
        d.close(g_session);
    }

    void application()
    {
        const sts_config k = config();
        if (d.open(&k, &g_session) != STS_OK) { check(false, "sts_open"); return; }
        d.set_waker(g_session, wake, nullptr);
        bool good = add("echo", "Schickt die Argumente als Text zurück", "beliebig", 0, echo) == STS_OK;
        good = good && add("scheitert", "Scheitert immer", "", 0, fails) == STS_OK;
        good = good && add("ungueltig", "Lehnt die Argumente ab", "", 0, invalid) == STS_OK;
        good = good && add("schlaeft", "Antwortet erst nach 800 ms", "", 0, sleeps) == STS_OK;
        good = good && add("pumpt", "Ruft sts_pump() im Rückruf", "", 0, pumps) == STS_OK;
        good = good && add("meldet", "Schickt eine Meldung", "", 0, reports) == STS_OK;
        good = good && add("spaet", "Meldet eine weitere Aktion an", "", 0, late) == STS_OK;
        good = good && add("ende", "Beendet ControlProbe", "", STS_ENDS_APPLICATION, quit) == STS_OK;
        good = good && add("stellt_her", "Meldet den Zustand probe als stehend", "beliebig", 0, establishes) == STS_OK;
        good = good && add("raeumt", "Meldet den Zustand probe als abgeräumt", "", 0, clears) == STS_OK;
        check(good, "zehn Aktionen angemeldet");
        // A state that already stands before connecting (left over from an old run).
        check(d.report_state(g_session, "probe", 1, "steht schon") == STS_OK, "Zustand probe vor dem Verbinden gemeldet");
        d.connect(g_session);

        const ULONGLONG until = GetTickCount64() + 30000;
        bool rejected = false;
        while (!g_quit && !rejected && GetTickCount64() < until)
        {
            WaitForSingleObject(g_wake, 100);
            d.pump(g_session);
            const int z = d.state(g_session);
            rejected = z == STS_REJECTED;
            if (z == STS_DISCONNECTED)
            {
                std::printf("info %s\n", d.last_error(g_session));
                break;
            }
        }
        if (rejected) std::printf("info %s\n", d.last_error(g_session));
        else check(g_quit, "der Tester hat die Aktion ende gerufen");
        d.close(g_session);
    }

    // The same through the header for C++ (sichttest_control.hpp) instead of the C interface.
    void header(const wchar_t* dllPath)
    {
        std::string reason;
        check(!sichttest::Session::load("ControlProbeHeader", "1.2.3", &reason, L"C:\\gibt\\es\\nicht.dll")
               && !reason.empty(),
               "Kopf: eine fehlende DLL liefert leer, mit Klartext");
        std::printf("info %s\n", reason.c_str());

        const std::unique_ptr<sichttest::Session> s = sichttest::Session::load("ControlProbeHeader", "1.2.3", &reason, dllPath);
        check(s != nullptr, "Kopf: DLL geladen, Sitzung angelegt");
        if (!s) return;
        const sichttest::Version f = s->version();
        check(f.sMajor == STS_S_MAJOR && f.sMinor == STS_S_MINOR && f.pMin == STS_P_MAJOR && f.pMax == STS_P_MAJOR
               && f.product == STS_PRODUCT,
               "Kopf: version() nennt S, P und Produkt der geladenen DLL");

        bool finished = false;
        bool good = s->registerAction("echo", "Schickt die Argumente zurück", "beliebig",
                             [](const char* arguments) { return sichttest::ok(arguments); });
        good = good && s->registerAction("wirft", "Wirft eine Ausnahme", "",
                               [](const char*) -> sichttest::Result { throw std::runtime_error("absichtlich"); });
        good = good && s->registerAction("ende", "Beendet ControlProbe", "",
                               [&finished](const char*) { finished = true; return sichttest::ok(); },
                               STS_ENDS_APPLICATION);
        check(good, "Kopf: drei Aktionen als Lambdas angemeldet");
        check(!s->registerAction("echo", "", "", [](const char*) { return sichttest::ok(); }) && !s->lastError().empty(),
               "Kopf: derselbe Name zweimal wird abgewiesen, mit Klartext");

        s->setWaker([] { SetEvent(g_wake); });
        s->connect();
        const ULONGLONG until = GetTickCount64() + 30000;
        while (!finished && GetTickCount64() < until)
        {
            WaitForSingleObject(g_wake, 100);
            s->pump();
            if (s->state() == STS_DISCONNECTED || s->state() == STS_REJECTED)
            {
                std::printf("info %s\n", s->lastError().c_str());
                break;
            }
        }
        check(finished, "Kopf: der Tester hat die Aktion ende gerufen");
    }

    // The application learns of the end of the tester.
    void goodbye()
    {
        const sts_config k = config();
        if (d.open(&k, &g_session) != STS_OK) { check(false, "sts_open"); return; }
        d.set_waker(g_session, wake, nullptr);
        d.on_end(g_session, testerGone, nullptr);
        d.connect(g_session);
        const ULONGLONG until = GetTickCount64() + 20000;
        while (g_testerGone < 0 && GetTickCount64() < until)
        {
            WaitForSingleObject(g_wake, 100);
            d.pump(g_session);
        }
        check(g_testerGone == 1, "sts_on_end: der Tester hat sich verabschiedet (geordnet), zugestellt in sts_pump");
        check(d.state(g_session) == STS_DISCONNECTED, "nach dem Ende des Testers: Zustand getrennt, kein neues Verbinden");
        d.close(g_session);
    }

    // The application sends states and ends right away while the tester is not reading. What is
    // in the channel must still arrive, including goodbye.
    void brief()
    {
        const sts_config k = config();
        if (d.open(&k, &g_session) != STS_OK) { check(false, "sts_open"); return; }
        d.connect(g_session);
        const ULONGLONG until = GetTickCount64() + 15000;
        while (d.state(g_session) == STS_CONNECTING && GetTickCount64() < until) Sleep(20);
        check(d.state(g_session) == STS_CONNECTED, "brief: verbunden");
        Sleep(400);   // from here on the tester no longer reads
        bool good = d.report_state(g_session, "probe", 1, "eins") == STS_OK;
        good = good && d.report_state(g_session, "probe", 0, "zwei") == STS_OK;
        good = good && d.report_state(g_session, "probe", 1, "drei") == STS_OK;
        check(good, "brief: drei Zustände geschickt, dann Ende");
        d.close(g_session);
    }

    void start()
    {
        const sts_config k = config();
        if (d.open(&k, &g_session) != STS_OK) { check(false, "sts_open"); return; }
        d.connect(g_session);
        const ULONGLONG until = GetTickCount64() + 15000;
        while (d.state(g_session) == STS_CONNECTING && GetTickCount64() < until) Sleep(50);
        check(d.state(g_session) == STS_CONNECTED, "die DLL hat den Tester gestartet und ist verbunden");
        if (d.state(g_session) != STS_CONNECTED) std::printf("info %s\n", d.last_error(g_session));
        d.close(g_session);
    }
}

int main()
{
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv || argc < 3)
    {
        std::fputs("Aufruf: ControlProbe <dll> local|application|header|start|farewell|brief\n", stderr);
        return 101;
    }

    const HMODULE dll = LoadLibraryExW(argv[1], nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!dll)
    {
        std::fprintf(stderr, "DLL nicht geladen (Windows-Fehler %lu)\n", GetLastError());
        return 100;
    }
    // Fetch every one, so that all missing ones are named.
    int present = 0;
    present += resolve(dll, "sts_version", d.version);
    present += resolve(dll, "sts_open", d.open);
    present += resolve(dll, "sts_register_action", d.register_action);
    present += resolve(dll, "sts_set_waker", d.set_waker);
    present += resolve(dll, "sts_connect", d.connect);
    present += resolve(dll, "sts_pump", d.pump);
    present += resolve(dll, "sts_set_reply_text", d.set_reply_text);
    present += resolve(dll, "sts_notify", d.notify);
    present += resolve(dll, "sts_state", d.state);
    present += resolve(dll, "sts_last_error", d.last_error);
    present += resolve(dll, "sts_close", d.close);
    present += resolve(dll, "sts_report_state", d.report_state);
    present += resolve(dll, "sts_on_end", d.on_end);
    if (present != 13) return 102;

    g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    const std::wstring scenario = argv[2];
    if (scenario == L"local") local();
    else if (scenario == L"application") application();
    else if (scenario == L"header") header(argv[1]);
    else if (scenario == L"start") start();
    else if (scenario == L"farewell") goodbye();
    else if (scenario == L"brief") brief();
    else return 101;

    std::fflush(stdout);
    FreeLibrary(dll);
    LocalFree(argv);
    return g_failures;
}
