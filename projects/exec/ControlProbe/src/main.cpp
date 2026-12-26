// ControlProbe — small application without Qt. It loads the DLL the way an
// application under test does (specification §8): at run time, with the full path,
// without being linked against it. The self-test of Sichttest.exe starts it.
//
// Usage:   ControlProbe <dll> <scenario>
//            local      checks without a tester (versions, rejection by S, no tester)
//            application registers actions and runs until the tester calls "ende"
//            header     like application, but through sichttest_steuerung.hpp
//            start      only connects — the DLL starts the tester if nobody listens
//            farewell   application with S 1.0, waits for the end of the tester
//            brief      reports states and ends at once
//          Exit = failed checks; 100 = DLL not loaded,
//          101 = wrong usage, 102 = an entry point is missing in the DLL
//
// The channel comes from SICHTTEST_CHANNEL, the tester from SICHTTEST_EXE (the DLL reads both).

#include <sichttest_steuerung.hpp>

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
        decltype(&sts_fassung) fassung = nullptr;
        decltype(&sts_oeffne) oeffne = nullptr;
        decltype(&sts_melde_aktion) melde_aktion = nullptr;
        decltype(&sts_setze_wecker) setze_wecker = nullptr;
        decltype(&sts_verbinde) verbinde = nullptr;
        decltype(&sts_pumpe) pumpe = nullptr;
        decltype(&sts_antwort_text) antwort_text = nullptr;
        decltype(&sts_melde) melde = nullptr;
        decltype(&sts_zustand) zustand = nullptr;
        decltype(&sts_letzter_fehler) letzter_fehler = nullptr;
        decltype(&sts_schliesse) schliesse = nullptr;
        decltype(&sts_melde_zustand) melde_zustand = nullptr;
        decltype(&sts_bei_ende) bei_ende = nullptr;
    };

    Dll d;
    int g_testerGone = -1;   // sts_bei_ende: 1 orderly, 0 broken off
    int g_failures = 0;
    HANDLE g_wake = nullptr;
    bool g_quit = false;
    sts_sitzung* g_session = nullptr;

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

    sts_status melde(const char* name, const char* beschreibung, const char* parameter, uint32_t schalter,
                     sts_rueckruf rueckruf)
    {
        sts_aktion a{};
        a.groesse = sizeof a;
        a.name = name;
        a.beschreibung = beschreibung;
        a.parameter = parameter;
        a.schalter = schalter;
        a.rueckruf = rueckruf;
        return d.melde_aktion(g_session, &a);
    }

    sts_status echo(void*, const char*, const char* arguments, sts_antwort* answer)
    {
        d.antwort_text(answer, arguments);
        return STS_OK;
    }

    sts_status fails(void*, const char*, const char*, sts_antwort* answer)
    {
        d.antwort_text(answer, "absichtlich gescheitert");
        return STS_FEHLER;
    }

    sts_status invalid(void*, const char*, const char*, sts_antwort*) { return STS_UNGUELTIG; }

    sts_status sleeps(void*, const char*, const char*, sts_antwort*)
    {
        Sleep(800);
        return STS_OK;
    }

    // Re-entry (§3): a callback that pumps itself must not trigger anything.
    sts_status pumps(void*, const char*, const char*, sts_antwort* answer)
    {
        d.antwort_text(answer, std::to_string(d.pumpe(g_session)).c_str());
        return STS_OK;
    }

    sts_status reports(void*, const char*, const char*, sts_antwort*)
    {
        return d.melde(g_session, "Meldung aus der Aktion");
    }

    sts_status late(void*, const char*, const char*, sts_antwort*)
    {
        return melde("nachgemeldet", "Erst nach dem Verbinden angemeldet", "", 0, echo);
    }

    sts_status quit(void*, const char*, const char*, sts_antwort*)
    {
        g_quit = true;
        return STS_OK;
    }

    // S 1.1: the state "probe". stellt_her reports it as standing and sends the arguments
    // back (like echo), raeumt reports it as cleared.
    sts_status establishes(void*, const char*, const char* arguments, sts_antwort* answer)
    {
        d.antwort_text(answer, arguments);
        return d.melde_zustand(g_session, "probe", 1, "hergestellt");
    }

    sts_status clears(void*, const char*, const char*, sts_antwort*)
    {
        return d.melde_zustand(g_session, "probe", 0, "abgeräumt");
    }

    void testerGone(void*, int orderly) { g_testerGone = orderly; }

    sts_konfig config()
    {
        sts_konfig k{};
        k.groesse = sizeof k;
        k.s_major = STS_S_MAJOR;
        k.s_minor = STS_S_MINOR;
        k.anwendung = "ControlProbe";
        k.version = "1.2.3";
        // For the self-test: name a project file explicitly (§7).
        static char project[1024];
        const DWORD n = GetEnvironmentVariableA("CONTROLPROBE_PROJECT", project, sizeof project);
        if (n > 0 && n < sizeof project) k.projekt_datei = project;
        return k;
    }

    void local()
    {
        uint16_t sMajor = 0, sMinor = 0, pMin = 0, pMax = 0;
        const char* produkt = nullptr;
        d.fassung(&sMajor, &sMinor, &pMin, &pMax, &produkt);
        check(sMajor == STS_S_MAJOR && sMinor == STS_S_MINOR, "sts_fassung: S der DLL ist S des Kopfs");
        check(pMin == STS_P_MAJOR && pMax == STS_P_MAJOR && produkt && std::strcmp(produkt, STS_PRODUKT) == 0,
               "sts_fassung: P und Produkt der DLL sind die des Kopfs");

        sts_konfig k = config();
        k.s_major = STS_S_MAJOR + 1;
        check(d.oeffne(&k, &g_session) == STS_UNVERTRAEGLICH && !g_session && *d.letzter_fehler(nullptr),
               "sts_oeffne: andere große Fassung von S ist unverträglich, mit Klartext");
        std::printf("info %s\n", d.letzter_fehler(nullptr));
        k = config();
        k.s_minor = STS_S_MINOR + 1;
        check(d.oeffne(&k, &g_session) == STS_UNVERTRAEGLICH && !g_session,
               "sts_oeffne: kleine Fassung der Anwendung über der der DLL ist unverträglich");
        check(d.oeffne(nullptr, &g_session) == STS_UNGUELTIG, "sts_oeffne: ohne Konfiguration ungültig");
        k = config();
        check(d.oeffne(&k, &g_session) == STS_OK && g_session, "sts_oeffne: passende Fassung wird angenommen");
        if (!g_session) return;

        check(melde("Mit Leerzeichen", "", "", 0, echo) == STS_UNGUELTIG,
               "sts_melde_aktion: Name außerhalb [a-z0-9_.] ist ungültig");
        check(melde("vorher", "", "", 0, echo) == STS_OK
               && std::strstr(d.letzter_fehler(g_session), "sts_melde_aktion") != nullptr,
               "sts_letzter_fehler: ein Erfolg leert den Text des letzten Fehlschlags nicht");
        check(melde("echo", "", "", 0, echo) == STS_OK && melde("echo", "", "", 0, echo) == STS_UNGUELTIG,
               "sts_melde_aktion: derselbe Name zweimal ist ungültig");
        check(melde("beides", "", "", STS_FRAGT_NACH | STS_WARTET_AUF_MENSCH, echo) == STS_UNGUELTIG,
               "sts_melde_aktion: fragt_nach und wartet_auf_mensch zugleich ist ungültig");
        check(d.zustand(g_session) == STS_GETRENNT && d.pumpe(g_session) == 0
               && d.melde(g_session, "x") == STS_KEIN_TESTER,
               "vor dem Verbinden: getrennt, nichts zu pumpen, sts_melde sagt kein Tester");
        check(d.melde_zustand(g_session, "Mit Leerzeichen", 1, "") == STS_UNGUELTIG
               && d.melde_zustand(g_session, "probe", 1, nullptr) == STS_OK,
               "sts_melde_zustand: Name außerhalb [a-z0-9_.] ist ungültig; vor dem Verbinden wird gemerkt");

        check(d.verbinde(g_session) == STS_OK, "sts_verbinde kehrt sofort zurück");
        const ULONGLONG until = GetTickCount64() + 3000;
        while (d.zustand(g_session) == STS_VERBINDET && GetTickCount64() < until) Sleep(20);
        check(d.zustand(g_session) == STS_GETRENNT && *d.letzter_fehler(g_session),
               "ohne Tester: Zustand getrennt, mit Klartext");
        std::printf("info %s\n", d.letzter_fehler(g_session));
        d.schliesse(g_session);
    }

    void application()
    {
        const sts_konfig k = config();
        if (d.oeffne(&k, &g_session) != STS_OK) { check(false, "sts_oeffne"); return; }
        d.setze_wecker(g_session, wake, nullptr);
        bool good = melde("echo", "Schickt die Argumente als Text zurück", "beliebig", 0, echo) == STS_OK;
        good = good && melde("scheitert", "Scheitert immer", "", 0, fails) == STS_OK;
        good = good && melde("ungueltig", "Lehnt die Argumente ab", "", 0, invalid) == STS_OK;
        good = good && melde("schlaeft", "Antwortet erst nach 800 ms", "", 0, sleeps) == STS_OK;
        good = good && melde("pumpt", "Ruft sts_pumpe() im Rückruf", "", 0, pumps) == STS_OK;
        good = good && melde("meldet", "Schickt eine Meldung", "", 0, reports) == STS_OK;
        good = good && melde("spaet", "Meldet eine weitere Aktion an", "", 0, late) == STS_OK;
        good = good && melde("ende", "Beendet ControlProbe", "", STS_BEENDET_ANWENDUNG, quit) == STS_OK;
        good = good && melde("stellt_her", "Meldet den Zustand probe als stehend", "beliebig", 0, establishes) == STS_OK;
        good = good && melde("raeumt", "Meldet den Zustand probe als abgeräumt", "", 0, clears) == STS_OK;
        check(good, "zehn Aktionen angemeldet");
        // S 1.1: a state that already stands before connecting (left over from an old run).
        check(d.melde_zustand(g_session, "probe", 1, "steht schon") == STS_OK, "Zustand probe vor dem Verbinden gemeldet");
        d.verbinde(g_session);

        const ULONGLONG until = GetTickCount64() + 30000;
        bool rejected = false;
        while (!g_quit && !rejected && GetTickCount64() < until)
        {
            WaitForSingleObject(g_wake, 100);
            d.pumpe(g_session);
            const int z = d.zustand(g_session);
            rejected = z == STS_ABGELEHNT;
            if (z == STS_GETRENNT)
            {
                std::printf("info %s\n", d.letzter_fehler(g_session));
                break;
            }
        }
        if (rejected) std::printf("info %s\n", d.letzter_fehler(g_session));
        else check(g_quit, "der Tester hat die Aktion ende gerufen");
        d.schliesse(g_session);
    }

    // The same through the header for C++ (sichttest_steuerung.hpp) instead of the C interface.
    void header(const wchar_t* dllPath)
    {
        std::string reason;
        check(!sichttest::Sitzung::lade("ControlProbeHeader", "1.2.3", &reason, L"C:\\gibt\\es\\nicht.dll")
               && !reason.empty(),
               "Kopf: eine fehlende DLL liefert leer, mit Klartext");
        std::printf("info %s\n", reason.c_str());

        const std::unique_ptr<sichttest::Sitzung> s = sichttest::Sitzung::lade("ControlProbeHeader", "1.2.3", &reason, dllPath);
        check(s != nullptr, "Kopf: DLL geladen, Sitzung angelegt");
        if (!s) return;
        const sichttest::Fassung f = s->fassung();
        check(f.sMajor == STS_S_MAJOR && f.sMinor == STS_S_MINOR && f.pMin == STS_P_MAJOR && f.pMax == STS_P_MAJOR
               && f.produkt == STS_PRODUKT,
               "Kopf: fassung() nennt S, P und Produkt der geladenen DLL");

        bool finished = false;
        bool good = s->aktion("echo", "Schickt die Argumente zurück", "beliebig",
                             [](const char* arguments) { return sichttest::ok(arguments); });
        good = good && s->aktion("wirft", "Wirft eine Ausnahme", "",
                               [](const char*) -> sichttest::Ergebnis { throw std::runtime_error("absichtlich"); });
        good = good && s->aktion("ende", "Beendet ControlProbe", "",
                               [&finished](const char*) { finished = true; return sichttest::ok(); },
                               STS_BEENDET_ANWENDUNG);
        check(good, "Kopf: drei Aktionen als Lambdas angemeldet");
        check(!s->aktion("echo", "", "", [](const char*) { return sichttest::ok(); }) && !s->letzterFehler().empty(),
               "Kopf: derselbe Name zweimal wird abgewiesen, mit Klartext");

        s->setzeWecker([] { SetEvent(g_wake); });
        s->verbinde();
        const ULONGLONG until = GetTickCount64() + 30000;
        while (!finished && GetTickCount64() < until)
        {
            WaitForSingleObject(g_wake, 100);
            s->pumpe();
            if (s->zustand() == STS_GETRENNT || s->zustand() == STS_ABGELEHNT)
            {
                std::printf("info %s\n", s->letzterFehler().c_str());
                break;
            }
        }
        check(finished, "Kopf: der Tester hat die Aktion ende gerufen");
    }

    // S 1.1: an application with headers S 1.0 is accepted, and it learns of the end of the tester.
    void goodbye()
    {
        sts_konfig k = config();
        k.s_minor = 0;
        check(d.oeffne(&k, &g_session) == STS_OK && g_session, "sts_oeffne: eine Anwendung mit S 1.0 wird angenommen");
        if (!g_session) return;
        d.setze_wecker(g_session, wake, nullptr);
        d.bei_ende(g_session, testerGone, nullptr);
        d.verbinde(g_session);
        const ULONGLONG until = GetTickCount64() + 20000;
        while (g_testerGone < 0 && GetTickCount64() < until)
        {
            WaitForSingleObject(g_wake, 100);
            d.pumpe(g_session);
        }
        check(g_testerGone == 1, "sts_bei_ende: der Tester hat sich verabschiedet (geordnet), zugestellt in sts_pumpe");
        check(d.zustand(g_session) == STS_GETRENNT, "nach dem Ende des Testers: Zustand getrennt, kein neues Verbinden");
        d.schliesse(g_session);
    }

    // The application sends states and ends right away while the tester is not reading. What is
    // in the channel must still arrive, including tschuess.
    void brief()
    {
        const sts_konfig k = config();
        if (d.oeffne(&k, &g_session) != STS_OK) { check(false, "sts_oeffne"); return; }
        d.verbinde(g_session);
        const ULONGLONG until = GetTickCount64() + 15000;
        while (d.zustand(g_session) == STS_VERBINDET && GetTickCount64() < until) Sleep(20);
        check(d.zustand(g_session) == STS_VERBUNDEN, "brief: verbunden");
        Sleep(400);   // from here on the tester no longer reads
        bool good = d.melde_zustand(g_session, "probe", 1, "eins") == STS_OK;
        good = good && d.melde_zustand(g_session, "probe", 0, "zwei") == STS_OK;
        good = good && d.melde_zustand(g_session, "probe", 1, "drei") == STS_OK;
        check(good, "brief: drei Zustände geschickt, dann Ende");
        d.schliesse(g_session);
    }

    void start()
    {
        const sts_konfig k = config();
        if (d.oeffne(&k, &g_session) != STS_OK) { check(false, "sts_oeffne"); return; }
        d.verbinde(g_session);
        const ULONGLONG until = GetTickCount64() + 15000;
        while (d.zustand(g_session) == STS_VERBINDET && GetTickCount64() < until) Sleep(50);
        check(d.zustand(g_session) == STS_VERBUNDEN, "die DLL hat den Tester gestartet und ist verbunden");
        if (d.zustand(g_session) != STS_VERBUNDEN) std::printf("info %s\n", d.letzter_fehler(g_session));
        d.schliesse(g_session);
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
    present += resolve(dll, "sts_fassung", d.fassung);
    present += resolve(dll, "sts_oeffne", d.oeffne);
    present += resolve(dll, "sts_melde_aktion", d.melde_aktion);
    present += resolve(dll, "sts_setze_wecker", d.setze_wecker);
    present += resolve(dll, "sts_verbinde", d.verbinde);
    present += resolve(dll, "sts_pumpe", d.pumpe);
    present += resolve(dll, "sts_antwort_text", d.antwort_text);
    present += resolve(dll, "sts_melde", d.melde);
    present += resolve(dll, "sts_zustand", d.zustand);
    present += resolve(dll, "sts_letzter_fehler", d.letzter_fehler);
    present += resolve(dll, "sts_schliesse", d.schliesse);
    present += resolve(dll, "sts_melde_zustand", d.melde_zustand);
    present += resolve(dll, "sts_bei_ende", d.bei_ende);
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
