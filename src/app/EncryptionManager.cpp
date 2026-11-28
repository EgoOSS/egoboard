#include "EncryptionManager.h"

#include <QMetaObject>
#include <QPointer>
#include <QRandomGenerator>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QThreadPool>

#include <cstring>

#ifdef EGOBOARD_HAVE_SQLCIPHER
#include <KWallet>
#endif

namespace {
constexpr const char kWalletFolder[] = "egoboard";
constexpr const char kWalletEntry[] = "dbKey";
}

EncryptionManager::EncryptionManager(QObject *parent)
    : QObject(parent)
{
}

bool EncryptionManager::isAvailable() const
{
#ifdef EGOBOARD_HAVE_SQLCIPHER
    if (!KWallet::Wallet::isEnabled())
        return false;
    return true;
#else
    return false;
#endif
}

QString EncryptionManager::walletStatusText() const
{
#ifdef EGOBOARD_HAVE_SQLCIPHER
    if (!KWallet::Wallet::isEnabled())
        return QStringLiteral("KWallet disabled");
    return QStringLiteral("KWallet enabled");
#else
    return QStringLiteral("SQLCipher not built (cmake -DEGOBOARD_USE_SQLCIPHER=ON)");
#endif
}

void EncryptionManager::wipeBytes(QByteArray &key)
{
    if (!key.isEmpty())
        std::memset(key.data(), 0, static_cast<size_t>(key.size()));
    key.clear();
    key.shrink_to_fit();
}

void EncryptionManager::wipeKey(QString &key)
{
    if (!key.isEmpty()) {
        // memset on QChar trips -Wclass-memaccess; per-code-unit writes are
        // equivalent (UTF-16 code units are POD) and warning-free.
        for (int i = 0; i < key.size(); ++i)
            key[i] = QChar(0);
    }
    key.clear();
    key.shrink_to_fit();
}

EncryptionManager::Status EncryptionManager::readKeyInto(QByteArray *outKey) const
{
#ifdef EGOBOARD_HAVE_SQLCIPHER
    if (outKey)
        outKey->clear();
    if (!KWallet::Wallet::isEnabled())
        return Status::WalletDisabled;
    KWallet::Wallet *wallet = KWallet::Wallet::openWallet(KWallet::Wallet::NetworkWallet(), 0, KWallet::Wallet::Synchronous);
    if (!wallet)
        return Status::WalletOpenFailed;
    if (!wallet->hasFolder(QStringLiteral(kWalletFolder))) {
        delete wallet;
        return Status::EntryMissing;
    }
    wallet->setFolder(QStringLiteral(kWalletFolder));
    if (!wallet->hasEntry(QStringLiteral(kWalletEntry))) {
        delete wallet;
        return Status::EntryMissing;
    }
    // The entry exists but the read itself failed (corrupt entry, D-Bus
    // error): this is an operation failure, not a missing entry (P4-11).
    // Keep the two distinct so callers can offer re-provisioning for a
    // missing key but an error/retry for a read failure.
    QByteArray data;
    const int rc = wallet->readEntry(QStringLiteral(kWalletEntry), data);
    delete wallet;
    if (rc != 0) {
        wipeBytes(data);
        return Status::WalletOperationFailed;
    }
    if (data.isEmpty()) {
        wipeBytes(data);
        return Status::EntryMissing;
    }
    if (outKey)
        *outKey = data;
    // The wallet's working buffer must not linger (key material, P4-11).
    wipeBytes(data);
    return Status::Ok;
#else
    if (outKey)
        outKey->clear();
    return Status::NotAvailable;
#endif
}

EncryptionManager::Status EncryptionManager::readKey(QString *outKey) const
{
    QByteArray bytes;
    const Status status = readKeyInto(&bytes);
    if (status == Status::Ok && outKey)
        *outKey = QString::fromUtf8(bytes);
    wipeBytes(bytes);
    return status;
}

void EncryptionManager::readKeyAsync(std::function<void(Status, QString)> callback,
                                     QObject *receiver) const
{
    QPointer<QObject> guard(receiver);
    QThreadPool::globalInstance()->start([this, callback, guard]() {
        QByteArray bytes;
        const Status status = readKeyInto(&bytes);
        const QString key = status == Status::Ok ? QString::fromUtf8(bytes) : QString();
        wipeBytes(bytes);
        if (!guard || !callback)
            return;
        QMetaObject::invokeMethod(guard, [guard, callback, status, key]() {
            if (callback)
                callback(status, key);
        }, Qt::QueuedConnection);
    });
}

EncryptionManager::Status EncryptionManager::writeKey(const QString &key) const
{
#ifdef EGOBOARD_HAVE_SQLCIPHER
    if (!KWallet::Wallet::isEnabled())
        return Status::WalletDisabled;
    KWallet::Wallet *wallet = KWallet::Wallet::openWallet(KWallet::Wallet::NetworkWallet(), 0, KWallet::Wallet::Synchronous);
    if (!wallet)
        return Status::WalletOpenFailed;
    if (!wallet->hasFolder(QStringLiteral(kWalletFolder)))
        wallet->createFolder(QStringLiteral(kWalletFolder));
    wallet->setFolder(QStringLiteral(kWalletFolder));
    // Copy to bytes instead of holding the key as QString longer than
    // the D-Bus call, then wipe the working copy.
    QByteArray bytes = key.toUtf8();
    const int rc = wallet->writeEntry(QStringLiteral(kWalletEntry), bytes);
    wipeBytes(bytes);
    delete wallet;
    if (rc != 0)
        return Status::WalletOpenFailed;
    return Status::Ok;
#else
    Q_UNUSED(key)
    return Status::NotAvailable;
#endif
}

EncryptionManager::Status EncryptionManager::removeKey() const
{
#ifdef EGOBOARD_HAVE_SQLCIPHER
    if (!KWallet::Wallet::isEnabled())
        return Status::WalletDisabled;
    KWallet::Wallet *wallet = KWallet::Wallet::openWallet(KWallet::Wallet::NetworkWallet(), 0, KWallet::Wallet::Synchronous);
    if (!wallet)
        return Status::WalletOpenFailed;
    if (wallet->hasFolder(QStringLiteral(kWalletFolder))) {
        wallet->setFolder(QStringLiteral(kWalletFolder));
        if (wallet->hasEntry(QStringLiteral(kWalletEntry))) {
            const int rc = wallet->removeEntry(QStringLiteral(kWalletEntry));
            delete wallet;
            return rc == 0 ? Status::Ok : Status::WalletOperationFailed;
        }
    }
    delete wallet;
    return Status::Ok; // nothing stored, nothing to remove
#else
    return Status::NotAvailable;
#endif
}

QString EncryptionManager::generateKey()
{
    // QRandomGenerator::system() draws from the OS CSPRNG (getrandom /
    // /dev/urandom); global() is a fast, non-cryptographic PRNG and must not
    // be used for key material. Fill byte-wise: QByteArray has no alignment
    // guarantee, so quint32* punning would be UB.
    QByteArray bytes(32, 0);
    auto *rng = QRandomGenerator::system();
    for (int i = 0; i < bytes.size(); ++i)
        bytes[i] = char(rng->generate() & 0xFF);
    const QString key = QString::fromLatin1(bytes.toBase64());
    // The raw bytes are key material: wipe the working copy immediately.
    wipeBytes(bytes);
    return key;
}

bool EncryptionManager::isSqlCipherAvailable()
{
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isValid()) {
        const QString connectionName = QStringLiteral("egoboard-probe-cipher");
        bool ok = false;
        {
            QSqlDatabase tmp = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
            tmp.setDatabaseName(QStringLiteral(":memory:"));
            tmp.open();
            QSqlQuery q(tmp);
            ok = q.exec(QStringLiteral("PRAGMA cipher_version")) && q.next()
                && !q.value(0).toString().trimmed().isEmpty();
            tmp.close();
            tmp = QSqlDatabase(); // release the handle before removing the connection
        }
        QSqlDatabase::removeDatabase(connectionName);
        return ok;
    }
    QSqlQuery q(db);
    if (q.exec(QStringLiteral("PRAGMA cipher_version")) && q.next())
        return !q.value(0).toString().trimmed().isEmpty();
    return false;
}
