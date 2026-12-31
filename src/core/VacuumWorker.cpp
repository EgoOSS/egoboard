#include "VacuumWorker.h"

#include "DatabaseSchema.h"

#include <QFile>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>

#include <atomic>

VacuumWorker::VacuumWorker(const QString &databasePath, QObject *parent)
    : QObject(parent)
    , m_databasePath(databasePath)
{
}

void VacuumWorker::run()
{
    // One connection per run: queued vacuums must not share a connection name,
    // and Qt requires the handle to be released before removeDatabase().
    static std::atomic_int connectionCounter{0};
    const QString connectionName =
        QStringLiteral("egoboard-vacuum-%1").arg(connectionCounter.fetch_add(1));

    bool ok = false;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
        db.setDatabaseName(m_databasePath);
        if (!db.open()) {
            qWarning("egoboard: vacuum cannot open database: %s",
                     qPrintable(db.lastError().text()));
        } else {
            // Encrypted databases are unlocked before any statement. The key
            // buffer is wiped as soon as this connection is done with it
            // (src/core must not depend on EncryptionManager, so clear it
            // code-unit-wise the same way EncryptionManager::wipeKey does).
            if (m_keyProvider) {
                QString key = m_keyProvider();
                if (!key.isEmpty()) {
                    const bool unlocked = DatabaseSchema::setKey(db, key);
                    for (int i = 0; i < key.size(); ++i)
                        key[i] = QChar(0);
                    if (!unlocked) {
                        qWarning("egoboard: vacuum cannot unlock the encrypted database");
                        db.close();
                        db = QSqlDatabase();
                        QSqlDatabase::removeDatabase(connectionName);
                        emit finished(false, QFile(m_databasePath).size());
                        return;
                    }
                }
            }
            QSqlQuery query(db);
            ok = query.exec(QStringLiteral("PRAGMA wal_checkpoint(TRUNCATE)"));
            ok = query.exec(QStringLiteral("VACUUM")) && ok;
            if (!ok)
                qWarning("egoboard: vacuum failed: %s", qPrintable(query.lastError().text()));
            db.close();
        }
        db = QSqlDatabase(); // release the handle before removing the connection
    }
    QSqlDatabase::removeDatabase(connectionName);
    emit finished(ok, QFile(m_databasePath).size());
}
