#pragma once

#include <QObject>

#include <functional>

// Runs SQLite VACUUM on its own database connection from a worker QThread,
// so the GUI-thread connection is not the one issuing the (locking) command.
class VacuumWorker : public QObject {
    Q_OBJECT
public:
    explicit VacuumWorker(const QString &databasePath, QObject *parent = nullptr);

    // SQLCipher databases need PRAGMA key before any statement on this
    // connection; without a provider, maintenance on an encrypted database
    // fails ("file is not a database") and never compacts.
    void setKeyProvider(std::function<QString()> provider) { m_keyProvider = std::move(provider); }

public slots:
    void run();

signals:
    void finished(bool ok, qint64 databaseSizeBytes);

private:
    QString m_databasePath;
    std::function<QString()> m_keyProvider;
};
