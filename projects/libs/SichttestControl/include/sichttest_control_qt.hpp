// sichttest_control_qt.hpp — add-on for Qt applications (specification §3, §8).
//
// Delivers the callbacks in the GUI thread and takes QString and QJsonObject.
// It is compiled in the application, i.e. with its Qt and its compiler;
// needs only QtCore and no moc.
//
//     if (QCoreApplication::arguments().contains("--testing")) {
//         m_control = sichttest::Control::load("MyApp", version, &reason);
//         if (m_control) {
//             m_control->registerAction("show_panel", "Brings a panel to the front", "name=<title>",
//                 [this](const QJsonObject& arg) -> sichttest::Result {
//                     return showPanel(arg["name"].toString())
//                          ? sichttest::ok() : sichttest::error("no panel of this name");
//                 });
//             m_control->connect();
//         }
//     }
//
// load() belongs into the GUI thread: all actions run there afterwards.

#ifndef SICHTTEST_CONTROL_QT_HPP
#define SICHTTEST_CONTROL_QT_HPP

#include "sichttest_control.hpp"

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QString>

namespace sichttest
{
    inline Result ok(const QString& text) { return { STS_OK, text.toStdString() }; }
    inline Result error(const QString& text) { return { STS_ERROR, text.toStdString() }; }
    inline Result invalid(const QString& text) { return { STS_INVALID, text.toStdString() }; }

    class Control
    {
    public:
        using Action = std::function<Result(const QJsonObject& arguments)>;

        // Returns empty if the DLL is missing or the version does not fit; reason then holds
        // a sentence about it, and the application runs on without control.
        // dllPath: full path; without it SichttestControl<S>.dll in the folder of the executable.
        static std::unique_ptr<Control> load(const QString& application, const QString& version,
                                             QString* reason = nullptr, const QString& dllPath = {},
                                             const QString& projectFile = {})
        {
            std::string why;
            const std::wstring path = dllPath.toStdWString();
            const QByteArray file = projectFile.toUtf8();
            std::unique_ptr<Session> session = Session::load(application.toUtf8().constData(),
                                                             version.toUtf8().constData(), &why,
                                                             dllPath.isEmpty() ? nullptr : path.c_str(),
                                                             projectFile.isEmpty() ? nullptr : file.constData());
            if (!session)
            {
                if (reason) *reason = QString::fromStdString(why);
                return nullptr;
            }
            std::unique_ptr<Control> c(new Control);
            c->m_session = std::move(session);
            // The waker comes from the reader thread of the DLL; pumping happens in the thread of m_context.
            Control* self = c.get();
            c->m_session->setWaker([self] {
                QMetaObject::invokeMethod(&self->m_context, [self] { self->m_session->pump(); },
                                          Qt::QueuedConnection);
            });
            return c;
        }

        Control(const Control&) = delete;
        Control& operator=(const Control&) = delete;

        // Before or after connect(). false: name invalid or already taken (lastError()).
        bool registerAction(const QString& name, const QString& description, const QString& parameters, Action action,
                            uint32_t flags = 0)
        {
            return m_session->registerAction(
                name.toUtf8().constData(), description.toUtf8().constData(), parameters.toUtf8().constData(),
                [action = std::move(action)](const char* arguments_json) -> Result {
                    const QJsonDocument d = QJsonDocument::fromJson(QByteArray(arguments_json));
                    if (!d.isObject()) return invalid("The arguments are not a JSON object.");
                    return action(d.object());
                },
                flags);
        }

        // From here on the application can be driven. Returns at once.
        bool connect() { return m_session->connect(); }
        // Free message, shown in the status line of the tester.
        bool notify(const QString& text) { return m_session->notify(text.toUtf8().constData()); }
        // STS_DISCONNECTED, STS_CONNECTING, STS_CONNECTED or STS_REJECTED
        int state() const { return m_session->state(); }
        // Reason of the last failure; stays until a new one replaces it (a success does not clear it).
        QString lastError() const { return QString::fromStdString(m_session->lastError()); }
        // Report a named state that the application sets up and tears down again (for example a
        // test database). At any time, also before connect().
        bool reportState(const QString& name, bool standing, const QString& text = {})
        {
            return m_session->reportState(name.toUtf8().constData(), standing, text.toUtf8().constData());
        }
        // Runs in the GUI thread when an existing connection to the tester ends;
        // orderly: the tester was closed (otherwise the connection was lost).
        void onEnd(std::function<void(bool orderly)> callback) { m_session->onEnd(std::move(callback)); }
        // Version of the loaded DLL, for example for the log of the application.
        Version version() const { return m_session->version(); }

    private:
        Control() = default;

        // The order matters: the session ends first (no more waker), then the context.
        QObject m_context;
        std::unique_ptr<Session> m_session;
    };
}

#endif // SICHTTEST_CONTROL_QT_HPP
