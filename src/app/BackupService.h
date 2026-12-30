#pragma once

#include "ExportImportManager.h"

#include <QObject>
#include <QQueue>

#include <atomic>
#include <functional>
#include <memory>

class BookmarkManager;
class QThread;
class QTimer;
class SettingsManager;
class SnippetManager;
class StorageManager;

// Performs one database/settings backup — or a restore — with its own connection
// on a worker thread (the GUI connection belongs to the GUI thread), mirroring
// VacuumWorker.
class BackupWorker : public QObject {
    Q_OBJECT
public:
    explicit BackupWorker(const QString &databasePath, QObject *parent = nullptr);
    // Shared cancel generation (P4-11): BackupService increments it on every
    // cancel(); each run remembers the generation it was queued with. A
    // cancel issued between queueing and run start is therefore still
    // observed at run start instead of being cleared by the run's own reset.
    void setCancelGen(std::shared_ptr<std::atomic<int>> gen) { m_cancelGen = std::move(gen); }
    // Out of line: the owned types are incomplete in this header.
    ~BackupWorker() override;

    // Schedules a backup on the worker's thread; safe to call from the GUI.
    void requestRun(const QString &folder, int keep, const QByteArray &settingsJson,
                    const QString &encryptionKey, int cancelGen = 0);
    // Schedules a restore of a backup file; safe to call from the GUI.
    void requestRestore(const QString &path, ExportImportManager::ImportMode mode,
                        const QString &encryptionKey, bool restoreSettings,
                        int cancelGen = 0);
    // U11 (G9): cooperative cancel for the in-flight run; safe from any
    // thread (the worker polls the flag at bounded-page granularity).
    void requestCancel();

signals:
    void finished(bool ok, const QString &path, const QString &error);
    void restoreFinished(bool ok, const QString &path, const QString &error, int imported,
                         int merged, int skipped, const QByteArray &settingsJson);
    // Progress work units, emitted from the worker thread.
    void backupProgress(int done, int total);
    void restoreProgress(int done, int total);

private:
    void run(const QString &folder, int keep, const QByteArray &settingsJson,
             const QString &encryptionKey, int cancelGen);
    void restore(const QString &path, ExportImportManager::ImportMode mode,
                 const QString &encryptionKey, bool restoreSettings, int cancelGen);
    // True when cancel() was issued after this run was queued.
    bool cancelledAtStart(int cancelGen) const {
        return m_cancelGen && m_cancelGen->load(std::memory_order_relaxed) != cancelGen;
    }
    // Opens the worker-side connection on first use; false on failure.
    bool ensureStorage(const QString &encryptionKey);

    QString m_databasePath;
    // Created lazily on the worker thread so the connection lives there.
    std::unique_ptr<StorageManager> m_storage;
    std::unique_ptr<BookmarkManager> m_bookmarks;
    std::unique_ptr<SnippetManager> m_snippets;
    std::unique_ptr<ExportImportManager> m_io;
    std::atomic<bool> m_cancel{false};
    std::shared_ptr<std::atomic<int>> m_cancelGen;
    // The encryption key the cached connection was opened with. Key rotation
    // (enable/disable encryption, wallet key replaced) must reopen the
    // connection instead of reusing a stale key (P4-11).
    QString m_activeEncryptionKey;
};

// Automatic backups: runs daily (and once at startup when overdue), writes
// egoboard-backup-* packages into the configured folder and prunes old files.
// Also restores a backup file on request.
class BackupService : public QObject {
    Q_OBJECT
public:
    BackupService(const QString &databasePath, SettingsManager *settings, QObject *parent = nullptr);
    ~BackupService() override;

    // Starts the daily timer and catches up if the last run is overdue.
    void start();
    // Runs a backup now; queues behind an in-flight backup/restore instead
    // of failing (P4-11: a timer fire during a restore must not lose the
    // daily backup until tomorrow). Returns false only when no service is
    // possible (not started).
    bool runNow();
    // Restores a backup file (on the worker thread); queues behind an
    // in-flight run for the same reason. Returns false only when the path
    // is empty or the service is not started.
    bool restoreNow(const QString &path, ExportImportManager::ImportMode mode,
                    bool restoreSettings = false);
    // U11 (G9): cancels the in-flight backup/restore and drops queued
    // requests; the run reports back through finished/restoreFinished
    // with a canceled error.
    void cancel();
    bool isRunning() const { return m_running || !m_pending.isEmpty(); }
    // True while a restore is executing on the worker connection (queued
    // backups/restores behind it do not count). GUI capture skips DB writes
    // while this is true so captures do not contend on the writer lock or get
    // overwritten mid-restore.
    bool isRestoring() const { return m_restoring; }
    // Effective folder (configured value, else the default under Documents).
    QString folder() const;
    static bool zipBackupsAvailable();
    static bool databaseSnapshotAvailable();
    // Supplies the SQLCipher key for encrypted databases (read from KWallet).
    void setKeyProvider(std::function<QString()> provider) { m_keyProvider = std::move(provider); }

signals:
    void finished(bool ok, const QString &path, const QString &error);
    // Emitted after a restore; the caller refreshes storage/models.
    void restoreFinished(bool ok, const QString &path, const QString &error, int imported,
                         int merged, int skipped);
    // (done, total) progress forwarded from the worker thread.
    void backupProgress(int done, int total);
    void restoreProgress(int done, int total);

private:
    void schedule();
    void maybeRunCatchUp();
    void startPending();
    QString walletKey() const;

    struct PendingRequest {
        enum class Kind { Backup, Restore } kind = Kind::Backup;
        // Generation at queue time; passed to the worker so a cancel that
        // arrives before the run starts is honored (P4-11).
        int cancelGen = 0;
        // Backup payload (snapshot at runNow() time).
        QString folder;
        int keep = 0;
        QByteArray settingsJson;
        // Restore payload.
        QString path;
        ExportImportManager::ImportMode mode = ExportImportManager::ImportMode::Merge;
        bool restoreSettings = false;
        // Key snapshot at queue time (wallet reads stay off the worker).
        QString encryptionKey;
    };
    QQueue<PendingRequest> m_pending;
    QString m_databasePath;
    SettingsManager *m_settings = nullptr;
    QThread *m_thread = nullptr;
    BackupWorker *m_worker = nullptr;
    QTimer *m_timer = nullptr;
    std::function<QString()> m_keyProvider;
    std::shared_ptr<std::atomic<int>> m_cancelGen = std::make_shared<std::atomic<int>>(0);
    bool m_running = false;
    bool m_restoring = false;
    bool m_backupsWereEnabled = false;
};
