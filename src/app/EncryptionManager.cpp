#include "EncryptionManager.h"

#include <QMetaObject>
#include <QPointer>
#include <QRandomGenerator>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QThreadPool>

#include <atomic>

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
    if (!wallet->hasFolder(QString::fromLatin1(kWalletFolder))) {
        delete wallet;
        return Status::EntryMissing;
    }
    wallet->setFolder(QString::fromLatin1(kWalletFolder));
    if (!wallet->hasEntry(QString::fromLatin1(kWalletEntry))) {
        delete wallet;
        return Status::EntryMissing;
    }
    // The entry exists but the read itself failed (corrupt entry, D-Bus
    // error): this is an operation failure, not a missing entry (P4-11).
    // Keep the two distinct so callers can offer re-provisioning for a
    // missing key but an error/retry for a read failure.
    QByteArray data;
    const int rc = wallet->readEntry(QString::fromLatin1(kWalletEntry), data);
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
    // The worker outlives this call: keep the manager alive for the duration
    // of the wallet read and drop the callback if it is destroyed first.
    // readKeyAsync is const and the worker calls only const members; the
    // QPointer is the lifetime token, not a mutation of the object.
    QPointer<QObject> self(const_cast<EncryptionManager *>(this));
    QPointer<QObject> guard(receiver);
    QThreadPool::globalInstance()->start([self, callback, guard]() {
        if (!self)
            return;
        QByteArray bytes;
        const Status status =
            static_cast<const EncryptionManager *>(self.data())->readKeyInto(&bytes);
        const QString key = status == Status::Ok ? QString::fromUtf8(bytes) : QString();
        wipeBytes(bytes);
        if (!guard || !callback)
            return;
        QMetaObject::invokeMethod(guard.data(), [guard, callback, status, key]() {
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
    if (!wallet->hasFolder(QString::fromLatin1(kWalletFolder)))
        wallet->createFolder(QString::fromLatin1(kWalletFolder));
    wallet->setFolder(QString::fromLatin1(kWalletFolder));
    // Copy to bytes instead of holding the key as QString longer than
    // the D-Bus call, then wipe the working copy.
    QByteArray bytes = key.toUtf8();
    const int rc = wallet->writeEntry(QString::fromLatin1(kWalletEntry), bytes);
    wipeBytes(bytes);
    delete wallet;
    if (rc != 0)
        return Status::WalletOperationFailed;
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
    if (wallet->hasFolder(QString::fromLatin1(kWalletFolder))) {
        wallet->setFolder(QString::fromLatin1(kWalletFolder));
        if (wallet->hasEntry(QString::fromLatin1(kWalletEntry))) {
            const int rc = wallet->removeEntry(QString::fromLatin1(kWalletEntry));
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
    // Probe a private in-memory connection instead of the default (possibly
    // encrypted/locked) application database: the driver capability must not
    // depend on the state of the live connection.
    static std::atomic_int counter{0};
    const QString connectionName =
        QStringLiteral("egoboard-cipher-probe-%1").arg(counter.fetch_add(1));
    bool ok = false;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
        db.setDatabaseName(QStringLiteral(":memory:"));
        if (db.open()) {
            QSqlQuery query(db);
            ok = query.exec(QStringLiteral("PRAGMA cipher_version")) && query.next()
                && !query.value(0).toString().trimmed().isEmpty();
        }
        db.close();
        db = QSqlDatabase(); // release the handle before removing the connection
        QSqlDatabase::removeDatabase(connectionName);
    }
    return ok;
}
