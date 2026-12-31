#include <QtTest>

#include "StorageManager.h"
#include "VacuumWorker.h"

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>

// Anchors libsqlcipher into the test binary: the QSQLICE driver reaches
// SQLCipher through symbol interposition only when libsqlcipher is loaded
// into the process (see the matching note in tst_encryption).
extern "C" const char *sqlite3_libversion(void);

class TestVacuum : public QObject
{
    Q_OBJECT

private slots:
    void vacuumsExistingDatabase();
    void reportsMissingDatabase();
    void canRunRepeatedly();
    void vacuumsEncryptedDatabaseWithKeyProvider();

private:
    static bool runtimeCipherAvailable();
};

bool TestVacuum::runtimeCipherAvailable()
{
    QTemporaryDir dir;
    if (!dir.isValid())
        return false;
    StorageManager storage(dir.filePath(QStringLiteral("probe.db")));
    return storage.isSqlCipherAvailable();
}

void TestVacuum::vacuumsExistingDatabase()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("vacuum.db"));
    {
        StorageManager storage(path);
        for (int i = 0; i < 20; ++i) {
            ClipboardRecord record;
            record.hash = QByteArrayLiteral("vacuum-") + QByteArray::number(i);
            record.textData = QStringLiteral("payload %1").arg(i);
            record.preview = record.textData;
            record.timestamp = i + 1;
            record.sizeBytes = record.textData.toUtf8().size();
            QVERIFY(storage.insertOrUpdate(record) > 0);
        }
    }
    QVERIFY(QFile::exists(path));

    VacuumWorker worker(path);
    QSignalSpy spy(&worker, &VacuumWorker::finished);
    worker.run();
    QCOMPARE(spy.count(), 1);
    QVERIFY(spy.first().at(0).toBool());
    QVERIFY(spy.first().at(1).toLongLong() >= 0);
    QVERIFY(QFile::exists(path));

    StorageManager reopened(path);
    QCOMPARE(reopened.stats().entryCount, qint64(20));
}

void TestVacuum::reportsMissingDatabase()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("missing/subdir/vacuum.db"));

    VacuumWorker worker(path);
    QSignalSpy spy(&worker, &VacuumWorker::finished);
    worker.run();
    QCOMPARE(spy.count(), 1);
    QVERIFY(!spy.first().at(0).toBool());
    QCOMPARE(spy.first().at(1).toLongLong(), qint64(0));
}

void TestVacuum::canRunRepeatedly()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("repeat.db"));
    StorageManager storage(path);
    ClipboardRecord record;
    record.hash = QByteArrayLiteral("repeat");
    record.textData = QStringLiteral("repeatable");
    record.preview = record.textData;
    record.timestamp = 1;
    QVERIFY(storage.insertOrUpdate(record) > 0);

    VacuumWorker first(path);
    QSignalSpy firstSpy(&first, &VacuumWorker::finished);
    first.run();
    QCOMPARE(firstSpy.count(), 1);
    QVERIFY(firstSpy.first().at(0).toBool());

    VacuumWorker second(path);
    QSignalSpy secondSpy(&second, &VacuumWorker::finished);
    second.run();
    QCOMPARE(secondSpy.count(), 1);
    QVERIFY(secondSpy.first().at(0).toBool());
}

void TestVacuum::vacuumsEncryptedDatabaseWithKeyProvider()
{
    if (!runtimeCipherAvailable())
        QSKIP("SQLCipher not reachable through the QSQLITE driver here");
    QVERIFY(sqlite3_libversion() != nullptr); // interposition anchor is live
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("vacuum-enc.db"));
    const QString key = QStringLiteral("vacuum-encryption-key");
    {
        StorageManager storage(path);
        ClipboardRecord record;
        record.hash = QByteArrayLiteral("vacuum-enc");
        record.textData = QStringLiteral("encrypted payload");
        record.preview = record.textData;
        record.timestamp = 1;
        record.sizeBytes = record.textData.toUtf8().size();
        QVERIFY(storage.insertOrUpdate(record) > 0);
        QVERIFY(storage.changeEncryptionKey(key));
        QVERIFY(storage.isEncrypted());
    }

    // Without the key the vacuum connection cannot even read the file.
    {
        VacuumWorker locked(path);
        QSignalSpy lockedSpy(&locked, &VacuumWorker::finished);
        locked.run();
        QCOMPARE(lockedSpy.count(), 1);
        QVERIFY(!lockedSpy.first().at(0).toBool());
    }

    // With the provider the worker unlocks, compacts, and leaves the
    // encrypted database readable under the same key.
    {
        VacuumWorker worker(path);
        worker.setKeyProvider([key] { return key; });
        QSignalSpy spy(&worker, &VacuumWorker::finished);
        worker.run();
        QCOMPARE(spy.count(), 1);
        QVERIFY2(spy.first().at(0).toBool(), "encrypted vacuum must succeed with the key");
    }

    StorageManager reopened(path);
    QVERIFY(reopened.requiresEncryptionKey());
    QVERIFY(reopened.setEncryptionKey(key));
    QCOMPARE(reopened.stats().entryCount, qint64(1));
}

QTEST_GUILESS_MAIN(TestVacuum)
#include "tst_vacuum.moc"
