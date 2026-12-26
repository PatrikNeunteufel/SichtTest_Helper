// AppControl — the side of the tester in protocol P (specification §4, §5).
//
// Accepts applications that report through the DLL (hallo → willkommen or
// abgelehnt), knows their actions and sends calls. One call runs at a time per
// connection; further ones wait in the queue.

#pragma once

#include "Channel.hpp"

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>

#include <functional>

class QProcess;
class QTextStream;
class QTimer;

namespace sichttest
{
    class AppControl
    {
    public:
        struct Application
        {
            QString name;          // sts_konfig.anwendung — the name the lists use
            QString version;
            QString product;       // version of the DLL (tag of the repository)
            QString s;             // version of interface S, "1.0"
            QString exe;
            QString projectFile;
            qint64 pid = 0;
            int p = 0;             // chosen major version of P
            QJsonArray actions;   // per action: name, beschreibung, parameter, schalter[]
            QJsonObject states; // P 1.1: per reported state name -> { standing, text }
        };

        // status: ok, fehler, unbekannt, ungueltig (from the application) —
        //         timeout, disconnected (from the tester)
        using Done = std::function<void(const QString& status, const QString& text)>;

        AppControl();
        ~AppControl();

        bool startListening(const QString& channel);
        bool isListening() const { return m_channel.isListening(); }
        QString error() const { return m_channel.error(); }

        // Major versions of P the tester speaks. Only the self-test changes them.
        void setVersions(int pMin, int pMax);

        // Empty name: the one connected last.
        const Application* application(const QString& name) const;
        QList<Application> applications() const;
        bool knows(const QString& application, const QString& action) const;

        // timeoutMs <= 0: no time limit (actions with wartet_auf_mensch).
        void call(const QString& application, const QString& action, const QJsonObject& arguments,
                  const QString& base, int timeoutMs, Done done);

        // One line for the status line of the window.
        QString stateText() const;
        QString lastRejection() const { return m_rejection; }

        std::function<void()> onChange;
        std::function<void(const QString& application, const QString& text)> onMessage;
        // A greeted application is gone. orderly: it said goodbye with tschuess.
        std::function<void(const QString& application, bool orderly)> onEnd;

    private:
        struct Request
        {
            qint64 id = 0;
            QByteArray message;
            int timeoutMs = 0;
            Done done;
        };
        struct Connection
        {
            Application app;
            bool greeted = false;
            bool saidGoodbye = false;   // tschuess has arrived
            bool running = false;       // the foremost request has been sent
            QList<Request> queue;
            QTimer* deadline = nullptr;
        };

        void receive(QLocalSocket* s, const QByteArray& json);
        void greet(QLocalSocket* s, const QJsonObject& hello);
        void disconnectFrom(QLocalSocket* s);
        void startNext(QLocalSocket* s);
        void finish(QLocalSocket* s, const QString& status, const QString& text);
        QLocalSocket* findConnection(const QString& application) const;
        void changed() const { if (onChange) onChange(); }

        QObject m_context;
        QHash<QLocalSocket*, Connection> m_connections;
        QList<QLocalSocket*> m_order;   // oldest first
        QString m_rejection;
        qint64 m_nextId = 1;
        int m_pMin;
        int m_pMax;
        ChannelServer m_channel;
    };

    // Part of --selftest: starts the probe (without Qt), which loads the DLL and
    // reports as an application. Returns the number of failed checks.
    int selfTestControl(QTextStream& out);

    // For the self-test: probe and DLL in the build tree. false = not built.
    bool probePaths(QString& exe, QString& dll);
    // Start the probe, connected to the given channel; it names projectFile in its
    // hallo. false = it is not built.
    bool startProbe(QProcess& p, const QString& scenario, const QString& channel,
                          const QString& projectFile = {});
}
