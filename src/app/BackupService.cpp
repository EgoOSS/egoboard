#include "BackupService.h"

#include "BackupArchive.h"
#include "BookmarkManager.h"
#include "DatabaseSchema.h"
#include "ExportImportManager.h"
#include "SettingsManager.h"
#include "SnippetManager.h"
#include "StorageManager.h"

#include <QDateTime>
#include <QFileInfo>
#include <QLocale>
#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>

namespace {
// Backups are daily; the startup catch-up uses the same interval.
constexpr qint64 kBackupIntervalMs = 24 * 60 * 60 * 1000;
} // namespace

BackupWorker::BackupWorker(const QString &databasePath, QObject *parent)
    : QObject(parent)
    , m_databasePath(databasePath)
{
}

BackupWorker::~BackupWorker() = default;

void BackupWorker::requestRun(const QString &folder, int keep, const QByteArray &settingsJson,
                              const QString &encryptionKey, int cancelGen)
{
    // The cancel flag is reset when the run starts on the worker thread
    // (see run()/restore()), not here: a queued restore must not clear the
    // flag an in-flight backup is polling. The generation guards the reset:
    // run() only clears when no cancel() arrived after this request was
    // queued (cancel-before-start, e.g. runNow() + cancel()).
    if (QThread::currentThread() == thread()) {
        run(folder, keep, settingsJson, encryptionKey, cancelGen);
        return;
    }
    QMetaObject::invokeMethod(
        this, [this, folder, keep, settingsJson, encryptionKey, cancelGen] {
            run(folder, keep, settingsJson, encryptionKey, cancelGen);
        },
        Qt::QueuedConnection);
}

void BackupWorker::requestRestore(const QString &path, ExportImportManager::ImportMode mode,
                                  const QString &encryptionKey, bool restoreSettings,
                                  int cancelGen)
{
    if (QThread::currentThread() == thread()) {
        restore(path, mode, encryptionKey, restoreSettings, cancelGen);
        return;
    }
    QMetaObject::invokeMethod(
        this, [this, path, mode, encryptionKey, restoreSettings, cancelGen] {
            restore(path, mode, encryptionKey, restoreSettings, cancelGen);
        },
        Qt::QueuedConnection);
}

void BackupWorker::requestCancel()
{
    m_cancel.store(true, std::memory_order_relaxed);
}

bool BackupWorker::ensureStorage(const QString &encryptionKey)
{
    if (m_storage && m_activeEncryptionKey == encryptionKey)
        return true;
    if (m_storage) {
        // Key rotation (enable/disable/replace the wallet key) must not
        // reuse the stale connection: drop it without restarting the app.
        m_io.reset();
        m_snippets.reset();
        m_bookmarks.reset();
        m_storage.reset();
    }
    m_activeEncryptionKey = encryptionKey;
    // First use on this thread: create the connection here so every run reuses
    // it without touching the GUI connection.
    m_storage = std::make_unique<StorageManager>(m_databasePath);
    if (!m_storage->database().isOpen()) {
        m_storage.reset();
        return false;
    }
    if (!encryptionKey.isEmpty() && !m_storage->setEncryptionKey(encryptionKey)) {
        m_storage.reset();
        return false;
    }
    if (m_storage->requiresEncryptionKey()) {
        m_storage.reset();
        return false;
    }
    m_bookmarks = std::make_unique<BookmarkManager>(m_storage->database());
    m_snippets = std::make_unique<SnippetManager>(m_storage->database());
    m_io = std::make_unique<ExportImportManager>(m_storage.get(), m_bookmarks.get(),
                                                 m_snippets.get());
    return true;
}

void BackupWorker::run(const QString &folder, int keep, const QByteArray &settingsJson,
                       const QString &encryptionKey, int cancelGen)
{
    // Keep a cancel that arrived after queueing (before start); clear only
    // on a fresh run. cancel() sets both the generation and the flag, so a
    // cancel racing this check either lands in the flag (polled below) or
    // in the generation (checked here) — never erased.
    m_cancel.store(cancelledAtStart(cancelGen), std::memory_order_relaxed);
    if (!ensureStorage(encryptionKey)) {
        const bool locked = !encryptionKey.isEmpty();
        emit finished(false, {},
                      locked ? tr("Cannot unlock the encrypted history database.")
                             : tr("Cannot open the history database."));
        return;
    }

    QString path;
    QString error;
    const bool ok = BackupArchive::write(
        m_storage.get(), m_io.get(), folder, keep, settingsJson, encryptionKey, &m_cancel,
        [this](int done, int total) { emit backupProgress(done, total); }, &path, &error);
    emit finished(ok, path, error);
}

void BackupWorker::restore(const QString &path, ExportImportManager::ImportMode mode,
                           const QString &encryptionKey, bool restoreSettings, int cancelGen)
{
    m_cancel.store(cancelledAtStart(cancelGen), std::memory_order_relaxed);
    if (!ensureStorage(encryptionKey)) {
        const bool locked = !encryptionKey.isEmpty();
        emit restoreFinished(false, path,
                             locked ? tr("Cannot unlock the encrypted history database.")
                                    : tr("Cannot open the history database."),
                             0, 0, 0, {});
        return;
    }

    QString historyPath = path;
    QByteArray settingsJson;
    QTemporaryDir extracted;
    if (BackupArchive::isBundlePath(path)) {
        if (!extracted.isValid()) {
            emit restoreFinished(false, path, tr("Cannot create a private restore workspace."),
                                 0, 0, 0, {});
            return;
        }
        BackupArchive::Package package;
        QString error;
        const bool extractedOk = BackupArchive::extract(
            path, extracted.path(), &m_cancel,
            [this](int done, int total) { emit restoreProgress(done, total); }, &package, &error);
        if (!extractedOk) {
            emit restoreFinished(false, path, error, 0, 0, 0, {});
            return;
        }
        if (package.databaseEncrypted != m_storage->isEncrypted()) {
            emit restoreFinished(
                false, path,
                tr("The backup SQLCipher state does not match the current database; restore it "
                   "after enabling or disabling encryption to match the backup."),
                0, 0, 0, {});
            return;
        }
        if (restoreSettings && mode == ExportImportManager::ImportMode::Overwrite)
            settingsJson = package.settingsJson;
        // Validate settings BEFORE touching the history database: a newer
        // settings version or wrong format tag must fail before Overwrite has
        // already replaced history on disk (previously DB restore succeeded,
        // settings failed afterwards, and ok=false skipped model reload).
        if (!settingsJson.isEmpty()) {
            QJsonParseError settingsParseError{};
            const QJsonDocument settingsDoc =
                QJsonDocument::fromJson(settingsJson, &settingsParseError);
            QString settingsError;
            if (settingsParseError.error != QJsonParseError::NoError || !settingsDoc.isObject()
                || !SettingsManager::validateSettingsImport(settingsDoc.object(), &settingsError)) {
                emit restoreFinished(
                    false, path,
                    settingsError.isEmpty() ? tr("The backup settings could not be restored.")
                                           : settingsError,
                    0, 0, 0, {});
                return;
            }
        }
        historyPath = package.payloadPath;
        if (package.payloadIsDatabase) {
            auto archiveStorage = std::make_unique<StorageManager>(package.payloadPath);
            if (!archiveStorage->database().isOpen()) {
                emit restoreFinished(false, path,
                                     tr("The database inside the backup cannot be opened."),
                                     0, 0, 0, {});
                return;
            }
            if (package.databaseEncrypted) {
                if (encryptionKey.isEmpty()
                    || !archiveStorage->setEncryptionKey(encryptionKey)
                    || !archiveStorage->isEncrypted()) {
                    emit restoreFinished(false, path,
                                         tr("The encrypted backup cannot be unlocked with the KWallet key."),
                                         0, 0, 0, {});
                    return;
                }
            } else if (archiveStorage->requiresEncryptionKey()) {
                emit restoreFinished(false, path,
                                     tr("The backup encryption metadata does not match its database."),
                                     0, 0, 0, {});
                return;
            }
            QString checkError;
            if (!archiveStorage->quickCheck(&checkError)) {
                emit restoreFinished(false, path,
                                     tr("The database inside the backup failed its integrity check: %1")
                                         .arg(checkError),
                                     0, 0, 0, {});
                return;
            }
            QSqlDatabase archiveDatabase = archiveStorage->database();
            if (mode == ExportImportManager::ImportMode::Overwrite
                && !DatabaseSchema::validateBackupTriggers(archiveDatabase, &checkError)) {
                emit restoreFinished(false, path,
                                     tr("The database inside the backup has an unsupported schema: %1")
                                         .arg(checkError),
                                     0, 0, 0, {});
                return;
            }
            if (mode == ExportImportManager::ImportMode::Overwrite) {
                const int entryCount = int(archiveStorage->stats().entryCount);
                // The restore grows the live database by roughly the payload's
                // size on the user's data volume; refuse up front instead of
                // filling the disk mid-copy (the extract step already checked
                // the extraction workspace itself).
                const qint64 payloadBytes = QFileInfo(package.payloadPath).size();
                if (!BackupArchive::hasSpaceFor(quint64(payloadBytes),
                                                m_storage->databasePath())) {
                    emit restoreFinished(
                        false, path,
                        tr("There is not enough free space for this backup "
                           "(it holds %1).")
                            .arg(QLocale().formattedDataSize(payloadBytes)),
                        0, 0, 0, {});
                    return;
                }
                if (!BackupArchive::restoreDatabase(
                        archiveStorage->database(), m_storage->database(), &m_cancel,
                        [this](int done, int total) { emit restoreProgress(done, total); },
                        &error)) {
                    emit restoreFinished(false, path, error, 0, 0, 0, {});
                    return;
                }
                // The payload connection was schema-validated/migrated before
                // the copy, but this connection prepared its statements
                // against the previous schema: drop the cache so every
                // statement is recompiled against the restored schema.
                m_storage->resetPreparedStatements();
                emit restoreFinished(true, path, {}, entryCount, 0, 0, settingsJson);
                return;
            }
            BookmarkManager archiveBookmarks(archiveStorage->database());
            SnippetManager archiveSnippets(archiveStorage->database());
            ExportImportManager archiveIo(archiveStorage.get(), &archiveBookmarks,
                                          &archiveSnippets);
            ExportImportManager::ExportRequest request;
            request.scope = ExportImportManager::Scope::Everything;
            request.path = extracted.filePath(QStringLiteral("history.json"));
            request.includeSensitive = true;
            if (!archiveIo.exportToFile(
                    request, &error, &m_cancel,
                    [this](int done, int total) { emit restoreProgress(done, total); })) {
                emit restoreFinished(false, path, error, 0, 0, 0, {});
                return;
            }
            QFile::setPermissions(request.path, QFile::ReadOwner | QFile::WriteOwner);
            historyPath = request.path;
        }
    }

    const ExportImportManager::ImportResult result = m_io->importFromFile(
        historyPath, mode, &m_cancel,
        [this](int done, int total) { emit restoreProgress(done, total); });
    emit restoreFinished(result.ok, path, result.error, result.entriesImported,
                         result.entriesMerged, result.entriesSkipped,
                         result.ok ? settingsJson : QByteArray{});
}

BackupService::BackupService(const QString &databasePath, SettingsManager *settings, QObject *parent)
    : QObject(parent)
    , m_databasePath(databasePath)
    , m_settings(settings)
{
}

BackupService::~BackupService()
{
    if (m_thread) {
        if (m_worker)
            m_worker->requestCancel();
        m_thread->quit();
        // Export/import checks cancellation between bounded pages. Join before
        // QObject tears down the worker and its thread-affine SQL connection.
        m_thread->wait();
    }
}

void BackupService::start()
{
    if (!m_timer) {
        m_timer = new QTimer(this);
        m_timer->setInterval(kBackupIntervalMs);
        connect(m_timer, &QTimer::timeout, this, [this] { runNow(); });
        connect(m_settings, &SettingsManager::changed, this, [this] { schedule(); });
    }
    if (!m_thread) {
        m_thread = new QThread(this);
        m_worker = new BackupWorker(m_databasePath);
        m_worker->setCancelGen(m_cancelGen);
        m_worker->moveToThread(m_thread);
        connect(m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
        connect(m_worker, &BackupWorker::backupProgress, this, &BackupService::backupProgress);
        connect(m_worker, &BackupWorker::restoreProgress, this, &BackupService::restoreProgress);
        connect(m_worker, &BackupWorker::finished, this,
                [this](bool ok, const QString &path, const QString &error) {
                    m_running = false;
                    if (ok)
                        m_settings->setLastBackupMs(QDateTime::currentMSecsSinceEpoch());
                    emit finished(ok, path, error);
                    startPending();
                    schedule(); // timer-only: never restarts a failed/cancelled run
                });
        connect(m_worker, &BackupWorker::restoreFinished, this,
                [this](bool ok, const QString &path, const QString &error, int imported,
                       int merged, int skipped, const QByteArray &settingsJson) {
                    m_running = false;
                    m_restoring = false;
                    QString finalError = error;
                    if (ok && !settingsJson.isEmpty()) {
                        QJsonParseError parseError{};
                        const QJsonDocument document = QJsonDocument::fromJson(settingsJson,
                                                                               &parseError);
                        if (parseError.error != QJsonParseError::NoError || !document.isObject()
                            || !m_settings->importFromJson(document.object(), &finalError)) {
                            // Settings pre-validation ran on the worker before
                            // any DB write, so this is an unreachable guard;
                            // DB state already changed, keep ok=true so callers
                            // reload views and surface the warning in error.
                            finalError = finalError.isEmpty()
                                ? tr("The backup settings could not be restored.")
                                : finalError;
                        }
                    }
                    emit restoreFinished(ok, path, finalError, imported, merged, skipped);
                    startPending();
                    schedule();
                });
        m_thread->start();
    }

    m_backupsWereEnabled = m_settings->backupsEnabled();
    schedule();
    maybeRunCatchUp();
}

QString BackupService::folder() const
{
    const QString configured = m_settings->backupFolder();
    return configured.isEmpty() ? SettingsManager::defaultBackupFolder() : configured;
}

bool BackupService::zipBackupsAvailable()
{
    return BackupArchive::zipAvailable();
}

bool BackupService::databaseSnapshotAvailable()
{
    return BackupArchive::databaseSnapshotAvailable();
}

bool BackupService::runNow()
{
    // Deliberately allowed while the daily schedule is off: the settings dialog
    // offers a manual "Back up now". When busy, the request queues instead
    // of failing (P4-11): the finished handler starts it next.
    if (!m_worker)
        return false;
    PendingRequest request;
    request.kind = PendingRequest::Kind::Backup;
    request.cancelGen = m_cancelGen->load(std::memory_order_relaxed);
    request.folder = folder();
    request.keep = m_settings->backupKeep();
    request.settingsJson = QJsonDocument(m_settings->exportToJson())
                               .toJson(QJsonDocument::Compact);
    request.encryptionKey = walletKey();
    if (m_running) {
        m_pending.enqueue(request);
        return true;
    }
    m_running = true;
    m_worker->requestRun(request.folder, request.keep, request.settingsJson,
                         request.encryptionKey, request.cancelGen);
    return true;
}

bool BackupService::restoreNow(const QString &path, ExportImportManager::ImportMode mode,
                               bool restoreSettings)
{
    if (!m_worker || path.trimmed().isEmpty())
        return false;
    PendingRequest request;
    request.kind = PendingRequest::Kind::Restore;
    request.cancelGen = m_cancelGen->load(std::memory_order_relaxed);
    request.path = path.trimmed();
    request.mode = mode;
    request.restoreSettings = restoreSettings;
    request.encryptionKey = walletKey();
    if (m_running) {
        m_pending.enqueue(request);
        return true;
    }
    m_running = true;
    m_restoring = true;
    m_worker->requestRestore(request.path, request.mode, request.encryptionKey,
                             request.restoreSettings, request.cancelGen);
    return true;
}

void BackupService::cancel()
{
    // Cancel the active run and drop anything queued behind it. The
    // generation bump makes a cancel-before-start stick at run start, and
    // the flag stops an in-flight export promptly.
    m_cancelGen->fetch_add(1, std::memory_order_relaxed);
    m_pending.clear();
    if (m_worker)
        m_worker->requestCancel(); // atomic: safe to call from the GUI thread
}

void BackupService::startPending()
{
    if (m_running || m_pending.isEmpty() || !m_worker)
        return;
    const PendingRequest request = m_pending.dequeue();
    m_running = true;
    if (request.kind == PendingRequest::Kind::Backup) {
        m_restoring = false;
        m_worker->requestRun(request.folder, request.keep, request.settingsJson,
                             request.encryptionKey, request.cancelGen);
    } else {
        m_restoring = true;
        m_worker->requestRestore(request.path, request.mode, request.encryptionKey,
                                 request.restoreSettings, request.cancelGen);
    }
}

QString BackupService::walletKey() const
{
    return m_keyProvider ? m_keyProvider() : QString();
}

void BackupService::schedule()
{
    if (!m_timer)
        return;
    const bool enabled = m_settings->backupsEnabled();
    if (enabled) {
        if (!m_timer->isActive())
            m_timer->start();
    } else {
        m_timer->stop();
    }
    // Only run a backup on the disabled -> enabled transition (once), never
    // from the run-finished handler: otherwise a failing first backup
    // (lastBackupMs()==0) or a cancelled one immediately restarted itself.
    const bool justEnabled = enabled && !m_backupsWereEnabled;
    m_backupsWereEnabled = enabled;
    if (justEnabled && m_thread)
        maybeRunCatchUp();
}

void BackupService::maybeRunCatchUp()
{
    if (!m_settings->backupsEnabled())
        return;
    const qint64 last = m_settings->lastBackupMs();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (last == 0 || now - last >= kBackupIntervalMs)
        runNow();
}
