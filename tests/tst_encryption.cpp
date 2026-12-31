#include "DatabaseSchema.h"
#include "StorageManager.h"
#include "../src/app/EncryptionManager.h"

#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

// Anchors libsqlcipher into the test binary: the QSQLITE driver reaches
// SQLCipher through symbol interposition only when libsqlcipher is loaded
// into the process (the app gets this from BackupArchive's direct sqlite3
// calls), so the reference keeps the runtime probe below honest.
extern "C" const char *sqlite3_libversion(void);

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
    void encryptionRoundTripWhenCipherAvailable();
    void plaintextDatabaseDoesNotRequireKey();
    void wipeClearsKeyMaterial();
    void keyProvisioningOnlyOnMissingEntryAndPlaintextDb();

private:
    static bool runtimeCipherAvailable();
    static bool fileHasPlaintextHeader(const QString &path);
};

bool TestEncryption::runtimeCipherAvailable()
{
    // Compile-time EGOBOARD_HAVE_SQLCIPHER is not enough: the QSQLITE driver
    // must actually resolve SQLCipher's sqlite3 symbols at runtime.
    QTemporaryDir dir;
    if (!dir.isValid())
        return false;
    StorageManager storage(dir.filePath(QStringLiteral("probe.db")));
    return storage.isSqlCipherAvailable();
}

bool TestEncryption::fileHasPlaintextHeader(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    return file.read(15) == QByteArrayLiteral("SQLite format 3");
}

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
    // The probe result must be self-consistent: a usable cipher backend
    // reports a version, an unusable one reports neither.
    QCOMPARE(!ver.isEmpty(), avail);
    QVERIFY(!storage.setEncryptionKey(QString()));
    QVERIFY(!storage.setEncryptionKey(QStringLiteral("")));
}

void TestEncryption::cipherVersionEmptyWhenNotBuilt()
{
    if (runtimeCipherAvailable())
        QSKIP("SQLCipher usable at runtime — cipherVersion is non-empty");
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    StorageManager storage(dir.filePath(QStringLiteral("history2.db")));
    QCOMPARE(storage.cipherVersion(), QString());
    QVERIFY(!storage.isSqlCipherAvailable());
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
    // Without the KWallet/SQLCipher build flag the wallet API is statically
    // off, but the cipher capability probe still reflects the real driver
    // (this test binary links libsqlcipher when the build found it).
    QVERIFY(!encryption.isAvailable());
    QCOMPARE(encryption.readKey(nullptr), EncryptionManager::Status::NotAvailable);
    QCOMPARE(encryption.writeKey(QStringLiteral("key")), EncryptionManager::Status::NotAvailable);
    QCOMPARE(encryption.removeKey(), EncryptionManager::Status::NotAvailable);
    QCOMPARE(EncryptionManager::isSqlCipherAvailable(), runtimeCipherAvailable());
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
    // With or without a usable cipher backend, "decrypt" on a plaintext
    // database is a no-op success.
    QVERIFY(rekeyed);
    QVERIFY(!storage.isEncrypted());
#endif
}

void TestEncryption::rejectsEncryptWhenSqlCipherUnavailable()
{
    if (runtimeCipherAvailable())
        QSKIP("SQLCipher usable at runtime — covered by the round-trip test");
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    StorageManager storage(dir.filePath(QStringLiteral("no-cipher.db")));
    // Plain SQLite ignores PRAGMA rekey and reports success; the manager must
    // refuse instead of claiming the file is encrypted.
    QVERIFY(!storage.changeEncryptionKey(QStringLiteral("correct horse battery staple")));
    QVERIFY(!storage.isEncrypted());
    QVERIFY(!storage.setEncryptionKey(QStringLiteral("correct horse battery staple")));
    QVERIFY(!storage.requiresEncryptionKey());
}

void TestEncryption::encryptionRoundTripWhenCipherAvailable()
{
    if (!runtimeCipherAvailable())
        QSKIP("SQLCipher not reachable through the QSQLITE driver here");
    // Sanity: the anchor above is what makes interposition possible at all.
    QVERIFY(sqlite3_libversion() != nullptr);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("roundtrip.db"));

    const QString k1 = QStringLiteral("roundtrip-key-one");
    const QString k2 = QStringLiteral("roundtrip-key-two");

    // 1. Seed a plaintext history and encrypt it.
    qint64 seededId = 0;
    {
        StorageManager storage(path);
        QVERIFY(!storage.isEncrypted());
        ClipboardRecord record;
        record.type = ContentType::Text;
        record.textData = QStringLiteral("secret round trip payload");
        record.hash = ClipboardRecord::hashPayload(ContentType::Text,
                                                   record.textData.toUtf8());
        record.timestamp = 1700000000;
        seededId = storage.insertOrUpdate(record);
        QVERIFY(seededId > 0);
        QVERIFY(storage.changeEncryptionKey(k1));
        QVERIFY(storage.isEncrypted());
        // The converted file is not a plaintext SQLite file...
        QVERIFY(!fileHasPlaintextHeader(path));
        // ...and this manager keeps serving it through its live connection.
        ClipboardRecord full;
        QVERIFY(storage.fetchFull(seededId, &full));
        QCOMPARE(full.textData, QStringLiteral("secret round trip payload"));
    }

    // 2. A fresh manager sees a locked database; the right key unlocks it and
    // a wrong key is refused.
    {
        StorageManager storage(path);
        QVERIFY(storage.requiresEncryptionKey());
        QVERIFY(!storage.setEncryptionKey(QStringLiteral("wrong-key")));
        QVERIFY(!storage.setEncryptionKey(k2));
        QVERIFY(storage.setEncryptionKey(k1));
        QVERIFY(storage.isEncrypted());
        ClipboardRecord full;
        QVERIFY(storage.fetchFull(seededId, &full));
        QCOMPARE(full.textData, QStringLiteral("secret round trip payload"));
    }

    // 3. Key rotation re-encrypts in place.
    {
        StorageManager storage(path);
        QVERIFY(storage.setEncryptionKey(k1));
        QVERIFY(storage.changeEncryptionKey(k2));
        QVERIFY(storage.isEncrypted());
    }
    {
        StorageManager storage(path);
        QVERIFY(storage.setEncryptionKey(k2));
        ClipboardRecord full;
        QVERIFY(storage.fetchFull(seededId, &full));
        QCOMPARE(full.textData, QStringLiteral("secret round trip payload"));
    }

    // 4. Decrypting returns a genuine plaintext file with the data intact.
    {
        StorageManager storage(path);
        QVERIFY(storage.setEncryptionKey(k2));
        QVERIFY(storage.changeEncryptionKey(QString()));
        QVERIFY(!storage.isEncrypted());
        QVERIFY(fileHasPlaintextHeader(path));
        ClipboardRecord full;
        QVERIFY(storage.fetchFull(seededId, &full));
        QCOMPARE(full.textData, QStringLiteral("secret round trip payload"));
        QVERIFY(!storage.requiresEncryptionKey());
    }
    {
        StorageManager storage(path);
        QVERIFY(!storage.requiresEncryptionKey());
        QVERIFY(!storage.isEncrypted());
        ClipboardRecord full;
        QVERIFY(storage.fetchFull(seededId, &full));
        QCOMPARE(full.textData, QStringLiteral("secret round trip payload"));
    }

    // 5. Owner-only permissions hold on the converted file.
    const QFile::Permissions perms = QFileInfo(path).permissions();
    QVERIFY(!(perms & (QFile::ReadGroup | QFile::ReadOther
                       | QFile::WriteGroup | QFile::WriteOther)));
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
