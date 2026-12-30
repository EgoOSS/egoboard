#include <QtTest>

#include "SingleInstanceGuard.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocalSocket>
#include <QStandardPaths>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QTemporaryDir>

#ifdef Q_OS_UNIX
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
    void defaultServerNameAvoidsNonPrivateRuntimeDirs();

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
}

void TestSingleInstance::defaultServerNameAvoidsNonPrivateRuntimeDirs()
{
    // Security hardening: with XDG_RUNTIME_DIR unset, Qt falls back to the
    // predictable /tmp/runtime-<user> path — and returns an EMPTY location
    // when even that path is squatted by another local user (pre-created
    // world-accessible; the sticky bit stops the unlink). The old code then
    // used the bare relative name "egoboard-<uid>", which QLocalServer
    // resolves under the SHARED /tmp: a squatter could plant that name,
    // harvest the activation nonce from second launches and block socket
    // activation. defaultServerName() must use a runtime dir only when it is
    // genuinely private (0700, uid-owned, not a symlink) and otherwise fall
    // back to the per-user application data location.
    const QByteArray originalRuntime = qgetenv("XDG_RUNTIME_DIR");

    // (a) A genuinely private runtime dir hosts the socket.
    QTemporaryDir privateRuntime;
    QVERIFY(privateRuntime.isValid());
    QVERIFY(QFile::setPermissions(privateRuntime.path(),
                                  QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    qputenv("XDG_RUNTIME_DIR", privateRuntime.path().toUtf8());
    QCOMPARE(SingleInstanceGuard::defaultServerName(),
             QDir(privateRuntime.path()).filePath(QStringLiteral("egoboard.sock")));

    // (b) A shared world-accessible "runtime" dir must never host the socket,
    // whatever Qt substitutes for it (its own private fallback or an empty
    // location, which then resolves to the app-data dir).
    QTemporaryDir sharedRuntime;
    QVERIFY(sharedRuntime.isValid());
    QVERIFY(QFile::setPermissions(sharedRuntime.path(),
                                  QFile::Permissions(QFile::ReadOwner | QFile::WriteOwner
                                                     | QFile::ExeOwner | QFile::ReadGroup
                                                     | QFile::ExeGroup | QFile::ReadOther
                                                     | QFile::ExeOther)));
    qputenv("XDG_RUNTIME_DIR", sharedRuntime.path().toUtf8());
    const QString avoided =
        QDir(sharedRuntime.path()).filePath(QStringLiteral("egoboard.sock"));
    QVERIFY(SingleInstanceGuard::defaultServerName() != avoided);

    // (c) Without any runtime dir the name must still resolve to a
    // per-user, absolute location: Qt then either hands out its own private
    // /tmp/runtime-<user> dir (fine) or an empty location, which the guard
    // resolves to the app-data dir. Either way it must never be the bare
    // "egoboard-<uid>" relative name that QLocalServer would resolve under
    // the SHARED /tmp.
    qunsetenv("XDG_RUNTIME_DIR");
    const QString noRuntime = SingleInstanceGuard::defaultServerName();
    const QString appData =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (!appData.isEmpty())
        QVERIFY2(QFileInfo(noRuntime).isAbsolute(),
                 qPrintable(QStringLiteral("relative activation socket name: %1")
                                .arg(noRuntime)));

    if (originalRuntime.isEmpty())
        qunsetenv("XDG_RUNTIME_DIR");
    else
        qputenv("XDG_RUNTIME_DIR", originalRuntime);
}

QTEST_GUILESS_MAIN(TestSingleInstance)
#include "tst_singleinstance.moc"
