#include "SingleInstanceGuard.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocalSocket>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QStandardPaths>

#include <unistd.h>

#ifdef Q_OS_LINUX
#include <sys/socket.h>
#endif

namespace {
// Suffix of the companion file that holds the activation nonce, written next
// to the lock file (both live in the same owner-only directory).
constexpr QLatin1String kNonceSuffix(".nonce");
} // namespace

SingleInstanceGuard::SingleInstanceGuard(const QString &lockFilePath, const QString &serverName,
                                         QObject *parent)
    : QObject(parent)
    , m_lockFilePath(lockFilePath)
    , m_serverName(serverName.trimmed().isEmpty()
                       ? defaultServerName()
                       : serverName)
{
}

SingleInstanceGuard::~SingleInstanceGuard()
{
    // Only the lock holder owns the nonce file.
    if (m_lockFile)
        QFile::remove(m_lockFilePath + kNonceSuffix);
}

QString SingleInstanceGuard::defaultServerName()
{
    // Per-UID runtime dir first (security hardening): a runtime dir that is
    // ours alone (0700, uid-owned, not a symlink) is the ideal home for the
    // activation socket. ::getuid() is stable even when $USER is unset/empty;
    // $USER is never consulted for identity.
    const QString runtime =
        QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (!runtime.isEmpty()) {
        const QFileInfo info(runtime);
        const QFile::Permissions perms = info.permissions();
        const bool privateDir = info.isDir() && !info.isSymLink()
            && info.ownerId() == uint(::getuid())
            && !(perms & (QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup
                          | QFile::ReadOther | QFile::WriteOther | QFile::ExeOther));
        if (privateDir)
            return QDir(runtime).filePath(QStringLiteral("egoboard.sock"));
        // Not private: with XDG_RUNTIME_DIR unset Qt itself falls back to the
        // predictable /tmp/runtime-<user> path, which another local user can
        // pre-create (the sticky bit stops our removeServer unlink) to squat
        // the activation socket and harvest the activation nonce from second
        // launches. Prefer the validated app-data dir instead.
    }
    // The per-user application data location is 0700 and uid-owned by the
    // time tryLock() listens: it is the same directory the lock-file path
    // (main.cpp) lives in and that tryLock() validates fail-closed.
    const QString appData =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (!appData.isEmpty())
        return QDir(appData).filePath(QStringLiteral("egoboard.sock"));
    // Last resort (no resolvable per-user location): a uid-derived name.
    return QStringLiteral("egoboard-%1").arg(::getuid());
}

bool SingleInstanceGuard::peerIsSameUser(qintptr socketDescriptor)
{
#ifdef Q_OS_LINUX
    if (socketDescriptor < 0)
        return false;
    struct ucred creds = {};
    socklen_t length = sizeof(creds);
    if (::getsockopt(int(socketDescriptor), SOL_SOCKET, SO_PEERCRED, &creds, &length) != 0)
        return false;
    return creds.uid == ::getuid();
#else
    // No peer-credential API: the socket is user-access only (see tryLock),
    // which is all we can assert there.
    Q_UNUSED(socketDescriptor)
    return true;
#endif
}

bool SingleInstanceGuard::tryLock()
{
    const QString lockDir = QFileInfo(m_lockFilePath).absolutePath();
    QDir().mkpath(lockDir);
    QFile::setPermissions(lockDir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    // Fail closed if the lock directory is a symlink, owned by another user or
    // still group/other writable (e.g. a pre-created dir in a shared location):
    // an attacker-writable lock dir can plant .nonce or lock-file symlinks.
    {
        const QFileInfo dirInfo(lockDir);
        const QFile::Permissions perms = dirInfo.permissions();
        if (!dirInfo.isDir() || dirInfo.isSymLink()
            || dirInfo.ownerId() != uint(::getuid())
            || (perms & (QFile::WriteGroup | QFile::WriteOther))) {
            qWarning("egoboard: unsafe lock directory; refusing file lock");
            return false;
        }
    }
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

    // Activation nonce (security hardening): written next to the lock file,
    // owner-only. sendShow() must present it in every request, so a squatted
    // or stale socket cannot be driven by stray clients. Removed again when
    // the lock is released (destructor).
    m_nonce = QByteArray::number(QRandomGenerator::system()->generate64(), 16)
                  .rightJustified(16, '0');
    bool nonceWritten = false;
    {
        // QSaveFile creates a fresh temp file and renames over any planted
        // symlink (never truncating through a symlink like QFile::Truncate),
        // with 0600 set on the temp handle before commit.
        QSaveFile nonceFile(m_lockFilePath + kNonceSuffix);
        nonceFile.setDirectWriteFallback(false);
        if (nonceFile.open(QIODevice::WriteOnly)) {
            nonceFile.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
            nonceWritten = nonceFile.write(m_nonce) == m_nonce.size() && nonceFile.commit();
        }
    }
    if (!nonceWritten) {
        // Never run with an on-disk nonce that differs from m_nonce (sendShow
        // reads the file while the server checks m_nonce) or missing nonce.
        m_nonce.clear();
        m_lockFile->unlock();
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
            // Peer credentials (security hardening): only this user may use
            // the activation socket.
            if (!peerIsSameUser(client->socketDescriptor())) {
                qWarning("egoboard: rejecting activation connection from another user");
                client->abort();
                client->deleteLater();
                return;
            }
            connect(client, &QLocalSocket::disconnected, client, &QLocalSocket::deleteLater);
            connect(client, &QLocalSocket::readyRead, this, [this, client] {
                // Bounded read: the protocol is a single "show <nonce>" line.
                if (client->bytesAvailable() > 64)
                    return;
                // The nonce ties the request to this lock holder's socket
                // (security hardening): stray or stale clients cannot
                // trigger show.
                const QByteArray line = client->readAll().trimmed();
                if (line == "show " + m_nonce)
                    emit showRequested();
            });
        });
    }
    return true;
}

bool SingleInstanceGuard::sendShow()
{
    // The request carries the primary's activation nonce (written next to the
    // lock file when the lock was acquired): the genuine instance accepts
    // nothing else.
    QByteArray nonce;
    {
        QFile nonceFile(m_lockFilePath + kNonceSuffix);
        if (!nonceFile.open(QIODevice::ReadOnly))
            return false; // no nonce: no primary to signal
        // The nonce is 16 hex digits: read at most that (plus slack) so a
        // swollen companion file cannot make a secondary read unboundedly.
        nonce = nonceFile.read(64).trimmed();
    }
    if (nonce.isEmpty())
        return false;

    // kSocketTimeoutMs (300 ms) bounds both the connect and the write: a
    // secondary must exit promptly instead of hanging on a dead socket.
    QLocalSocket socket;
    socket.connectToServer(m_serverName);
    if (socket.waitForConnected(kSocketTimeoutMs)) {
        socket.write("show " + nonce + '\n');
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
