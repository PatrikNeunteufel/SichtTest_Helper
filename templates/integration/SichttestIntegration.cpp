// SichttestIntegration.cpp — template: let Sichttest drive a Qt application.
//
// Copy into your application and adapt. Rules (docs/Integration_Guide.md):
//   - Include the Sichttest headers in exactly ONE .cpp, this one (they include
//     <windows.h> with WIN32_LEAN_AND_MEAN and NOMINMAX).
//   - Everything stays behind SICHTTEST_AVAILABLE: the define is set only when the
//     package was found, so the application also builds without it.
//   - Load only in the --testing branch; an ordinary start loads nothing.
//   - Connect only once the application can be driven, i.e. after it has
//     restored its start state. No callback runs before that.
//   - Callbacks run in the GUI thread. An action that asks in the application (a
//     dialog) carries STS_WAITS_FOR_HUMAN; one that may discard unsaved work but does
//     not ask itself carries STS_ASKS_FIRST (never both).

#include "SichttestIntegration.hpp"

#include "MainWindow.hpp"   // your window

#include <QCoreApplication>
#include <QJsonObject>

#ifdef SICHTTEST_AVAILABLE
#  include <sichttest_control_qt.hpp>
#endif

struct SichttestIntegration::Impl
{
#ifdef SICHTTEST_AVAILABLE
    std::unique_ptr<sichttest::Control> control;
#endif
};

SichttestIntegration::SichttestIntegration(MainWindow& window, const QString& version)
    : m_impl(std::make_unique<Impl>())
{
#ifdef SICHTTEST_AVAILABLE
    if (!QCoreApplication::arguments().contains(QStringLiteral("--testing"))) return;

    QString reason;
    // "MyApp" = the name your lists and the project file use (application).
    m_impl->control = sichttest::Control::load(QStringLiteral("MyApp"), version, &reason);
    sichttest::Control* const control = m_impl->control.get();
    if (!control)
    {
        // DLL missing or incompatible: say so once and run on without control.
        window.showStatus(QStringLiteral("--testing without Sichttest: ") + reason);
        return;
    }

    // An action: name [a-z0-9_.], one-sentence description, parameter hint, callback, flags.
    control->registerAction(QStringLiteral("open_file"), QStringLiteral("Opens a project file"), QStringLiteral("path=<file>"),
               [&window](const QJsonObject& args) -> sichttest::Result {
                   const QString path = args.value(QStringLiteral("path")).toString();
                   if (path.isEmpty()) return sichttest::invalid(QStringLiteral("path is missing"));
                   // Repeatable: answer ok if the file is already open (a resumed run prepares again).
                   return window.openFile(path) ? sichttest::ok()
                                                : sichttest::error(QStringLiteral("cannot open ") + path);
               },
               STS_ASKS_FIRST);   // replaces unsaved work; the tester asks first

    control->registerAction(QStringLiteral("show_tab"), QStringLiteral("Brings a tab to the front"), QStringLiteral("title=<tab title>"),
               [&window](const QJsonObject& args) -> sichttest::Result {
                   return window.showTab(args.value(QStringLiteral("title")).toString())
                              ? sichttest::ok()
                              : sichttest::error(QStringLiteral("no tab with this title"));
               });

    // A state the application sets up and tears down: report it whenever it changes.
    // The tester offers the teardown that names when=test_db while the state is standing.
    control->registerAction(QStringLiteral("testdb_setup"), QStringLiteral("Sets up the test database"),
               QStringLiteral("name=<db> resumed=<true|false>"),
               [&window, control](const QJsonObject& args) -> sichttest::Result {
                   const QString name = args.value(QStringLiteral("name")).toString();
                   // Never answer ok without a test database: the tester derives its state from it.
                   if (!window.setUpTestDb(name)) return sichttest::error(QStringLiteral("test database not set up"));
                   control->reportState(QStringLiteral("test_db"), true, name);
                   return sichttest::ok(QStringLiteral("test database ") + name);
               },
               STS_WAITS_FOR_HUMAN);   // asks in the application; no time limit in the tester

    control->registerAction(QStringLiteral("testdb_teardown"), QStringLiteral("Removes the test database"), QString(),
               [&window, control](const QJsonObject&) -> sichttest::Result {
                   window.tearDownTestDb();
                   control->reportState(QStringLiteral("test_db"), false);
                   return sichttest::ok();
               });

    // Report a state that is still standing from an earlier session right away.
    if (window.testDbActive()) control->reportState(QStringLiteral("test_db"), true, window.testDbName());

    // Optional: learn that the tester went away. orderly = closed, otherwise lost.
    control->onEnd([&window](bool orderly) {
        window.showStatus(orderly ? QStringLiteral("Sichttest closed") : QStringLiteral("Sichttest connection lost"));
    });

    control->connect();   // from here on the application can be driven; returns at once
#else
    (void)window;
    (void)version;
#endif
}

SichttestIntegration::~SichttestIntegration() = default;
