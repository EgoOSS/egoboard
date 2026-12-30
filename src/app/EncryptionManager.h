#pragma once

#include <QObject>
#include <QString>

#include <functional>

class EncryptionManager : public QObject {
    Q_OBJECT
public:
    enum class Status {
        Ok,
        NotAvailable,
        WalletDisabled,
        WalletOpenFailed,
        WalletOperationFailed, // wallet reachable, but the entry operation failed
        EntryMissing,
    };

    explicit EncryptionManager(QObject *parent = nullptr);

    bool isAvailable() const;
    QString walletStatusText() const;

    // Reads the key as QByteArray (wipable by the caller). Empty on failure.
    // The wallet's working buffer is zeroed before return (P4-11).
    Status readKeyInto(QByteArray *outKey) const;
    Status readKey(QString *outKey) const;
    // Async wallet open (P4-11): the blocking D-Bus wallet call runs on the
    // global thread pool; callback(status, key) fires queued on `receiver`.
    // Callers on the GUI thread must prefer this over readKey().
    void readKeyAsync(std::function<void(Status, QString)> callback, QObject *receiver) const;

    Status writeKey(const QString &key) const;
    Status removeKey() const;

    // Pure key-provisioning policy. A brand-new wallet key may be generated
    // ONLY when the wallet entry is genuinely missing (EntryMissing) and the
    // database on disk is not already encrypted with a key. WalletOpenFailed
    // or WalletOperationFailed mean a stored key may still exist behind a
    // transient error — writing a fresh key there overwrites dbKey and
    // permanently destroys access to the encrypted history.
    static bool shouldProvisionKey(Status status, bool databaseRequiresKey)
    {
        return status == Status::EntryMissing && !databaseRequiresKey;
    }

    // Zeroes a key string's buffer in place (key material must not linger
    // in freed QString heap memory).
    static void wipeKey(QString &key);
    // Zeroes a key byte buffer in place.
    static void wipeBytes(QByteArray &key);

    static QString generateKey();
    static bool isSqlCipherAvailable();

signals:
    void keyChanged();
};
