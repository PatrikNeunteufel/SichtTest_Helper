#include "AppControl.hpp"

#include "ProtocolP1.hpp"

#include <sichttest_control.h>

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QProcess>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <QtEndian>

#include <memory>
#include <utility>

#ifdef Q_OS_WIN
#  include <qt_windows.h>
#endif

namespace sichttest
{
    namespace
    {
        // o in the names of P 2; an application with P 1 gets it in German.
        QByteArray toFrame(const QJsonObject& o, int p)
        {
            return QJsonDocument(p == 1 ? p1::fromP2(o) : o).toJson(QJsonDocument::Compact);
        }

        QJsonObject message(const char* name)
        {
            return QJsonObject{ { QStringLiteral("message"), QLatin1String(name) } };
        }
    }

    // The tester speaks the current major version of P and the previous one (§5).
    AppControl::AppControl()
        : m_pMin(STS_P_MAJOR > 1 ? STS_P_MAJOR - 1 : 1)
        , m_pMax(STS_P_MAJOR)
    {
        m_channel.onConnected = [this](QLocalSocket* s) {
            m_connections.insert(s, {});
            m_order.append(s);
        };
        m_channel.onFrame = [this](QLocalSocket* s, const QByteArray& json) { receive(s, json); };
        m_channel.onDisconnected = [this](QLocalSocket* s) { disconnectFrom(s); };
    }

    AppControl::~AppControl()
    {
        m_channel.onConnected = nullptr;
        m_channel.onFrame = nullptr;
        m_channel.onDisconnected = nullptr;
        for (QLocalSocket* s : std::as_const(m_order))
        {
            ChannelServer::send(s, toFrame(message("goodbye"), m_connections[s].app.p));
            s->flush();
        }
    }

    bool AppControl::startListening(const QString& channel)
    {
        const bool good = m_channel.startListening(channel);
        changed();
        return good;
    }

    void AppControl::setVersions(int pMin, int pMax)
    {
        m_pMin = pMin;
        m_pMax = pMax;
    }

    QLocalSocket* AppControl::findConnection(const QString& application) const
    {
        // The newest counts: after a restart the old connection may still exist for a moment.
        for (auto it = m_order.crbegin(); it != m_order.crend(); ++it)
        {
            const Connection& v = m_connections[*it];
            if (v.greeted && (application.isEmpty() || v.app.name == application)) return *it;
        }
        return nullptr;
    }

    const AppControl::Application* AppControl::application(const QString& name) const
    {
        QLocalSocket* s = findConnection(name);
        if (!s) return nullptr;
        return &m_connections.find(s)->app;
    }

    QList<AppControl::Application> AppControl::applications() const
    {
        QList<Application> all;
        for (QLocalSocket* s : m_order)
        {
            const Connection v = m_connections.value(s);
            if (v.greeted) all.append(v.app);
        }
        return all;
    }

    bool AppControl::knows(const QString& applicationName, const QString& action) const
    {
        const Application* a = application(applicationName);
        if (!a) return false;
        for (const QJsonValue& v : a->actions)
            if (v.toObject().value(QStringLiteral("name")).toString() == action) return true;
        return false;
    }

    void AppControl::receive(QLocalSocket* s, const QByteArray& json)
    {
        QJsonObject o = QJsonDocument::fromJson(json).object();
        if (p1::isP1(o)) o = p1::toP2(o);
        const QString kind = o.value(QStringLiteral("message")).toString();
        Connection& v = m_connections[s];

        if (kind == QLatin1String("hello"))
        {
            if (!v.greeted) greet(s, o);
            return;
        }
        if (!v.greeted) return;

        if (kind == QLatin1String("actions"))
        {
            // What is registered later replaces an action of the same name, otherwise it is added.
            const QJsonArray fresh = o.value(QStringLiteral("actions")).toArray();
            for (const QJsonValue& n : fresh)
            {
                const QString name = n.toObject().value(QStringLiteral("name")).toString();
                bool replaced = false;
                for (qsizetype i = 0; i < v.app.actions.size() && !replaced; ++i)
                    if (v.app.actions.at(i).toObject().value(QStringLiteral("name")).toString() == name)
                    {
                        v.app.actions.replace(i, n);
                        replaced = true;
                    }
                if (!replaced) v.app.actions.append(n);
            }
            changed();
        }
        else if (kind == QLatin1String("reply"))
        {
            // A late reply (after the time limit) carries an old id and is dropped.
            if (v.running && !v.queue.isEmpty()
                && o.value(QStringLiteral("id")).toInteger(-1) == v.queue.first().id)
                finish(s, o.value(QStringLiteral("status")).toString(), o.value(QStringLiteral("text")).toString());
        }
        else if (kind == QLatin1String("notice"))
        {
            if (onMessage) onMessage(v.app.name, o.value(QStringLiteral("text")).toString());
        }
        else if (kind == QLatin1String("state"))
        {
            // The application says what it has set up and what no longer stands.
            const QString name = o.value(QStringLiteral("name")).toString();
            if (!name.isEmpty())
            {
                v.app.states.insert(name, QJsonObject{
                    { QStringLiteral("standing"), o.value(QStringLiteral("standing")).toBool() },
                    { QStringLiteral("text"), o.value(QStringLiteral("text")).toString() } });
                changed();
            }
        }
        else if (kind == QLatin1String("goodbye"))
        {
            // The end of the connection follows by itself; only that it was orderly is remembered.
            v.saidGoodbye = true;
        }
        // Unknown messages are ignored (§5).
    }

    void AppControl::greet(QLocalSocket* s, const QJsonObject& hello)
    {
        Connection& v = m_connections[s];
        const QString name = hello.value(QStringLiteral("application")).toString();
        const QString version = hello.value(QStringLiteral("version")).toString();
        const int appMin = hello.value(QStringLiteral("p_min")).toInt();
        const int appMax = hello.value(QStringLiteral("p_max")).toInt();
        const int p = qMin(appMax, m_pMax);
        if (p < qMax(appMin, m_pMin))
        {
            const QString reason = appMin > m_pMax
                ? QStringLiteral("Die Anwendung spricht Protokoll P %1, der Tester höchstens P %2 — bitte den "
                                 "Tester erneuern.").arg(appMin).arg(m_pMax)
                : QStringLiteral("Die Anwendung spricht höchstens Protokoll P %1, der Tester mindestens P %2 — "
                                 "bitte den Pin der Anwendung (sichttest.pin) heben.").arg(appMax).arg(m_pMin);
            m_rejection = QStringLiteral("%1 %2: %3").arg(name, version, reason);
            // No version in common, so the names of both: the DLL finds those it knows.
            QJsonObject rejection = message("rejected");
            rejection.insert(QStringLiteral("reason"), reason);
            rejection.insert(QStringLiteral("nachricht"), QStringLiteral("abgelehnt"));
            rejection.insert(QStringLiteral("grund"), reason);
            ChannelServer::send(s, toFrame(rejection, m_pMax));
            changed();
            return;
        }

        v.app.name = name;
        v.app.version = version;
        v.app.product = hello.value(QStringLiteral("product")).toString();
        v.app.s = hello.value(QStringLiteral("s")).toString();
        v.app.exe = hello.value(QStringLiteral("exe")).toString();
        v.app.projectFile = hello.value(QStringLiteral("project_file")).toString();
        v.app.pid = hello.value(QStringLiteral("pid")).toInteger();
        v.app.p = p;
        v.app.actions = hello.value(QStringLiteral("actions")).toArray();
        v.greeted = true;
        m_rejection.clear();

        QJsonObject welcome = message("welcome");
        welcome.insert(QStringLiteral("p"), p);
        welcome.insert(QStringLiteral("tester"), QStringLiteral(STS_PRODUCT));
        ChannelServer::send(s, toFrame(welcome, p));
        changed();
    }

    void AppControl::disconnectFrom(QLocalSocket* s)
    {
        Connection v = m_connections.take(s);
        m_order.removeAll(s);
        delete v.deadline;
        for (const Request& a : std::as_const(v.queue))
            if (a.done) a.done(QStringLiteral("disconnected"), QStringLiteral("Verbindung zur Anwendung beendet"));
        if (v.greeted && onEnd) onEnd(v.app.name, v.saidGoodbye);
        changed();
    }

    void AppControl::call(const QString& applicationName, const QString& action, const QJsonObject& arguments,
                         const QString& base, int timeoutMs, Done done)
    {
        QLocalSocket* s = findConnection(applicationName);
        if (!s)
        {
            if (done) done(QStringLiteral("disconnected"), QStringLiteral("keine Anwendung verbunden"));
            return;
        }
#ifdef Q_OS_WIN
        // The action may bring its window or a dialog to the front; without this permission Windows
        // would leave the application behind the tester. If it fails, so be it.
        AllowSetForegroundWindow(static_cast<DWORD>(m_connections.value(s).app.pid));
#endif
        Request a;
        a.id = m_nextId++;
        a.timeoutMs = timeoutMs;
        a.done = std::move(done);
        QJsonObject o = message("call");
        o.insert(QStringLiteral("id"), a.id);
        o.insert(QStringLiteral("action"), action);
        o.insert(QStringLiteral("arguments"), arguments);
        o.insert(QStringLiteral("base"), base);
        a.message = toFrame(o, m_connections[s].app.p);
        m_connections[s].queue.append(std::move(a));
        startNext(s);
    }

    void AppControl::startNext(QLocalSocket* s)
    {
        const auto it = m_connections.find(s);
        if (it == m_connections.end() || it->running || it->queue.isEmpty()) return;
        it->running = true;
        ChannelServer::send(s, it->queue.first().message);
        const int deadline = it->queue.first().timeoutMs;
        if (deadline <= 0) return;
        if (!it->deadline)
        {
            it->deadline = new QTimer(&m_context);
            it->deadline->setSingleShot(true);
            QObject::connect(it->deadline, &QTimer::timeout, &m_context, [this, s] {
                const auto v = m_connections.find(s);
                if (v == m_connections.end() || !v->running || v->queue.isEmpty()) return;
                const int ms = v->queue.first().timeoutMs;
                finish(s, QStringLiteral("timeout"),
                       ms % 1000 == 0 ? QStringLiteral("keine Antwort nach %1 s").arg(ms / 1000)
                                      : QStringLiteral("keine Antwort nach %1 ms").arg(ms));
            });
        }
        it->deadline->start(deadline);
    }

    void AppControl::finish(QLocalSocket* s, const QString& status, const QString& text)
    {
        const auto it = m_connections.find(s);
        if (it == m_connections.end() || it->queue.isEmpty()) return;
        const Request a = it->queue.takeFirst();
        it->running = false;
        if (it->deadline) it->deadline->stop();
        // The callback may make new calls or lose the connection — look again afterwards.
        if (a.done) a.done(status, text);
        startNext(s);
    }

    QString AppControl::stateText() const
    {
        if (!m_channel.isListening()) return QStringLiteral("Steuerung aus: %1").arg(m_channel.error());
        QStringList parts;
        for (QLocalSocket* s : m_order)
        {
            const Connection& v = m_connections[s];
            if (v.greeted)
                parts << QStringLiteral("%1 %2 verbunden (%3 Aktionen)")
                             .arg(v.app.name, v.app.version).arg(v.app.actions.size());
        }
        if (parts.isEmpty()) parts << QStringLiteral("lauscht, keine Anwendung verbunden");
        if (!m_rejection.isEmpty()) parts << QStringLiteral("abgelehnt — %1").arg(m_rejection);
        return QStringLiteral("Steuerung: ") + parts.join(QStringLiteral(" · "));
    }

    // ==========================================================================
    // Self-test
    // ==========================================================================

    bool probePaths(QString& exe, QString& dll)
    {
        // The parts lie side by side in the build tree: exec/<target>/bin/<config>/, libs/<target>/bin/<config>/.
        const QString here = QCoreApplication::applicationDirPath();
        exe = here;
        exe.replace(QLatin1String("/exec/Sichttest/"), QLatin1String("/exec/ControlProbe/"));
        exe += QLatin1String("/ControlProbe.exe");
        dll = here;
        dll.replace(QLatin1String("/exec/Sichttest/"), QLatin1String("/libs/SichttestControl/"));
        // The major version of S is in the file name (specification §5).
        dll += QStringLiteral("/SichttestControl%1.dll").arg(STS_S_MAJOR);
        return QFileInfo::exists(exe) && QFileInfo::exists(dll);
    }

    bool startProbe(QProcess& p, const QString& scenario, const QString& channel, const QString& projectFile)
    {
        QString probeExe, dll;
        if (!probePaths(probeExe, dll)) return false;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("SICHTTEST_CHANNEL"), channel);
        env.insert(QStringLiteral("SICHTTEST_EXE"), QStringLiteral("gibt-es-nicht.exe"));
        if (!projectFile.isEmpty()) env.insert(QStringLiteral("CONTROLPROBE_PROJECT"), projectFile);
        p.setProcessEnvironment(env);
        p.setProcessChannelMode(QProcess::MergedChannels);
        p.start(probeExe, { dll, scenario });
        return true;
    }

    int selfTestControl(QTextStream& out)
    {
        int error = 0;
        auto check = [&](bool good, const QString& what) {
            out << (good ? "ok   " : "FAIL ") << what << "\n";
            if (!good) ++error;
        };
        auto waitUntil = [](const std::function<bool()>& done, int ms) {
            QElapsedTimer clock;
            clock.start();
            while (!done() && clock.elapsed() < ms)
            {
                QCoreApplication::processEvents();
                QThread::msleep(5);
            }
            return done();
        };

        const QString here = QCoreApplication::applicationDirPath();
        QString probeExe, dll;
        probePaths(probeExe, dll);
        check(QFileInfo::exists(probeExe), QStringLiteral("ControlProbe ist gebaut: %1").arg(probeExe));
        check(QFileInfo::exists(dll), QStringLiteral("DLL ist gebaut: %1").arg(dll));
        if (!QFileInfo::exists(probeExe) || !QFileInfo::exists(dll)) return error;

        // In the build tree: the product version comes as a define from Solution.json, and the template
        // of the file VERSION in the package names S and P like the header (specification §9).
        {
            QDir d(here);
            for (int n = 0; n < 10 && !d.exists(QStringLiteral("Solution.json")); ++n)
                if (!d.cdUp()) break;
            QFile f(d.filePath(QStringLiteral("Solution.json")));
            if (f.open(QIODevice::ReadOnly))
            {
                const QString version = QJsonDocument::fromJson(f.readAll()).object()
                    .value(QStringLiteral("solution")).toObject().value(QStringLiteral("version")).toString();
                check(version == QLatin1String(STS_PRODUCT),
                       QStringLiteral("STS_PRODUCT (%1) ist die Version aus Solution.json (%2)")
                           .arg(QLatin1String(STS_PRODUCT), version));
            }
            QFile v(d.filePath(QStringLiteral("packaging/VERSION.in")));
            if (v.open(QIODevice::ReadOnly))
            {
                const QStringList lines = QString::fromUtf8(v.readAll()).split(QLatin1Char('\n'));
                QStringList clean;
                for (const QString& z : lines) clean.append(z.trimmed());
                check(clean.contains(QStringLiteral("s=%1.%2").arg(STS_S_MAJOR).arg(STS_S_MINOR))
                       && clean.contains(QStringLiteral("p=%1").arg(STS_P_MAJOR))
                       && clean.contains(QStringLiteral("produkt=@VERSION@")),
                       QStringLiteral("packaging/VERSION.in nennt S %1.%2 und P %3 wie der Kopf")
                           .arg(STS_S_MAJOR).arg(STS_S_MINOR).arg(STS_P_MAJOR));
            }
        }

        // A name of its own, so that the test does not disturb a running tester.
        const QString channel = QStringLiteral("sichttest-selftest-%1").arg(QCoreApplication::applicationPid());
        auto startExeWith = [&](QProcess& p, const QString& exe, const QStringList& arguments, const QString& channelName) {
            QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
            // One application names the channel the way it was named up to v0.4.0.
            env.insert(arguments.contains(QLatin1String("farewell")) ? QStringLiteral("SICHTTEST_KANAL")
                                                            : QStringLiteral("SICHTTEST_CHANNEL"), channelName);
            // The DLL must not start a tester here.
            env.insert(QStringLiteral("SICHTTEST_EXE"), here + QStringLiteral("/gibt-es-nicht.exe"));
            p.setProcessEnvironment(env);
            p.setProcessChannelMode(QProcess::MergedChannels);
            p.start(exe, arguments);
        };
        auto launch = [&](QProcess& p, const QString& scenario, const QString& channelName) {
            startExeWith(p, probeExe, { dll, scenario }, channelName);
        };
        auto waitForEnd = [&](QProcess& p, int ms) {
            const bool ended = waitUntil([&] { return p.state() == QProcess::NotRunning; }, ms);
            if (!ended) p.kill();
            p.waitForFinished(2000);
            const QString text = QString::fromUtf8(p.readAll());
            const QStringList lines = text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
            for (const QString& z : lines) out << "     | " << z.trimmed() << "\n";
            return ended && p.exitStatus() == QProcess::NormalExit ? text : QString();
        };

        // 1. Without a tester: versions, rejection by S, registering actions, no tester reachable.
        {
            QProcess p;
            launch(p, QStringLiteral("local"), channel + QStringLiteral("-niemand"));
            const QString text = waitForEnd(p, 15000);
            check(!text.isEmpty() && p.exitCode() == 0,
                   QStringLiteral("ControlProbe »local« meldet keine gescheiterte Prüfung (Exit %1)").arg(p.exitCode()));
        }

        // 2. With a tester.
        AppControl st;
        QStringList messages;
        st.onMessage = [&](const QString&, const QString& text) { messages << text; };
        check(st.startListening(channel), QStringLiteral("Tester lauscht auf \\\\.\\pipe\\%1").arg(channel));
        {
            AppControl second;
            const bool isListening = second.startListening(channel);
            check(!isListening,
                   QStringLiteral("ein zweiter Tester lauscht nicht auf demselben Kanal (»%1«)").arg(second.error()));
        }

        const QString g = QStringLiteral("ControlProbe");
        QProcess app;
        launch(app, QStringLiteral("application"), channel);
        check(waitUntil([&] { return st.application(g) != nullptr; }, 10000),
               QStringLiteral("die Anwendung meldet sich mit hello und wird begrüßt"));
        if (const AppControl::Application* a = st.application(g))
        {
            check(a->version == QLatin1String("1.2.3") && a->s == QStringLiteral("%1.%2").arg(STS_S_MAJOR).arg(STS_S_MINOR) && a->p == STS_P_MAJOR
                   && a->product == QLatin1String(STS_PRODUCT),
                   QStringLiteral("hello trägt Version, S, P und Produkt"));
            check(a->pid == app.processId() && QFileInfo(a->exe) == QFileInfo(probeExe),
                   QStringLiteral("hello trägt Pid und Pfad der Exe"));
            QStringList endFlags;
            for (const QJsonValue& v : a->actions)
                if (v.toObject().value(QStringLiteral("name")).toString() == QLatin1String("ende"))
                    endFlags = v.toObject().value(QStringLiteral("flags")).toVariant().toStringList();
            check(a->actions.size() == 10 && st.knows(g, QStringLiteral("echo"))
                   && endFlags == QStringList{ QStringLiteral("ends_application") },
                   QStringLiteral("zehn Aktionen gemeldet, Schalter als Wörter (gezählt %1)").arg(a->actions.size()));
        }
        // What the application reported before connecting arrives after the hello.
        auto probeState = [&]() {
            const AppControl::Application* a = st.application(g);
            return a ? a->states.value(QStringLiteral("probe")).toObject() : QJsonObject();
        };
        check(waitUntil([&] { return probeState().value(QStringLiteral("standing")).toBool(); }, 3000)
               && probeState().value(QStringLiteral("text")).toString() == QLatin1String("steht schon"),
               QStringLiteral("Zustand: ein vor dem Verbinden gemeldeter Zustand kommt nach dem hello an"));

        struct Outcome { QString status; QString text; bool present = false; };
        auto call = [&](const QString& application, const QString& action, const QJsonObject& arguments,
                        int timeoutMs) {
            auto e = std::make_shared<Outcome>();
            st.call(application, action, arguments, QStringLiteral("C:/basis"), timeoutMs,
                    [e](const QString& status, const QString& text) { e->status = status; e->text = text; e->present = true; });
            waitUntil([&] { return e->present; }, 15000);
            return *e;
        };
        auto toObjectFrom = [](const QString& text) { return QJsonDocument::fromJson(text.toUtf8()).object(); };

        const QJsonObject arg{ { QStringLiteral("text"), QStringLiteral("Grüße \"zitiert\"\n\\ Ende") },
                               { QStringLiteral("zahl"), 3 } };
        Outcome e = call(g, QStringLiteral("echo"), arg, 5000);
        check(e.status == QLatin1String("ok") && toObjectFrom(e.text) == arg,
               QStringLiteral("Aufruf: Argumente kommen unverändert im Rückruf an (Umlaute, Anführungszeichen)"));

        const QJsonObject large{ { QStringLiteral("fuell"), QString(300000, QLatin1Char('x')) } };
        e = call(g, QStringLiteral("echo"), large, 5000);
        check(e.status == QLatin1String("ok") && toObjectFrom(e.text) == large,
               QStringLiteral("Aufruf und Antwort mit 300 kB"));

        e = call(g, QStringLiteral("gibt_es_nicht"), {}, 5000);
        check(e.status == QLatin1String("unknown"), QStringLiteral("unbekannte Aktion: Status unknown (»%1«)").arg(e.text));
        e = call(g, QStringLiteral("scheitert"), {}, 5000);
        check(e.status == QLatin1String("error") && e.text == QLatin1String("absichtlich gescheitert"),
               QStringLiteral("gescheiterte Aktion: Status error mit dem Text der Anwendung"));
        e = call(g, QStringLiteral("ungueltig"), {}, 5000);
        check(e.status == QLatin1String("invalid"), QStringLiteral("unpassende Argumente: Status invalid"));

        e = call(g, QStringLiteral("pumpt"), {}, 5000);
        check(e.status == QLatin1String("ok") && e.text == QLatin1String("0"),
               QStringLiteral("Wiedereintritt: sts_pump() im Rückruf führt nichts aus (liefert %1)").arg(e.text));

        e = call(g, QStringLiteral("schlaeft"), {}, 300);
        check(e.status == QLatin1String("timeout"), QStringLiteral("Fristablauf: »%1«").arg(e.text));
        e = call(g, QStringLiteral("echo"), arg, 5000);
        check(e.status == QLatin1String("ok") && toObjectFrom(e.text) == arg,
               QStringLiteral("die verspätete Antwort wird verworfen, der nächste Aufruf bekommt seine eigene"));

        e = call(g, QStringLiteral("meldet"), {}, 5000);
        check(e.status == QLatin1String("ok") && messages.contains(QStringLiteral("Meldung aus der Aktion")),
               QStringLiteral("sts_notify() kommt als Meldung im Tester an"));

        e = call(g, QStringLiteral("spaet"), {}, 5000);
        check(e.status == QLatin1String("ok")
               && waitUntil([&] { return st.knows(g, QStringLiteral("nachgemeldet")); }, 2000),
               QStringLiteral("eine nach dem Verbinden angemeldete Aktion wird nachgemeldet"));
        e = call(g, QStringLiteral("nachgemeldet"), arg, 5000);
        check(e.status == QLatin1String("ok") && toObjectFrom(e.text) == arg,
               QStringLiteral("die nachgemeldete Aktion lässt sich aufrufen"));

        e = call(g, QStringLiteral("raeumt"), {}, 5000);
        check(e.status == QLatin1String("ok")
               && waitUntil([&] { return probeState().contains(QStringLiteral("standing"))
                                        && !probeState().value(QStringLiteral("standing")).toBool(); }, 3000)
               && probeState().value(QStringLiteral("text")).toString() == QStringLiteral("abgeräumt"),
               QStringLiteral("Zustand: eine Änderung kommt sofort an (steht nicht mehr)"));

        e = call(g, QStringLiteral("ende"), {}, 5000);
        const QString output = waitForEnd(app, 5000);
        check(e.status == QLatin1String("ok") && !output.isEmpty() && app.exitCode() == 0,
               QStringLiteral("Aktion »ende«: Antwort kommt noch, die Anwendung endet von selbst (Exit %1)")
                   .arg(app.exitCode()));
        check(waitUntil([&] { return st.application(g) == nullptr; }, 2000),
               QStringLiteral("der Tester bemerkt das Ende der Verbindung"));

        // If the tester closes, the application is told.
        {
            const QString ownChannel = channel + QStringLiteral("-abschied");
            QProcess p;
            {
                AppControl brief;
                brief.startListening(ownChannel);
                launch(p, QStringLiteral("farewell"), ownChannel);
                check(waitUntil([&] { return brief.application(g) != nullptr; }, 10000),
                       QStringLiteral("Abschied: die Anwendung meldet sich über den früheren Namen des Kanals"));
            }   // the tester ends and says goodbye
            const QString text = waitForEnd(p, 10000);
            check(!text.isEmpty() && p.exitCode() == 0,
                   QStringLiteral("Abschied: die Anwendung erfährt das geordnete Ende des Testers (Exit %1)").arg(p.exitCode()));
        }

        // The application ends while unread messages are still in the channel.
        {
            const QString ownChannel = channel + QStringLiteral("-kurz");
            AppControl reader;
            int orderly = -1;
            reader.onEnd = [&](const QString&, bool g) { orderly = g ? 1 : 0; };
            QString lastText;
            reader.onChange = [&]() {
                if (const AppControl::Application* a = reader.application(g))
                    lastText = a->states.value(QStringLiteral("probe")).toObject().value(QStringLiteral("text")).toString();
            };
            reader.startListening(ownChannel);
            QProcess p;
            launch(p, QStringLiteral("brief"), ownChannel);
            const bool greeted = waitUntil([&] { return reader.application(g) != nullptr; }, 10000);
            // From here on the tester does not read: no pass of the event loop until the application is gone.
            p.waitForFinished(10000);
            const bool gone = p.state() == QProcess::NotRunning;
            waitUntil([&] { return orderly >= 0; }, 3000);
            check(greeted && gone && lastText == QLatin1String("drei") && orderly == 1,
                   QStringLiteral("ungelesen im Kanal: Zustände und goodbye kommen noch an, nachdem die Anwendung geendet hat "
                                  "(letzter »%1«, geordnet %2)").arg(lastText).arg(orderly));
        }

        // 3. The headers for C++ and for Qt: one application each that uses only the header.
        {
            const QString k = QStringLiteral("ControlProbeHeader");
            QProcess p;
            launch(p, QStringLiteral("header"), channel);
            check(waitUntil([&] { return st.application(k) != nullptr; }, 10000),
                   QStringLiteral("Kopf für C++: die Anwendung meldet sich"));
            e = call(k, QStringLiteral("echo"), arg, 5000);
            check(e.status == QLatin1String("ok") && toObjectFrom(e.text) == arg,
                   QStringLiteral("Kopf für C++: ein Lambda als Aktion bekommt die Argumente"));
            e = call(k, QStringLiteral("wirft"), {}, 5000);
            check(e.status == QLatin1String("error") && e.text.contains(QLatin1String("absichtlich")),
                   QStringLiteral("Kopf für C++: eine Ausnahme in der Aktion wird zum Status error (»%1«)").arg(e.text));
            e = call(k, QStringLiteral("ende"), {}, 5000);
            const QString text = waitForEnd(p, 5000);
            check(e.status == QLatin1String("ok") && !text.isEmpty() && p.exitCode() == 0,
                   QStringLiteral("Kopf für C++: ControlProbe meldet keine gescheiterte Prüfung (Exit %1)").arg(p.exitCode()));
        }
        {
            QString probeQtExe = here;
            probeQtExe.replace(QLatin1String("/exec/Sichttest/"), QLatin1String("/exec/ControlProbeQt/"));
            probeQtExe += QLatin1String("/ControlProbeQt.exe");
            check(QFileInfo::exists(probeQtExe), QStringLiteral("ControlProbeQt ist gebaut: %1").arg(probeQtExe));
            const QString q = QStringLiteral("ControlProbeQt");
            QProcess p;
            startExeWith(p, probeQtExe, { dll }, channel);
            check(waitUntil([&] { return st.application(q) != nullptr; }, 10000),
                   QStringLiteral("Kopf für Qt: die Anwendung meldet sich"));
            e = call(q, QStringLiteral("echo"), arg, 5000);
            check(e.status == QLatin1String("ok") && toObjectFrom(e.text) == arg,
                   QStringLiteral("Kopf für Qt: die Aktion bekommt die Argumente als QJsonObject"));
            e = call(q, QStringLiteral("faden"), {}, 5000);
            check(e.status == QLatin1String("ok") && e.text == QLatin1String("gui"),
                   QStringLiteral("Kopf für Qt: die Aktion läuft im GUI-Thread (»%1«)").arg(e.text));
            e = call(q, QStringLiteral("wirft"), {}, 5000);
            check(e.status == QLatin1String("error") && e.text.contains(QLatin1String("absichtlich")),
                   QStringLiteral("Kopf für Qt: eine Ausnahme in der Aktion wird zum Status error"));
            e = call(q, QStringLiteral("ende"), {}, 5000);
            const QString text = waitForEnd(p, 5000);
            check(e.status == QLatin1String("ok") && !text.isEmpty() && p.exitCode() == 0,
                   QStringLiteral("Kopf für Qt: ControlProbe meldet keine gescheiterte Prüfung (Exit %1)").arg(p.exitCode()));
        }

        // 4. Rejection: the tester pretends to be too new (speaks only later versions of P).
        st.setVersions(STS_P_MAJOR + 1, STS_P_MAJOR + 2);
        {
            QProcess p;
            launch(p, QStringLiteral("application"), channel);
            const QString text = waitForEnd(p, 10000);
            check(text.contains(QLatin1String("rejected by the tester: ")) && text.contains(QLatin1String("sichttest.pin")) && p.exitCode() == 0,
                   QStringLiteral("zu alte Anwendung: die DLL meldet den Zustand rejected mit dem Grund"));
            check(st.lastRejection().contains(QLatin1String("Pin")) && st.application(g) == nullptr,
                   QStringLiteral("der Tester nennt die Ablehnung und führt die Anwendung nicht als verbunden"));
        }
        // 5. P 1: an application with the DLL up to v0.4.0. It speaks German names; inside the tester
        // everything looks as with P 2. A socket plays its DLL.
        st.setVersions(STS_P_MAJOR - 1, STS_P_MAJOR);
        {
            const QString old = QStringLiteral("OldProbe");
            QLocalSocket socket;
            QList<QJsonObject> received;
            QByteArray buffer;
            auto sendText = [&](const QByteArray& json) {
                const quint32 n = qToLittleEndian<quint32>(quint32(json.size()));
                socket.write(reinterpret_cast<const char*>(&n), 4);
                socket.write(json);
                socket.flush();
            };
            QObject::connect(&socket, &QLocalSocket::readyRead, &socket, [&] {
                buffer += socket.readAll();
                while (buffer.size() >= 4)
                {
                    const qsizetype n = qFromLittleEndian<quint32>(buffer.constData());
                    if (buffer.size() < 4 + n) return;
                    received.append(QJsonDocument::fromJson(buffer.mid(4, n)).object());
                    buffer.remove(0, 4 + n);
                }
            });
            auto textOf = [](const QJsonObject& o, const char* key) { return o.value(QLatin1String(key)).toString(); };
            socket.connectToServer(channel);
            check(socket.waitForConnected(3000), QStringLiteral("P 1: die alte Anwendung findet den Kanal"));
            sendText(R"({"nachricht":"hallo","p_min":1,"p_max":1,"s":"1.1","produkt":"0.4.0","anwendung":"OldProbe","version":"3.2.1",
                "exe":"C:/alt/Old.exe","pid":1,"projekt_datei":"C:/alt/p.json","aktionen":[{"name":"tu","beschreibung":"Tut","parameter":"wert=<x>",
                "schalter":["fragt_nach","nur_erstlauf","wartet_auf_mensch","beendet_anwendung"]}]})");
            check(waitUntil([&] { return st.application(old) && !received.isEmpty(); }, 3000)
                   && textOf(received.first(), "nachricht") == QLatin1String("willkommen") && received.first().value(QStringLiteral("p")).toInt() == 1
                   && !received.first().contains(QStringLiteral("message")),
                   QStringLiteral("P 1: hallo wird mit willkommen und P 1 beantwortet, nur mit deutschen Namen"));
            if (const AppControl::Application* a = st.application(old))
            {
                const QJsonObject action = a->actions.first().toObject();
                check(a->p == 1 && a->version == QLatin1String("3.2.1") && a->product == QLatin1String("0.4.0") && a->s == QLatin1String("1.1")
                       && a->projectFile == QLatin1String("C:/alt/p.json") && textOf(action, "description") == QLatin1String("Tut")
                       && textOf(action, "parameters") == QLatin1String("wert=<x>")
                       && action.value(QStringLiteral("flags")).toVariant().toStringList()
                              == QStringList{ QStringLiteral("asks_first"), QStringLiteral("first_run_only"),
                                              QStringLiteral("waits_for_human"), QStringLiteral("ends_application") },
                       QStringLiteral("P 1: Angaben, Aktionen und alle vier Schalter kommen unter den Namen von P 2 an"));
            }
            sendText(R"({"nachricht":"aktionen","aktionen":[{"name":"spaeter","schalter":["fragt_nach"]}]})");
            sendText(R"({"nachricht":"zustand","name":"db","steht":true,"text":"offen"})");
            const qsizetype before = messages.size();
            sendText(R"({"nachricht":"meldung","text":"von früher"})");
            check(waitUntil([&] { return messages.size() > before; }, 3000) && messages.last() == QStringLiteral("von früher")
                   && st.knows(old, QStringLiteral("spaeter"))
                   && st.application(old)->states.value(QStringLiteral("db")).toObject().value(QStringLiteral("standing")).toBool(),
                   QStringLiteral("P 1: nachgemeldete Aktion, Zustand und Meldung kommen an"));

            // The names inside "argumente" belong to the application, also if P has a word like it.
            const QJsonObject own{ { QStringLiteral("action"), QStringLiteral("x") }, { QStringLiteral("wert"), 1 }, { QStringLiteral("base"), QStringLiteral("y") } };
            const QList<std::pair<QString, QString>> statuses{
                { QStringLiteral("ok"), QStringLiteral("ok") }, { QStringLiteral("fehler"), QStringLiteral("error") },
                { QStringLiteral("unbekannt"), QStringLiteral("unknown") }, { QStringLiteral("ungueltig"), QStringLiteral("invalid") } };
            bool calls = true;
            for (const auto& [german, english] : statuses)
            {
                received.clear();
                QString got;
                st.call(old, QStringLiteral("tu"), own, QStringLiteral("C:/basis"), 3000, [&got](const QString& status, const QString&) { got = status; });
                waitUntil([&] { return !received.isEmpty(); }, 3000);
                const QJsonObject r = received.isEmpty() ? QJsonObject() : received.first();
                calls = calls && textOf(r, "nachricht") == QLatin1String("aufruf") && textOf(r, "aktion") == QLatin1String("tu")
                     && textOf(r, "basis") == QLatin1String("C:/basis") && r.value(QStringLiteral("argumente")).toObject() == own;
                sendText(QStringLiteral(R"({"nachricht":"antwort","id":%1,"status":"%2","text":""})")
                             .arg(r.value(QStringLiteral("id")).toInteger()).arg(german).toUtf8());
                waitUntil([&] { return !got.isEmpty(); }, 3000);
                calls = calls && got == english;
            }
            check(calls, QStringLiteral("P 1: aufruf mit deutschen Namen, Argumente unverändert; alle vier Status kommen englisch zurück"));
            int orderly = -1;
            st.onEnd = [&](const QString&, bool good) { orderly = good ? 1 : 0; };
            sendText(R"({"nachricht":"tschuess"})");
            socket.disconnectFromServer();
            check(waitUntil([&] { return orderly >= 0; }, 3000) && orderly == 1, QStringLiteral("P 1: tschuess gilt als geordnetes Ende"));
            st.onEnd = nullptr;
        }
        return error;
    }
}
