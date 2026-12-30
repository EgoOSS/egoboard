#pragma once

#include <QLocalServer>
#include <QObject>
#include <QLockFile>

#include <memory>

// Ensures only one egoboard instance runs. A second launch signals the first
// one (over a local socket) to show its window, then exits.
//
// Timeouts (P4-11, documented here so they are not magic numbers):
// - tryLock() waits at most kLockTimeoutMs (50 ms) for the QLockFile; on
//   timeout the caller is a secondary and should sendShow() + exit.
// - sendShow() waits at most kSocketTimeoutMs (300 ms) to connect and to
//   write; on timeout the caller must fall back to D-Bus ShowWindow
//   activation (see main.cpp) so the window still appears.
//
// Identity: the socket name is resolved from standard per-user locations,
// never from $USER (which may be empty in minimal environments, e.g. `env -i`
// or systemd service units). Only when neither the runtime dir nor the
// application data location can be resolved does the name fall back to the
// numeric uid ("egoboard-<uid>") instead of producing an invalid socket.
//
// Transport hardening (security, P2):
// - defaultServerName() prefers the per-UID RuntimeLocation when that
//   directory is actually private (0700, uid-owned, not a symlink); otherwise
//   the per-user application data location (also validated by tryLock) —
//   never a predictable shared /tmp name another local user could pre-create
//   (the sticky bit blocks the unlink) to squat the socket or harvest the
//   activation nonce.
// - the server verifies the connecting peer's uid (SO_PEERCRED on Linux).
// - requests carry the random nonce the primary wrote next to the lock file
//   ("show <nonce>"), so a squatted or stale socket cannot be driven by stray
//   clients and a secondary only signals the genuine instance.
class SingleInstanceGuard : public QObject {
    Q_OBJECT
public:
    static constexpr int kLockTimeoutMs = 50;
    static constexpr int kSocketTimeoutMs = 300;
    // Current user's service name: the per-UID RuntimeLocation socket path,
    // else "egoboard-<uid>". Uses ::getuid(); never consults $USER.
    static QString defaultServerName();

    // True when the peer of this socket is the same user (SO_PEERCRED on
    // Linux; unrestricted on platforms without peer credentials — the socket
    // is user-access only there). Exposed for tests.
    static bool peerIsSameUser(qintptr socketDescriptor);

    explicit SingleInstanceGuard(const QString &lockFilePath, const QString &serverName,
                                 QObject *parent = nullptr);
    ~SingleInstanceGuard() override;

    // Attempts to become the running instance. Returns false if another
    // instance already holds the lock (caller should sendShow() and exit).
    // When the lock is acquired but the activation socket cannot be listened
    // on even after one retry, the instance runs lock-only; second launches
    // whose sendShow() fails activate via D-Bus ShowWindow (see main.cpp).
    bool tryLock();
    // Socket only. Returns false when no socket server is listening; the
    // caller (main.cpp) then falls back to D-Bus ShowWindow.
    bool sendShow();

signals:
    void showRequested();

private:
    QString m_lockFilePath;
    QString m_serverName;
    // Random nonce written next to the lock file and required in every
    // "show <nonce>" request (see the header).
    QByteArray m_nonce;
    std::unique_ptr<QLockFile> m_lockFile;
    QLocalServer *m_server = nullptr;
};
