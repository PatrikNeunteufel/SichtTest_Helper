// ControlProbeQt — small Qt application for the self-test. It uses
// sichttest_control_qt.hpp the way a Qt application under test does:
// actions as lambdas with QJsonObject, delivery in the GUI thread.
//
// Usage:   ControlProbeQt <dll>
//          Exit = failed checks. Runs until the tester calls "ende".
//
// The channel comes from SICHTTEST_CHANNEL (the DLL reads it).

#include <sichttest_control_qt.hpp>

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
        std::fputs("Usage: ControlProbeQt <dll>\n", stderr);
        return 101;
    }

    QString reason;
    check(!sichttest::Control::load("ControlProbeQt", "1.2.3", &reason, QStringLiteral("C:/gibt/es/nicht.dll"))
           && !reason.isEmpty(),
           "Qt header: a missing DLL gives nothing, with a plain message");

    const std::unique_ptr<sichttest::Control> control
        = sichttest::Control::load("ControlProbeQt", "1.2.3", &reason, args.at(1));
    check(control != nullptr, "Qt header: DLL loaded, session created");
    check(control && control->version().sMajor == STS_S_MAJOR && !control->version().product.empty(),
           "Qt header: version() names S and product of the loaded DLL");
    if (!control)
    {
        std::printf("info %s\n", qUtf8Printable(reason));
        return g_failures;
    }

    bool finished = false;
    bool good = control->registerAction("echo", "Sends the arguments back", "any",
        [](const QJsonObject& arg) {
            return sichttest::ok(QString::fromUtf8(QJsonDocument(arg).toJson(QJsonDocument::Compact)));
        });
    good = good && control->registerAction("faden", "Says whether the action runs in the GUI thread", "",
        [](const QJsonObject&) -> sichttest::Result {
            return QThread::currentThread() == QCoreApplication::instance()->thread()
                 ? sichttest::ok("gui") : sichttest::error("nicht im GUI-Thread");
        });
    good = good && control->registerAction("wirft", "Throws an exception", "",
        [](const QJsonObject&) -> sichttest::Result { throw std::runtime_error("absichtlich"); });
    good = good && control->registerAction("ende", "Beendet ControlProbe", "",
        [&finished](const QJsonObject&) {
            finished = true;
            QTimer::singleShot(0, QCoreApplication::instance(), &QCoreApplication::quit);
            return sichttest::ok();
        },
        STS_ENDS_APPLICATION);
    check(good, "Qt header: four actions registered as lambdas");

    control->connect();
    QTimer::singleShot(30000, &app, &QCoreApplication::quit);
    QCoreApplication::exec();
    check(finished, "Qt header: the tester has called the action ende");
    if (!finished) std::printf("info %s\n", qUtf8Printable(control->lastError()));
    std::fflush(stdout);
    return g_failures;
}
