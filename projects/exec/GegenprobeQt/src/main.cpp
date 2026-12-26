// GegenprobeQt (Qt probe) — small Qt application for the self-test. It uses
// sichttest_steuerung_qt.hpp the way a Qt application under test does:
// actions as lambdas with QJsonObject, delivery in the GUI thread.
//
// Usage:   GegenprobeQt <dll>
//          Exit = failed checks. Runs until the tester calls "ende".
//
// The channel comes from SICHTTEST_KANAL (the DLL reads it).

#include <sichttest_steuerung_qt.hpp>

#include <QCoreApplication>
#include <QThread>
#include <QTimer>

#include <cstdio>
#include <stdexcept>

namespace
{
    int g_failures = 0;

    void check(bool good, const char* what)
    {
        std::printf("%s %s\n", good ? "ok  " : "FAIL", what);
        if (!good) ++g_failures;
    }
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    if (args.size() < 2)
    {
        std::fputs("Aufruf: GegenprobeQt <dll>\n", stderr);
        return 101;
    }

    QString reason;
    check(!sichttest::Steuerung::lade("GegenprobeQt", "1.2.3", &reason, QStringLiteral("C:/gibt/es/nicht.dll"))
           && !reason.isEmpty(),
           "Qt-Kopf: eine fehlende DLL liefert leer, mit Klartext");

    const std::unique_ptr<sichttest::Steuerung> steuerung
        = sichttest::Steuerung::lade("GegenprobeQt", "1.2.3", &reason, args.at(1));
    check(steuerung != nullptr, "Qt-Kopf: DLL geladen, Sitzung angelegt");
    check(steuerung && steuerung->fassung().sMajor == STS_S_MAJOR && !steuerung->fassung().produkt.empty(),
           "Qt-Kopf: fassung() nennt S und Produkt der geladenen DLL");
    if (!steuerung)
    {
        std::printf("info %s\n", qUtf8Printable(reason));
        return g_failures;
    }

    bool finished = false;
    bool good = steuerung->aktion("echo", "Schickt die Argumente zurück", "beliebig",
        [](const QJsonObject& arg) {
            return sichttest::ok(QString::fromUtf8(QJsonDocument(arg).toJson(QJsonDocument::Compact)));
        });
    good = good && steuerung->aktion("faden", "Sagt, ob die Aktion im GUI-Thread läuft", "",
        [](const QJsonObject&) -> sichttest::Ergebnis {
            return QThread::currentThread() == QCoreApplication::instance()->thread()
                 ? sichttest::ok("gui") : sichttest::fehler("nicht im GUI-Thread");
        });
    good = good && steuerung->aktion("wirft", "Wirft eine Ausnahme", "",
        [](const QJsonObject&) -> sichttest::Ergebnis { throw std::runtime_error("absichtlich"); });
    good = good && steuerung->aktion("ende", "Beendet die Gegenprobe", "",
        [&finished](const QJsonObject&) {
            finished = true;
            QTimer::singleShot(0, QCoreApplication::instance(), &QCoreApplication::quit);
            return sichttest::ok();
        },
        STS_BEENDET_ANWENDUNG);
    check(good, "Qt-Kopf: vier Aktionen als Lambdas angemeldet");

    steuerung->verbinde();
    QTimer::singleShot(30000, &app, &QCoreApplication::quit);
    QCoreApplication::exec();
    check(finished, "Qt-Kopf: der Tester hat die Aktion ende gerufen");
    if (!finished) std::printf("info %s\n", qUtf8Printable(steuerung->letzterFehler()));
    std::fflush(stdout);
    return g_failures;
}
