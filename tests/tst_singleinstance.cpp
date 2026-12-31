#include <QtTest>

#include "SingleInstanceGuard.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocalSocket>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QTemporaryDir>

#ifdef Q_OS_UNIX
#include <algorithm>
#include <csignal>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

class TestSingleInstance : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void primaryAcquiresLock();
    void secondaryFailsLockAndTriggersShow();
    void lockFreedOnDestruction();
    void sendShowFailsWithoutServer();
    void ignoresNonShowMessages();
    void recoversLockLeftBehindByCrash();
    // Security hardening: lock nonce + peer credentials + absolute socket path
    void rejectsShowWithoutTheNonce();
    void nonceFileIsOwnerOnlyAndRemovedWithTheLock();
    void peerIsSameUserChecksOwnSockets();
    void acceptsAnAbsoluteServerName();
    void refusesSymlinkLockDirAndNeverWritesNonceThroughSymlink();

private:
    QTemporaryDir m_tempDir;
    QString m_lockPath;
    QString m_serverName;
};

void TestSingleInstance::init()
{
    const quint64 id = QRandomGenerator::global()->generate64();
    m_lockPath = m_tempDir.filePath(QStringLiteral("instance-%1.lock").arg(id));
    m_serverName = QStringLiteral("egoboard-test-%1").arg(id);
}

void TestSingleInstance::primaryAcquiresLock()
{
    SingleInstanceGuard guard(m_lockPath, m_serverName);
    QVERIFY(guard.tryLock());
}

void TestSingleInstance::secondaryFailsLockAndTriggersShow()
{
    auto primary = std::make_unique<SingleInstanceGuard>(m_lockPath, m_serverName);
    QVERIFY(primary->tryLock());

    QSignalSpy showSpy(primary.get(), &SingleInstanceGuard::showRequested);

    // Second guard with identical lock path and server name
    SingleInstanceGuard secondary(m_lockPath, m_serverName);
    QVERIFY(!secondary.tryLock());

    // Second instance sends show request to the first
    QVERIFY(secondary.sendShow());

    // First instance should receive showRequested
    QTRY_COMPARE(showSpy.count(), 1);
}

void TestSingleInstance::lockFreedOnDestruction()
{
    {
        SingleInstanceGuard guard1(m_lockPath, m_serverName);
        QVERIFY(guard1.tryLock());
    } // guard1 destroyed here, lock and socket server cleaned up

    // guard2 can now acquire the lock
    SingleInstanceGuard guard2(m_lockPath, m_serverName);
    QVERIFY(guard2.tryLock());
}

void TestSingleInstance::sendShowFailsWithoutServer()
{
    SingleInstanceGuard guard(m_lockPath, m_serverName);
    QVERIFY(!guard.sendShow());
}

void TestSingleInstance::ignoresNonShowMessages()
{
    SingleInstanceGuard primary(m_lockPath, m_serverName);
    QVERIFY(primary.tryLock());
    QSignalSpy showSpy(&primary, &SingleInstanceGuard::showRequested);

    QLocalSocket socket;
    socket.connectToServer(m_serverName);
    QVERIFY(socket.waitForConnected(300));
    QVERIFY(socket.write("hide\n") > 0);
    QVERIFY(socket.waitForBytesWritten(300));
    socket.disconnectFromServer();
    QTest::qWait(50);
    QCOMPARE(showSpy.count(), 0);
}

void TestSingleInstance::recoversLockLeftBehindByCrash()
{
#ifdef Q_OS_UNIX
    // Child takes the lock, then gets SIGKILL: no destructor, no unlock, no
    // socket cleanup. The lock file, nonce file and server socket all survive
    // with a dead PID, which is what a real crash leaves behind.
    const pid_t pid = fork();
    if (pid == 0) {
        SingleInstanceGuard child(m_lockPath, m_serverName);
        if (!child.tryLock())
            _exit(1);
        kill(getpid(), SIGKILL);
        _exit(2); // unreachable: SIGKILL cannot be caught
    }
    QVERIFY(pid > 0);
    int status = 0;
    QCOMPARE(waitpid(pid, &status, 0), pid);
    QVERIFY(WIFSIGNALED(status));
    QCOMPARE(WTERMSIG(status), SIGKILL);
    QVERIFY(QFile::exists(m_lockPath));

    // Startup must recover instead of blocking forever on the stale lock,
    // rotate the nonce, and accept show requests from the new primary.
    SingleInstanceGuard primary(m_lockPath, m_serverName);
    QVERIFY(primary.tryLock());
    QSignalSpy showSpy(&primary, &SingleInstanceGuard::showRequested);
    SingleInstanceGuard secondary(m_lockPath, m_serverName);
    QVERIFY(!secondary.tryLock());
    QVERIFY(secondary.sendShow());
    QTRY_COMPARE(showSpy.count(), 1);
#else
    QSKIP("POSIX-only crash simulation");
#endif
}

void TestSingleInstance::rejectsShowWithoutTheNonce()
{
    SingleInstanceGuard primary(m_lockPath, m_serverName);
    QVERIFY(primary.tryLock());
    QSignalSpy showSpy(&primary, &SingleInstanceGuard::showRequested);

    const auto sendRaw = [this](const QByteArray &line) {
        QLocalSocket socket;
        socket.connectToServer(m_serverName);
        QVERIFY(socket.waitForConnected(300));
        socket.write(line);
        socket.flush();
        socket.waitForBytesWritten(300);
        socket.disconnectFromServer();
    };
    // The protocol is "show <nonce>" — bare or wrong-nonce lines from stray
    // clients must not trigger show.
    sendRaw("show\n");
    sendRaw("show not-the-nonce\n");
    QTest::qWait(50);
    QCOMPARE(showSpy.count(), 0);
}

void TestSingleInstance::nonceFileIsOwnerOnlyAndRemovedWithTheLock()
{
    const QString noncePath = m_lockPath + QStringLiteral(".nonce");
    {
        SingleInstanceGuard primary(m_lockPath, m_serverName);
        QVERIFY(primary.tryLock());
        const QFileInfo info(noncePath);
        QVERIFY(info.exists());
        const QFile::Permissions perms = info.permissions();
        QVERIFY(!(perms & (QFile::ReadGroup | QFile::WriteGroup | QFile::ReadOther
                           | QFile::WriteOther)));
    }
    QVERIFY(!QFileInfo::exists(noncePath)); // released with the lock
}

void TestSingleInstance::peerIsSameUserChecksOwnSockets()
{
#ifdef Q_OS_UNIX
    int fds[2] = {-1, -1};
    QVERIFY(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
    QVERIFY(SingleInstanceGuard::peerIsSameUser(fds[0]));
    QVERIFY(SingleInstanceGuard::peerIsSameUser(fds[1]));
    ::close(fds[0]);
    ::close(fds[1]);
#endif
#ifdef Q_OS_LINUX
    QVERIFY(!SingleInstanceGuard::peerIsSameUser(-1)); // garbage descriptor
#endif
}

void TestSingleInstance::acceptsAnAbsoluteServerName()
{
    // The default server name is an absolute path under the per-UID runtime
    // dir; the guard must accept one (and the protocol still works over it).
    const QString socketPath = m_tempDir.filePath(QStringLiteral("absolute.sock"));
    SingleInstanceGuard guard(m_lockPath, socketPath);
    QVERIFY(guard.tryLock());
    QSignalSpy showSpy(&guard, &SingleInstanceGuard::showRequested);

    SingleInstanceGuard secondary(m_lockPath, socketPath);
    QVERIFY(!secondary.tryLock());
    QVERIFY(secondary.sendShow());
    QTRY_COMPARE(showSpy.count(), 1);
}

void TestSingleInstance::refusesSymlinkLockDirAndNeverWritesNonceThroughSymlink()
{
    // 1) A symlink lock directory is refused and nothing is written into its
    // target directory.
    const QString realDir = m_tempDir.filePath(QStringLiteral("real-lock-dir"));
    QVERIFY(QDir().mkpath(realDir));
    const QString linkDir = m_tempDir.filePath(QStringLiteral("link-lock-dir"));
    QVERIFY(QFile::link(realDir, linkDir));
    QVERIFY(QFileInfo(linkDir).isSymLink());
    {
        SingleInstanceGuard guard(QDir(linkDir).filePath(QStringLiteral("instance.lock")),
                                  m_serverName + QStringLiteral("-a"));
        QVERIFY(!guard.tryLock());
    }
    QVERIFY(!QFile::exists(QDir(realDir).filePath(QStringLiteral("instance.lock.nonce"))));

    // 2) A planted symlink at .nonce is replaced by rename, never followed to
    // truncate the victim file; permissions end owner-only.
    const QString safeDir = m_tempDir.filePath(QStringLiteral("safe-lock-dir"));
    QVERIFY(QDir().mkpath(safeDir));
    const QString victimPath = QDir(safeDir).filePath(QStringLiteral("victim.txt"));
    {
        QFile victim(victimPath);
        QVERIFY(victim.open(QIODevice::WriteOnly));
        QCOMPARE(victim.write("DO NOT CLOBBER"), qint64(14));
    }
    const QString noncePath = QDir(safeDir).filePath(QStringLiteral("instance.lock.nonce"));
    QVERIFY(QFile::link(victimPath, noncePath));
    QVERIFY(QFileInfo(noncePath).isSymLink());

    {
        SingleInstanceGuard guard(QDir(safeDir).filePath(QStringLiteral("instance.lock")),
                                  m_serverName + QStringLiteral("-b"));
        QVERIFY(guard.tryLock());
        QVERIFY(!QFileInfo(noncePath).isSymLink());
        QFile victim(victimPath);
        QVERIFY(victim.open(QIODevice::ReadOnly));
        QCOMPARE(victim.readAll(), QByteArray("DO NOT CLOBBER"));
        victim.close();

        QFile nonce(noncePath);
        QVERIFY(nonce.open(QIODevice::ReadOnly));
        QCOMPARE(nonce.readAll().size(), 16); // 16 hex digits, unchanged contract
        const QFile::Permissions perms = QFileInfo(noncePath).permissions();
        QVERIFY(!(perms & (QFile::ReadGroup | QFile::ReadOther
                           | QFile::WriteGroup | QFile::WriteOther)));
    }
    QVERIFY(!QFile::exists(noncePath)); // lock holder cleanup unchanged

    // 3) A symlink CHAIN at .nonce (nonce -> mid -> victim) is also replaced
    // at the entry, never followed: the write must not land on the victim and
    // the chain must be gone after the guard takes over.
    const QString chainDir = m_tempDir.filePath(QStringLiteral("chain-lock-dir"));
    QVERIFY(QDir().mkpath(chainDir));
    const QString chainVictim = QDir(chainDir).filePath(QStringLiteral("victim2.txt"));
    {
        QFile victim(chainVictim);
        QVERIFY(victim.open(QIODevice::WriteOnly));
        QCOMPARE(victim.write("SECOND VICTIM"), qint64(13));
    }
    const QString midLink = QDir(chainDir).filePath(QStringLiteral("mid.link"));
    const QString chainNonce = QDir(chainDir).filePath(QStringLiteral("instance.lock.nonce"));
    QVERIFY(QFile::link(chainVictim, midLink));
    QVERIFY(QFile::link(midLink, chainNonce));

    {
        SingleInstanceGuard guard(QDir(chainDir).filePath(QStringLiteral("instance.lock")),
                                  m_serverName + QStringLiteral("-c"));
        QVERIFY(guard.tryLock());
        QVERIFY(!QFileInfo(chainNonce).isSymLink()); // chain replaced, not followed
        QVERIFY(QFileInfo(midLink).isSymLink()); // middle link untouched
        QFile victim(chainVictim);
        QVERIFY(victim.open(QIODevice::ReadOnly));
        QCOMPARE(victim.readAll(), QByteArray("SECOND VICTIM"));
        QFile nonce(chainNonce);
        QVERIFY(nonce.open(QIODevice::ReadOnly));
        const QByteArray written = nonce.readAll();
        QCOMPARE(written.size(), 16);
        QVERIFY(std::all_of(written.cbegin(), written.cend(), [](char c) {
            return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        }));
    }
    QVERIFY(!QFile::exists(chainNonce));
    QVERIFY(!QFile::exists(QDir(chainDir).filePath(QStringLiteral("instance.lock"))));
}

QTEST_GUILESS_MAIN(TestSingleInstance)
#include "tst_singleinstance.moc"
