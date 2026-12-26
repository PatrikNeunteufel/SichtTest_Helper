#include "Channel.hpp"

#include "Language.hpp"

#include <QLocalSocket>
#include <QtEndian>

#ifdef Q_OS_WIN
#  include <qt_windows.h>
#endif

namespace sichttest
{
    namespace
    {
        constexpr quint32 kMaxFrame = 16u * 1024u * 1024u;
    }

    ChannelServer::ChannelServer()
    {
        // Only the logged-in user may connect.
        m_server.setSocketOptions(QLocalServer::UserAccessOption);
        QObject::connect(&m_server, &QLocalServer::newConnection, &m_server, [this] { acceptPending(); });
    }

    ChannelServer::~ChannelServer()
    {
        shutdown();
    }

    QString ChannelServer::channelName()
    {
        QString user = qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER"));
        user.replace(QLatin1Char('\\'), QLatin1Char('_'));
        return QStringLiteral("sichttest-") + user;
    }

    bool ChannelServer::startListening(const QString& name)
    {
        shutdown();
#ifdef Q_OS_WIN
        // Global\: pipes are valid for the whole machine, not only for one logon session.
        const QString mutexName = QStringLiteral("Global\\") + name;
        m_mutex = CreateMutexW(nullptr, FALSE, reinterpret_cast<const wchar_t*>(mutexName.utf16()));
        if (!m_mutex || GetLastError() == ERROR_ALREADY_EXISTS)
        {
            shutdown();
            m_error = Texts::tr("another tester is already listening");
            return false;
        }
#endif
        if (!m_server.listen(name))
        {
            const QString reason = m_server.errorString();
            shutdown();
            m_error = reason;
            return false;
        }
        m_error.clear();
        return true;
    }

    void ChannelServer::shutdown()
    {
        m_server.close();
#ifdef Q_OS_WIN
        if (m_mutex) CloseHandle(m_mutex);
#endif
        m_mutex = nullptr;
    }

    void ChannelServer::send(QLocalSocket* s, const QByteArray& json)
    {
        char length[4];
        qToLittleEndian<quint32>(static_cast<quint32>(json.size()), length);
        s->write(length, 4);
        s->write(json);
    }

    void ChannelServer::acceptPending()
    {
        while (QLocalSocket* s = m_server.nextPendingConnection())
        {
            m_buffers.insert(s, {});
            QObject::connect(s, &QLocalSocket::readyRead, &m_server, [this, s] { readFrom(s); });
            QObject::connect(s, &QLocalSocket::disconnected, &m_server, [this, s] {
                if (m_buffers.remove(s) && onDisconnected) onDisconnected(s);
                s->deleteLater();
            });
            if (onConnected) onConnected(s);
            readFrom(s);
        }
    }

    void ChannelServer::readFrom(QLocalSocket* s)
    {
        if (!m_buffers.contains(s)) return;
        m_buffers[s] += s->readAll();
        // A callback may end the connection — then the buffer is gone.
        while (m_buffers.contains(s))
        {
            QByteArray& p = m_buffers[s];
            if (p.size() < 4) return;
            const quint32 n = qFromLittleEndian<quint32>(p.constData());
            if (n > kMaxFrame)
            {
                s->abort();
                return;
            }
            if (p.size() < 4 + qsizetype(n)) return;
            const QByteArray json = p.mid(4, n);
            p.remove(0, 4 + qsizetype(n));
            if (onFrame) onFrame(s, json);
        }
    }
}
