#include "SingleInstanceGuard.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocalSocket>

#include <unistd.h>

SingleInstanceGuard::SingleInstanceGuard(const QString &lockFilePath, const QString &serverName,
                                         QObject *parent)
    : QObject(parent)
    , m_lockFilePath(lockFilePath)
    , m_serverName(serverName.trimmed().isEmpty()
                       ? defaultServerName()
                       : serverName)
{
}

SingleInstanceGuard::~SingleInstanceGuard() = default;

QString SingleInstanceGuard::defaultServerName()
{
    // ::getuid() is stable even when $USER is unset/empty; $USER is never
    // consulted for identity.
    return QStringLiteral("egoboard-%1").arg(::getuid());
}

bool SingleInstanceGuard::tryLock()
{
    const QString lockDir = QFileInfo(m_lockFilePath).absolutePath();
    QDir().mkpath(lockDir);
    QFile::setPermissions(lockDir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    m_lockFile = std::make_unique<QLockFile>(m_lockFilePath);
    // A lock is stale when its process is gone (checked via PID) or, as a
    // fallback when liveness cannot be determined, when it is older than this.
    // Disabling the age fallback would wedge startup on such systems.
    m_lockFile->setStaleLockTime(60 * 1000);
    // kLockTimeoutMs (50 ms): a secondary must exit promptly and signal the
    // primary instead of queueing behind the holder.
    if (!m_lockFile->tryLock(kLockTimeoutMs)) {
        m_lockFile.reset();
        return false;
    }

    QLocalServer::removeServer(m_serverName);
    m_server = new QLocalServer(this);
    // Owner-only socket: another UID on /tmp must not squat or signal us.
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    if (!m_server->listen(m_serverName)) {
        qWarning("egoboard: cannot listen on local server %s: %s", qPrintable(m_serverName),
                 qPrintable(m_server->errorString()));
        // A leftover socket file can outlive its process; retry once before
        // degrading to lock-file-only mode.
        QLocalServer::removeServer(m_serverName);
        if (!m_server->listen(m_serverName)) {
            // Lock-file-only mode (P4-11): the instance keeps running, but
            // socket activation is dead. Second launches whose sendShow()
            // fails activate via D-Bus (see main.cpp) instead of finding
            // nothing to signal.
            qWarning("egoboard: activation socket unavailable: %s; running lock-only "
                     "(second launches activate via D-Bus)",
                     qPrintable(m_server->errorString()));
        }
    }
    if (m_server->isListening()) {
        connect(m_server, &QLocalServer::newConnection, this, [this] {
            QLocalSocket *client = m_server->nextPendingConnection();
            if (!client)
                return;
            connect(client, &QLocalSocket::disconnected, client, &QLocalSocket::deleteLater);
            connect(client, &QLocalSocket::readyRead, this, [this, client] {
                // Bounded read: the protocol is a single "show" line.
                if (client->bytesAvailable() > 64)
                    return;
                if (client->readAll().startsWith("show"))
                    emit showRequested();
            });
        });
    }
    return true;
}

bool SingleInstanceGuard::sendShow()
{
    // kSocketTimeoutMs (300 ms) bounds both the connect and the write: a
    // secondary must exit promptly instead of hanging on a dead socket.
    QLocalSocket socket;
    socket.connectToServer(m_serverName);
    if (socket.waitForConnected(kSocketTimeoutMs)) {
        socket.write("show\n");
        socket.flush();
        socket.waitForBytesWritten(kSocketTimeoutMs);
        socket.disconnectFromServer();
        return true;
    }
    // Socket only (P4-11): the D-Bus fallback lives with the caller in
    // main.cpp, which owns the service name and hermetic tests. Keeping it
    // here would make every custom-namespace guard probe the global bus.
    return false;
}
