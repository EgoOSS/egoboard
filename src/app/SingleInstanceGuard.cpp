#include "SingleInstanceGuard.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocalSocket>
#include <QRandomGenerator>
#include <QStandardPaths>

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>

#ifdef Q_OS_LINUX
#include <sys/socket.h>
#endif

namespace {
// Suffix of the companion file that holds the activation nonce, written next
// to the lock file (both live in the same owner-only directory).
constexpr QLatin1String kNonceSuffix(".nonce");

// Atomically create-or-replace `path` with `bytes`, never writing through a
// symlink. QSaveFile is deliberately NOT used here: it resolves symlinks
// before creating its temporary file (see QSaveFile::open in Qt 6), so a
// planted `<lock>.nonce -> <victim>` symlink would redirect the write onto
// the victim and destroy it. This helper instead creates a uniquely named
// temporary file with mkstemp (O_CREAT|O_EXCL, mode 0600, never following a
// symlink) and rename(2)s it onto the target: rename replaces the directory
// entry itself — a planted symlink is replaced, its target is never touched.
bool writeNonceFileAtomically(const QString &path, const QByteArray &bytes)
{
    const QByteArray templatePath = QFile::encodeName(path) + ".XXXXXX";
    QByteArray name(templatePath);
    const int fd = ::mkstemp(name.data());
    if (fd < 0)
        return false;
    bool ok = false;
    // mkstemp already created the file with 0600.
    qint64 written = 0;
    while (written < bytes.size()) {
        const ssize_t n = ::write(fd, bytes.constData() + written,
                                  size_t(bytes.size() - written));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        written += n;
    }
    if (written == bytes.size() && ::fsync(fd) == 0) {
        ok = ::close(fd) == 0 && ::rename(name.constData(), QFile::encodeName(path)) == 0;
    } else {
        ::close(fd);
    }
    if (!ok)
        ::unlink(name.constData());
    return ok;
}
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
    // Per-UID runtime dir first (security hardening): XDG_RUNTIME_DIR is
    // 0700 and private to the user, so the socket cannot be squatted from
    // another account — unlike a predictable /tmp name. ::getuid() is stable
    // even when $USER is unset/empty; $USER is never consulted for identity.
    const QString runtime =
        QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (!runtime.isEmpty())
        return QDir(runtime).filePath(QStringLiteral("egoboard.sock"));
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
    // Atomic no-symlink-follow write: a planted .nonce symlink is replaced by
    // the rename, never written through (see writeNonceFileAtomically).
    const bool nonceWritten = writeNonceFileAtomically(m_lockFilePath + kNonceSuffix, m_nonce);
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
