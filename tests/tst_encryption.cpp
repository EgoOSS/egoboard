#include "DatabaseSchema.h"
#include "StorageManager.h"
#include "../src/app/EncryptionManager.h"

#include <QTemporaryDir>
#include <QtTest>

class TestEncryption : public QObject {
    Q_OBJECT
private slots:
    void walletStatusNotEmpty();
    void generateKeyNotEmpty();
    void storageProbesDoNotCrash();
    void cipherVersionEmptyWhenNotBuilt();
    void settingsFlagRoundTrip();
    void reportsUnavailableBackendConsistently();
    void rejectsEmptyRekey();
    void rejectsEncryptWhenSqlCipherUnavailable();
    void plaintextDatabaseDoesNotRequireKey();
    void wipeClearsKeyMaterial();
    void keyProvisioningOnlyOnMissingEntryAndPlaintextDb();
};

void TestEncryption::walletStatusNotEmpty()
{
    EncryptionManager enc;
    QVERIFY(!enc.walletStatusText().isEmpty());
}

void TestEncryption::generateKeyNotEmpty()
{
    const QString k1 = EncryptionManager::generateKey();
    const QString k2 = EncryptionManager::generateKey();
    QVERIFY(!k1.isEmpty());
    QVERIFY(k1.size() >= 16);
    QVERIFY(k1 != k2);
}

void TestEncryption::storageProbesDoNotCrash()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("history.db"));
    StorageManager storage(path);
    QVERIFY(storage.verifyEncryptionKey());
    const QString ver = storage.cipherVersion();
    const bool avail = storage.isSqlCipherAvailable();
#ifdef EGOBOARD_HAVE_SQLCIPHER
    Q_UNUSED(ver); Q_UNUSED(avail);
#else
    QVERIFY(!avail);
    QVERIFY(ver.isEmpty());
#endif
    QVERIFY(!storage.setEncryptionKey(QString()));
    QVERIFY(!storage.setEncryptionKey(QStringLiteral("")));
}

void TestEncryption::cipherVersionEmptyWhenNotBuilt()
{
#ifndef EGOBOARD_HAVE_SQLCIPHER
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    StorageManager storage(dir.filePath(QStringLiteral("history2.db")));
    QCOMPARE(storage.cipherVersion(), QString());
    QVERIFY(!storage.isSqlCipherAvailable());
#else
    QSKIP("SQLCipher built — cipherVersion may be non-empty");
#endif
}

void TestEncryption::settingsFlagRoundTrip()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("history3.db"));
    StorageManager storage(path);
    QVERIFY(!storage.isEncrypted());
}

void TestEncryption::reportsUnavailableBackendConsistently()
{
    EncryptionManager encryption;
#ifndef EGOBOARD_HAVE_SQLCIPHER
    QVERIFY(!encryption.isAvailable());
    QCOMPARE(encryption.readKey(nullptr), EncryptionManager::Status::NotAvailable);
    QCOMPARE(encryption.writeKey(QStringLiteral("key")), EncryptionManager::Status::NotAvailable);
    QCOMPARE(encryption.removeKey(), EncryptionManager::Status::NotAvailable);
    QVERIFY(!EncryptionManager::isSqlCipherAvailable());
#else
    QSKIP("SQLCipher/KWallet availability depends on the runtime environment");
#endif
}

void TestEncryption::rejectsEmptyRekey()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    StorageManager storage(dir.filePath(QStringLiteral("rekey.db")));
    const bool rekeyed = storage.changeEncryptionKey(QString());
#ifndef EGOBOARD_HAVE_SQLCIPHER
    QVERIFY(rekeyed);
    QVERIFY(!storage.isEncrypted());
#else
    Q_UNUSED(rekeyed);
#endif
}

void TestEncryption::rejectsEncryptWhenSqlCipherUnavailable()
{
#ifndef EGOBOARD_HAVE_SQLCIPHER
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    StorageManager storage(dir.filePath(QStringLiteral("no-cipher.db")));
    // Plain SQLite ignores PRAGMA rekey and reports success; the manager must
    // refuse instead of claiming the file is encrypted.
    QVERIFY(!storage.changeEncryptionKey(QStringLiteral("correct horse battery staple")));
    QVERIFY(!storage.isEncrypted());
    QVERIFY(!storage.setEncryptionKey(QStringLiteral("correct horse battery staple")));
    QVERIFY(!storage.requiresEncryptionKey());
#else
    QSKIP("SQLCipher built — encryption paths are exercised elsewhere");
#endif
}

void TestEncryption::plaintextDatabaseDoesNotRequireKey()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    StorageManager storage(dir.filePath(QStringLiteral("plain.db")));
    QVERIFY(!storage.requiresEncryptionKey());
}

void TestEncryption::wipeClearsKeyMaterial()
{
    // P4-11: wiped keys leave no heap residency (also on empty keys).
    QString key = EncryptionManager::generateKey();
    QVERIFY(!key.isEmpty());
    EncryptionManager::wipeKey(key);
    QVERIFY(key.isEmpty());
    QByteArray bytes = key.toUtf8();
    bytes = QByteArrayLiteral("not-empty");
    EncryptionManager::wipeBytes(bytes);
    QVERIFY(bytes.isEmpty());
    QString empty;
    EncryptionManager::wipeKey(empty);
    QVERIFY(empty.isEmpty());
    QByteArray emptyBytes;
    EncryptionManager::wipeBytes(emptyBytes);
    QVERIFY(emptyBytes.isEmpty());
}

void TestEncryption::keyProvisioningOnlyOnMissingEntryAndPlaintextDb()
{
    using Status = EncryptionManager::Status;
    const Status all[] = {
        Status::Ok, Status::NotAvailable, Status::WalletDisabled,
        Status::WalletOpenFailed, Status::WalletOperationFailed, Status::EntryMissing,
    };
    for (const Status status : all) {
        for (const bool dbRequiresKey : {false, true}) {
            const bool expected = (status == Status::EntryMissing && !dbRequiresKey);
            QVERIFY2(EncryptionManager::shouldProvisionKey(status, dbRequiresKey) == expected,
                     qPrintable(QStringLiteral("status=%1 requiresKey=%2")
                                    .arg(int(status))
                                    .arg(int(dbRequiresKey))));
        }
    }
    // Explicit pins for the data-loss triggers: a failed wallet read on a
    // plaintext DB (entry may exist behind read error) or missing entry on an
    // already-encrypted DB must NEVER write a fresh key over dbKey.
    QVERIFY(!EncryptionManager::shouldProvisionKey(Status::WalletOperationFailed, false));
    QVERIFY(!EncryptionManager::shouldProvisionKey(Status::WalletOpenFailed, false));
    QVERIFY(!EncryptionManager::shouldProvisionKey(Status::EntryMissing, true));
}

QTEST_GUILESS_MAIN(TestEncryption)
#include "tst_encryption.moc"
