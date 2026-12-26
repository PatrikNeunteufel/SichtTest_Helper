// Channel of the tester (specification §4): the tester listens on a named pipe,
// the DLL in the application under test connects.
//
// Frame: 4 bytes length (little endian) + one JSON object in UTF-8.

#pragma once

#include <QByteArray>
#include <QHash>
#include <QLocalServer>
#include <QString>

#include <functional>

class QLocalSocket;

namespace sichttest
{
    class ChannelServer
    {
    public:
        ChannelServer();
        ~ChannelServer();
        ChannelServer(const ChannelServer&) = delete;
        ChannelServer& operator=(const ChannelServer&) = delete;

        // "sichttest-<user>" — on Windows the pipe \\.\pipe\sichttest-<user>.
        // The DLL forms the same name (Session.cpp, channelName).
        static QString channelName();

        // Only one tester listens per user: a named mutex with the name of the channel
        // ensures that. QLocalServer alone would let a second one in
        // (measured 2026-10-09).
        bool startListening(const QString& name);
        void shutdown();
        bool isListening() const { return m_server.isListening(); }
        QString error() const { return m_error; }

        static void send(QLocalSocket* s, const QByteArray& json);

        std::function<void(QLocalSocket*)> onConnected;
        std::function<void(QLocalSocket*, const QByteArray&)> onFrame;
        std::function<void(QLocalSocket*)> onDisconnected;

    private:
        void acceptPending();
        void readFrom(QLocalSocket* s);

        QHash<QLocalSocket*, QByteArray> m_buffers;
        QString m_error;
        void* m_mutex = nullptr;   // HANDLE, Windows only
        QLocalServer m_server;
    };
}
