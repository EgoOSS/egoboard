#include "ApplicationContext.h"

#include "AutoPaster.h"
#include "PortalPaster.h"
#include "ScreencastWatcher.h"
#include "BackupService.h"
#include "BookmarkManager.h"
#include "ClipboardWatcher.h"
#include "DatabaseSchema.h"
#include "EgoboardDbusAdaptor.h"
#include "ExpireScheduler.h"
#include "ExportImportManager.h"
#include "GroupTreeModel.h"
#include "HotkeyManager.h"
#include "IconThemeManager.h"
#include "KWinCursorTracker.h"
#include "LayerShellHelper.h"
#include "WlrDataControlHelper.h"
#include "ScriptActionManager.h"
#include "SettingsManager.h"
#include "SnippetManager.h"
#include "StorageManager.h"
#include "SystemThemeWatcher.h"
#include "ThemeManager.h"
#include "ui/DesignTokens.h"
#include "TrayController.h"
#include "VacuumWorker.h"
#include "EncryptionManager.h"
#include "OcrWorker.h"
#include "TransformEngine.h"
#include "WaylandActiveWindowTracker.h"
#include "X11ActiveWindowTracker.h"
#include "ui/MainWindow.h"
#include "ui/QuickPasteMenu.h"
#include "ui/UiHelpers.h"

#include <KNotification>

#include <QApplication>
#include <QCryptographicHash>
#include <QCoreApplication>
#include <QDateTime>
#include <QDBusConnection>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeData>
#include <QProcess>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QTextDocument>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QVariant>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <memory>

namespace {
constexpr qint64 kVacuumSizeThresholdBytes = 50 * 1024 * 1024;
constexpr int kDiskCapCheckInterval = 25; // captures between cap enforcements

void playCaptureSound()
{
    // QApplication::beep() can be silent on Wayland when the desktop bell is
    // disabled. Prefer the freedesktop sound theme when libcanberra is present.
    static const QString canberraPlayer =
        QStandardPaths::findExecutable(QStringLiteral("canberra-gtk-play"));
    if (!canberraPlayer.isEmpty()
        && QProcess::startDetached(canberraPlayer, {QStringLiteral("--id=message-new-instant")})) {
        return;
    }
    QApplication::beep();
}

// Stale "Image -> PNG file" temps from earlier runs (crashed/killed before
// cleanup) are removed when older than 1 h. Bound to the egoboard-* prefix
// so unrelated /tmp files are never touched.
void sweepStaleTempPngs()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    const QDir tempDir(dir);
    const qint64 horizon = QDateTime::currentMSecsSinceEpoch() - 60 * 60 * 1000;
    const QFileInfoList files =
        tempDir.entryInfoList(QStringList() << QStringLiteral("egoboard-*.png"), QDir::Files);
    for (const QFileInfo &info : files) {
        if (info.lastModified().toMSecsSinceEpoch() <= horizon)
            QFile::remove(info.absoluteFilePath());
    }
}

// --- scale benchmark (P6-15) -------------------------------------------------
// Nearest-rank percentile over the samples: p95 of 9 runs is the second
// slowest run, so one unlucky sample shows up while timer noise alone cannot
// fail a gate.
qint64 benchPercentile(const QVector<qint64> &samples, double fraction)
{
    if (samples.isEmpty())
        return 0;
    QVector<qint64> sorted = samples;
    std::sort(sorted.begin(), sorted.end());
    const int index = qBound(0, int(std::ceil(fraction * sorted.size())) - 1,
                             int(sorted.size()) - 1);
    return sorted.at(index);
}

struct BenchStage {
    QString label;
    QVector<qint64> samplesMs;
    qint64 budgetMs = 0;
};

// Fail-on-regression policy: a stage's p95 may grow by this factor over the
// recorded baseline before the gate fails. Sub-millisecond stages are compared
// at the timer's own 1 ms resolution through the floor.
constexpr double kBenchRegressionFactor = 1.25;
// Short stages (a 10k group-tree rebuild is ~20 ms) move by tens of percent
// from scheduling noise alone, so the bar also carries an absolute slack.
constexpr qint64 kBenchRegressionSlackMs = 50;
constexpr qint64 kBenchRegressionFloorMs = 2;
constexpr int kBenchBaselineSchema = 1;
// P6-15 keyset proof: one page fetched from a cursor parked at the top, the
// middle and the bottom of the history must cost the same. The gate compares
// the deepest fetch against the shallowest, so an OFFSET-style scan fails at
// any machine speed (a plain budget would pass on a fast host).
constexpr double kKeysetDepthFactor = 4.0;
constexpr qint64 kKeysetDepthSlackUs = 20'000; // 20 ms of scheduler slack
constexpr qint64 kKeysetPageBudgetMs = 50;
constexpr int kKeysetDepthRuns = 9;
// P6-15 VACUUM proof: maintenance runs on VacuumWorker's own thread and
// connection; a page the GUI connection fetches meanwhile must not wait for
// the whole compaction.
constexpr qint64 kVacuumStallBudgetMs = 1'000;
constexpr qint64 kVacuumProofTimeoutMs = 120'000;

// The baseline lives with the sources (bench/baseline-<entries>.json), so the
// comparison does not depend on the working directory. A binary that carries no
// source path (packaged AppImage) simply reports that no baseline was found.
QString benchBaselineDefaultPath(int entries)
{
    const QString fileName = QStringLiteral("baseline-%1.json").arg(entries);
#ifdef EGOBOARD_SOURCE_DIR
    const QDir sourceDir(QStringLiteral(EGOBOARD_SOURCE_DIR));
    if (sourceDir.exists())
        return sourceDir.filePath(QStringLiteral("bench/") + fileName);
#endif
    return QDir::current().filePath(QStringLiteral("bench/") + fileName);
}
} // namespace

ApplicationContext::ApplicationContext(const QString &databasePath, bool fullGui, QObject *parent)
    : QObject(parent)
    , m_fullGui(fullGui)
{
    const QString dbDir = QFileInfo(databasePath).absolutePath();
    QDir().mkpath(dbDir);
    // History holds secrets: the directory must not be world-readable.
    QFile::setPermissions(dbDir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    m_settings = new SettingsManager(this);
    m_storage = new StorageManager(databasePath, this);
    m_bookmarks = new BookmarkManager(m_storage->database(), this);
    m_snippets = new SnippetManager(m_storage->database(), this);
    m_io = new ExportImportManager(m_storage, m_bookmarks, m_snippets, this);

    // Vacuum runs on its own thread/connection so the GUI connection stays
    // responsive while the database is being compacted.
    m_vacuumThread = new QThread(this);
    m_vacuumWorker = new VacuumWorker(databasePath);
    // Encrypted databases need the key on the worker's own connection, or
    // every scheduled VACUUM/checkpoint silently fails ("file is not a
    // database") and the database never compacts.
    m_vacuumWorker->setKeyProvider([this] { return maintenanceEncryptionKey(); });
    m_vacuumWorker->moveToThread(m_vacuumThread);
    connect(m_vacuumThread, &QThread::finished, m_vacuumWorker, &QObject::deleteLater);
    connect(m_vacuumWorker, &VacuumWorker::finished, this, &ApplicationContext::vacuumFinished);
    m_vacuumThread->start();

    m_encryption = new EncryptionManager(this);
    const auto reportProblem = [this](const QString &message) {
        qWarning("egoboard: %s", qPrintable(message));
        if (!m_fullGui)
            return;
        KNotification::event(QStringLiteral("encryptionProblem"),
                             QObject::tr("Database encryption problem"), message,
                             QStringLiteral("security-medium"), KNotification::CloseOnTimeout);
    };
    const auto statusText = [](EncryptionManager::Status status) -> QString {
        switch (status) {
        case EncryptionManager::Status::NotAvailable:
            return QObject::tr("SQLCipher is not available in this build");
        case EncryptionManager::Status::WalletDisabled:
            return QObject::tr("KWallet is disabled");
        case EncryptionManager::Status::WalletOpenFailed:
            return QObject::tr("KWallet could not be opened");
        case EncryptionManager::Status::WalletOperationFailed:
            return QObject::tr("the wallet operation failed");
        case EncryptionManager::Status::EntryMissing:
            return QObject::tr("no database key is stored in KWallet");
        case EncryptionManager::Status::Ok:
            break;
        }
        return {};
    };

    if (m_settings->encryptionEnabled()) {
        // Make the on-disk state match the setting: unlock a locked database,
        // or encrypt a plaintext one in place (e.g. enabled in a config copy).
        QString key;
        EncryptionManager::Status status = m_encryption->readKey(&key);
        if (EncryptionManager::shouldProvisionKey(status, m_storage->requiresEncryptionKey())
            && m_storage->isSqlCipherAvailable()) {
            // First enable with genuinely no stored key on a non-encrypted DB:
            // provision one so it does not stay plaintext behind an enabled
            // setting. Never on a transient wallet read/open failure (a stored
            // key may still exist) or on an already-encrypted DB (a fresh key
            // cannot unlock it and would overwrite a real wallet key).
            QString fresh = EncryptionManager::generateKey();
            if (m_encryption->writeKey(fresh) == EncryptionManager::Status::Ok) {
                key = fresh;
                status = EncryptionManager::Status::Ok;
            }
            EncryptionManager::wipeKey(fresh);
        }
        if (status != EncryptionManager::Status::Ok || key.isEmpty()) {
            reportProblem(QObject::tr(
                              "Encryption is enabled but the history database cannot be unlocked: %1.")
                              .arg(statusText(status)));
        } else if (m_storage->requiresEncryptionKey()) {
            if (!m_storage->setEncryptionKey(key)) {
                reportProblem(QObject::tr("The key from KWallet was rejected while opening the database."));
            } else if (!m_storage->verifyEncryptionKey()) {
                reportProblem(QObject::tr("Encryption key verification failed after unlock."));
            }
        } else if (!m_storage->changeEncryptionKey(key)) {
            reportProblem(QObject::tr("Encryption is enabled but the history database could not be encrypted. "
                                      "Check that SQLCipher is available (-DEGOBOARD_USE_SQLCIPHER=ON)."));
        }
        // Key material must not linger in this stack frame's QString heap
        // after the unlock/encrypt attempt (P4-11).
        EncryptionManager::wipeKey(key);
    } else if (m_storage->requiresEncryptionKey()) {
        // Disabling the setting without decrypting leaves the file unreadable.
        reportProblem(QObject::tr(
            "The history database is encrypted but encryption is disabled in settings. "
            "Re-enable it to unlock the database, or decrypt it from the settings dialog."));
    }

    if (!m_fullGui)
        return;

    m_scripts = new ScriptActionManager(this);
    // P4-11 ordering: create the paster before any signal that can use it
    // (D-Bus copyRequested/pasteRequested). The service is only registered
    // in start(), but a queued signal from a previous session must never
    // find m_paster null; the handlers also null-check defensively.
    if (QGuiApplication::platformName() == QLatin1String("wayland"))
        m_tracker = std::make_unique<WaylandActiveWindowTracker>();
    else
        m_tracker = std::make_unique<X11ActiveWindowTracker>();
    m_watcher = new ClipboardWatcher(QGuiApplication::clipboard(), m_settings, m_tracker.get(),
                                     this);
    m_dataControl = new WlrDataControlHelper(m_settings, m_tracker.get(), this);
    // One self-write dedup gate shared by both capture paths and the paster.
    m_watcher->setCaptureGate(&m_captureGate);
    m_dataControl->setCaptureGate(&m_captureGate);
    // While a data-control device owns Wayland clipboard observation, suspend
    // QClipboard's Clipboard-mode capture so selections are neither read
    // synchronously on the GUI thread nor captured twice (use_count +2).
    connect(m_dataControl, &WlrDataControlHelper::activeChanged,
            m_watcher, &ClipboardWatcher::setDataControlActive);
    m_paster = new AutoPaster(&m_captureGate, this);
    m_portal = new PortalPaster(this);
    m_paster->setSettingsManager(m_settings);
    m_paster->setPortalPaster(m_portal);
    m_dbus = new EgoboardDbusAdaptor(m_storage, this);
    connect(m_dbus, &EgoboardDbusAdaptor::pasteRequested, this,
            [this](qint64 entryId) { pasteEntry(entryId); });
    // KRunner's per-match actions: copy leaves the keystroke to the user, pin
    // and delete map straight onto storage.
    connect(m_dbus, &EgoboardDbusAdaptor::copyRequested, this, [this](qint64 entryId) {
        if (!m_paster)
            return;
        ClipboardRecord record;
        if (m_storage->fetchFull(entryId, &record))
            m_paster->copyToClipboard(record);
    });
    connect(m_dbus, &EgoboardDbusAdaptor::pinRequested, this, [this](qint64 entryId, bool pinned) {
        m_storage->setPinned(entryId, pinned);
    });
    connect(m_dbus, &EgoboardDbusAdaptor::deleteRequested, this, [this](qint64 entryId) {
        m_storage->removeEntries({entryId});
    });
    connect(m_dbus, &EgoboardDbusAdaptor::showQuickPasteRequested, this,
            &ApplicationContext::showQuickPaste);
    connect(m_dbus, &EgoboardDbusAdaptor::showWindowRequested, this,
            &ApplicationContext::showMainWindow);
    connect(m_dbus, &EgoboardDbusAdaptor::cursorPosReported, this,
            [](int x, int y) { KWinCursorTracker::reportGlobalPos(x, y); });
    m_cast = new ScreencastWatcher(this);
    m_expire = new ExpireScheduler(m_storage, m_settings, this);
    m_hotkeys = new HotkeyManager(this);
    m_tray = new TrayController(m_storage, m_settings, this);
    m_window = std::make_unique<MainWindow>(*this);
    m_quickPaste = new QuickPasteMenu(m_storage, m_settings->quickPasteCount());
    m_quickPaste->setSettings(m_settings);
    m_quickPaste->setTwoLine(m_settings->quickPasteTwoLine());
    m_ocr = new OcrWorker(m_storage, this);
    m_ocr->setLanguage(m_settings->ocrLanguage());
    m_ocr->setMaxChars(m_settings->ocrMaxChars());
    connect(m_settings, &SettingsManager::changed, this, [this] {
        m_ocr->setLanguage(m_settings->ocrLanguage());
        m_ocr->setMaxChars(m_settings->ocrMaxChars());
        m_quickPaste->setItemCount(m_settings->quickPasteCount());
        m_quickPaste->setTwoLine(m_settings->quickPasteTwoLine());
        UiHelpers::setReduceMotion(m_settings->reduceMotion());
        syncPortalSession(); // opt-in/out takes effect without a restart
    });
    connect(m_ocr, &OcrWorker::recognized, this, [this](qint64 id, const QString &text){
        m_storage->setOcrText(id, text);
    });

    // Window opacity: new top-level windows pick it up when they are shown
    // (eventFilter), open ones when the setting changes. Wired here rather
    // than in start() so the headless smoke path and the GUI agree.
    qApp->installEventFilter(this);
    UiHelpers::setWindowOpacityPercent(m_settings->windowOpacityPercent());
    connect(m_settings, &SettingsManager::changed, this, [this] {
        UiHelpers::setWindowOpacityPercent(m_settings->windowOpacityPercent());
        applyWindowOpacityToOpenWindows();
    });
}

bool ApplicationContext::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::Show) {
        if (auto *widget = qobject_cast<QWidget *>(watched);
            widget && widget->isWindow() && !widget->property("egoFading").toBool()) {
            UiHelpers::applyWindowOpacity(widget);
        }
    }
    return QObject::eventFilter(watched, event);
}

void ApplicationContext::applyWindowOpacityToOpenWindows()
{
    for (QWidget *widget : QApplication::topLevelWidgets()) {
        if (widget->isVisible() && !widget->property("egoFading").toBool())
            UiHelpers::applyWindowOpacity(widget);
    }
}

ApplicationContext::~ApplicationContext()
{
    cleanupTempPngs();
    if (m_vacuumThread) {
        m_vacuumThread->quit();
        // VACUUM is not interruptible. Do not destroy a running QThread after
        // an arbitrary timeout; wait until SQLite has released its connection.
        m_vacuumThread->wait();
    }
    // Tear the GUI down first (it references the managers below), then the
    // helpers that hold their own QSqlDatabase handles, so they are released
    // before the storage manager removes its connection; otherwise Qt warns
    // that the connection is still in use.
    m_window.reset();
    delete m_quickPaste; // parentless popup, not owned by the QObject tree
    m_quickPaste = nullptr;
    delete m_snippets;
    m_snippets = nullptr;
    delete m_bookmarks;
    m_bookmarks = nullptr;
}

void ApplicationContext::start()
{
    if (m_dbus && !m_dbus->registerService()) {
        // A same-UID process already owns the name (or the bus refused the
        // export): KRunner search and second-instance activation go to the
        // squatter, so say so instead of failing silently.
        qWarning("egoboard: cannot own the D-Bus name org.egoboard.Egoboard "
                 "(another instance or squatter owns it)");
    }

    if (!m_fullGui) return;

    connect(m_watcher, &ClipboardWatcher::captured, this, &ApplicationContext::onCaptured);
    connect(m_watcher, &ClipboardWatcher::excludedSensitive, this,
            [](const QString &reason) {
                KNotification::event(
                    QStringLiteral("sensitiveSkipped"),
                    QObject::tr("Sensitive content not saved"),
                    QObject::tr("Looks like %1 — excluded from history as configured.")
                        .arg(reason.isEmpty() ? QObject::tr("sensitive data") : reason),
                    QStringLiteral("security-medium"),
                    KNotification::CloseOnTimeout);
            });
    connect(m_dataControl, &WlrDataControlHelper::captured, this, &ApplicationContext::onCaptured);
    connect(m_dataControl, &WlrDataControlHelper::excludedSensitive, this,
            [](const QString &reason) {
                KNotification::event(
                    QStringLiteral("sensitiveSkipped"),
                    QObject::tr("Sensitive content not saved"),
                    QObject::tr("Looks like %1 — excluded from history as configured.")
                        .arg(reason.isEmpty() ? QObject::tr("sensitive data") : reason),
                    QStringLiteral("security-medium"),
                    KNotification::CloseOnTimeout);
            });
    const auto notifyRedacted = [](const QString &kinds) {
        KNotification::event(
            QStringLiteral("sensitiveRedacted"),
            QObject::tr("Sensitive content redacted"),
            QObject::tr("Stored with %1 hidden. Copy the entry again to get the redacted version.")
                .arg(kinds.isEmpty() ? QObject::tr("secrets") : kinds),
            QStringLiteral("security-medium"),
            KNotification::CloseOnTimeout);
    };
    connect(m_watcher, &ClipboardWatcher::redactedSensitive, this, notifyRedacted);
    connect(m_dataControl, &WlrDataControlHelper::redactedSensitive, this, notifyRedacted);

    // Paste-back failures (missing payload, no key injection available) must
    // not be silent: the user pressed paste and nothing happened.
    connect(m_paster, &AutoPaster::failed, this, [](const QString &reason) {
        KNotification::event(QStringLiteral("pasteFailed"), QObject::tr("Paste failed"), reason,
                             QStringLiteral("dialog-warning"), KNotification::CloseOnTimeout);
    });
    // A denied or timed-out portal consent attempt is never silent either:
    // the hint says what happened and how to retry (re-toggle the setting).
    connect(m_portal, &PortalPaster::attemptFailed, this, [](const QString &hint) {
        KNotification::event(QStringLiteral("portalPasteFailed"),
                             QObject::tr("Portal paste unavailable"), hint,
                             QStringLiteral("dialog-warning"), KNotification::CloseOnTimeout);
    });

    // Auto-expire rules: apply at startup + every 15 min + after capture bursts.
    connect(m_watcher, &ClipboardWatcher::captured, m_expire,
            &ExpireScheduler::scheduleAfterCapture);
    connect(m_dataControl, &WlrDataControlHelper::captured, m_expire,
            &ExpireScheduler::scheduleAfterCapture);
    connect(m_expire, &ExpireScheduler::expired, this, [this](int) {
        // Always drain accumulated ids on every sweep emission: leaving them
        // queued while the window is hidden grew the list unboundedly, inflated
        // later counts and made a later toast Undo restore older sweeps too.
        const QList<qint64> ids = m_expire->takeLastExpiredIds();
        if (ids.isEmpty())
            return;
        // U11 expire-sweep undo: a toast restoring exactly the swept ids while
        // the window is up; the background notification when it is not.
        if (m_window && m_window->isVisible())
            m_window->showExpiredToast(int(ids.size()), ids);
        else
            KNotification::event(QStringLiteral("entriesExpired"), QObject::tr("Auto-expire"),
                                 QObject::tr("%n old entrie(s) removed by your expire rules.", "",
                                             int(ids.size())),
                                 QStringLiteral("document-edit"), KNotification::CloseOnTimeout);
    });
    m_expire->start();
    connect(m_settings, &SettingsManager::changed, this, [this] {
        m_watcher->setDebounceInterval(m_settings->debounceMs());
        applyAppearance();
    });

    // Plasma can switch its color scheme or icon theme while Egoboard runs:
    // re-read the scheme files when kdeglobals reports that they moved.
    m_systemTheme = new SystemThemeWatcher(this);
    connect(m_systemTheme, &SystemThemeWatcher::changed, this, [this] {
        applyAppearance(/*force=*/true);
    });

    connect(m_hotkeys, &HotkeyManager::toggleRequested, this,
            &ApplicationContext::toggleMainWindow);
    connect(m_hotkeys, &HotkeyManager::quickPasteRequested, this,
            &ApplicationContext::showQuickPaste);
    connect(m_hotkeys, &HotkeyManager::deleteLastRequested, this,
            &ApplicationContext::deleteLastEntry);

    connect(m_tray, &TrayController::toggleRequested, this, &ApplicationContext::toggleMainWindow);
    connect(m_tray, &TrayController::quickPasteRequested, this, &ApplicationContext::showQuickPaste);
    connect(m_tray, &TrayController::pasteRequested, this,
            [this](qint64 entryId) { pasteEntry(entryId); });
    connect(m_tray, &TrayController::settingsRequested, m_window.get(), &MainWindow::openSettings);
    connect(m_tray, &TrayController::clearRequested, m_window.get(), &MainWindow::clearHistory);
    connect(m_tray, &TrayController::quitRequested, qApp, &QCoreApplication::quit);

    // R6 screencast awareness: status-dot indicator plus preview auto-blur
    // while the screen is shared (best-effort PipeWire probe, graceful down).
    connect(m_cast, &ScreencastWatcher::sharingChanged, m_window.get(),
            &MainWindow::setScreencastActive);
    m_cast->start();

    connect(m_quickPaste, &QuickPasteMenu::pasteRequested, this,
            [this](qint64 entryId) { pasteEntry(entryId); });
    connect(m_quickPaste, &QuickPasteMenu::copyRequested, this, [this](qint64 entryId) {
        if (!m_paster)
            return;
        ClipboardRecord record;
        if (m_storage->fetchFull(entryId, &record))
            m_paster->copyToClipboard(record);
    });

    m_watcher->start();
    m_dataControl->start();
    m_watcher->setDataControlActive(m_dataControl->isActive());
    // The autostart entry names this binary; re-point it after a rebuild, an
    // install or a move, otherwise login keeps launching the old path.
    m_settings->ensureAutostartEntry();
    // Apply the configured theme before any window is shown.
    UiHelpers::setReduceMotion(m_settings->reduceMotion());
    applyAppearance();
    syncPortalSession(); // per-session consent starts here when opted in
    if (m_settings->startVisible())
        m_window->show();

    // Automatic JSON backups: daily, on a worker thread with its own database
    // connection, and only when the user enabled them.
    m_backup = new BackupService(m_storage->databasePath(), m_settings, this);
    m_backup->setKeyProvider([this] { return maintenanceEncryptionKey(); });
    connect(m_backup, &BackupService::finished, this,
            [](bool ok, const QString &path, const QString &error) {
                if (ok) {
                    qInfo("egoboard: backup written to %s", qPrintable(QFileInfo(path).fileName()));
                    return;
                }
                qWarning("egoboard: backup failed: %s", qPrintable(error));
                KNotification::event(QStringLiteral("backupFailed"), QObject::tr("Backup failed"),
                                     error, QStringLiteral("dialog-warning"),
                                     KNotification::CloseOnTimeout);
            });
    // A restore happens on the worker thread against its own connection, so
    // the GUI connection drops cached statements and models reload from page
    // one afterwards (also when !ok, in case a partial step touched the DB).
    connect(m_backup, &BackupService::restoreFinished, this,
            [this](bool ok, const QString &path, const QString &error, int imported, int merged,
                   int skipped) {
                m_storage->notifyStorageReset();
                if (!ok) {
                    qWarning("egoboard: restore failed: %s", qPrintable(error));
                    KNotification::event(QStringLiteral("restoreFailed"),
                                         QObject::tr("Restore failed"), error,
                                         QStringLiteral("dialog-warning"),
                                         KNotification::CloseOnTimeout);
                    return;
                }
                qInfo("egoboard: restored %s (%d added, %d merged, %d skipped)",
                      qPrintable(QFileInfo(path).fileName()), imported, merged, skipped);
                KNotification::event(QStringLiteral("restoreFinished"),
                                     QObject::tr("Backup restored"),
                                     QObject::tr("%1 entries added, %2 merged, %3 skipped.")
                                         .arg(imported).arg(merged).arg(skipped),
                                     QStringLiteral("document-revert"),
                                     KNotification::CloseOnTimeout);
            });
    m_backup->start();

    // Capture pause: tray entry, global shortcut and (optionally) the session
    // lock all funnel into one state.
    connect(m_tray, &TrayController::pauseToggled, this,
            [this](bool paused) { setCapturePaused(paused); });
    connect(m_tray, &TrayController::wheelSteps, this,
            &ApplicationContext::cycleRecentClipboard);
    connect(m_hotkeys, &HotkeyManager::pauseToggleRequested, this,
            [this](bool paused) { setCapturePaused(paused); });
    // pause-on-lock follows the live toggle without a restart (P4-11).
    connect(m_settings, &SettingsManager::changed, this,
            &ApplicationContext::watchSessionLock);
    watchSessionLock();

    // Snippet hotkeys mirror the database: bind at startup and after every
    // snippet change, reporting whatever could not be bound.
    connect(m_hotkeys, &HotkeyManager::snippetRequested, this, &ApplicationContext::pasteSnippet);
    connect(m_snippets, &SnippetManager::snippetsChanged, this, [this] {
        bindSnippetShortcuts();
    });
    // Imports and restores rewrite the snippets table behind the manager's back.
    connect(m_storage, &StorageManager::storageReset, this, [this] {
        bindSnippetShortcuts();
    });
    bindSnippetShortcuts();

    scheduleVacuumChecks();
    scheduleIntegrityCheck();

    // Retention caps are enforced after capture bursts (every 25th capture);
    // this periodic pass catches the smaller bursts that never reach 25.
    m_retentionTimer = new QTimer(this);
    m_retentionTimer->setInterval(5 * 60 * 1000);
    connect(m_retentionTimer, &QTimer::timeout, this, [this] {
        const qint64 cap = m_settings->diskCapBytes();
        const qint64 maxEntries = m_settings->maxEntries();
        if (cap > 0)
            m_storage->enforceDiskCap(cap);
        if (maxEntries > 0)
            m_storage->enforceMaxEntries(maxEntries);
    });
    m_retentionTimer->start();
}

void ApplicationContext::applyAppearance(bool force)
{
    const QString colorTheme = m_settings->theme();
    const QString iconTheme = m_settings->iconTheme();
    const TextAppearance::Overrides text = m_settings->textAppearance();
    const int cornerRadius = m_settings->cornerRadius();
    const DesignTokens::Density density =
        DesignTokens::densityFromString(m_settings->listDensity());

    // Saving the settings dialog writes every key, so this runs once per
    // changed setting; skip the ones that did not touch the appearance at all.
    if (!force && colorTheme == m_appliedColorTheme && iconTheme == m_appliedIconTheme
        && text == m_appliedText && cornerRadius == m_appliedCornerRadius
        && density == m_appliedDensity) {
        return;
    }
    m_appliedColorTheme = colorTheme;
    m_appliedIconTheme = iconTheme;
    m_appliedText = text;
    m_appliedCornerRadius = cornerRadius;
    m_appliedDensity = density;

    // Tokens first: the restyle pass ThemeManager runs at the end of its apply
    // regenerates every sheet and margin from the values set here.
    DesignTokens::setCornerRadius(cornerRadius);
    DesignTokens::setDensity(density);
    ThemeManager::apply(colorTheme, text);
    IconThemeManager::apply(iconTheme);

    // Theme icons are re-resolved on the next paint, so nudge the widgets that
    // are on screen (an open settings dialog included) to pick them up now.
    const auto widgets = QApplication::allWidgets();
    for (QWidget *widget : widgets)
        widget->update();
}

void ApplicationContext::onCaptured(const ClipboardRecord &record)
{
    // A worker-thread restore is replacing/merging this same SQLite file:
    // writing from the GUI connection now contends on the writer lock and any
    // rows written during Overwrite are lost anyway. Skip during the restore.
    if (m_backup && m_backup->isRestoring())
        return;
    // A new copy moves the top of the history, so a wheel walk starts over.
    m_trayCycle.reset();

    // U16: skip feedback when the captured content is already at the top.
    bool alreadyAtTop = false;
    if (m_settings && (m_settings->captureSoundEnabled() || m_settings->captureNotificationEnabled())) {
        FilterSpec trivial;
        bool hasMore = false;
        const auto top = m_storage->fetchPage(trivial, {}, 1, &hasMore);
        if (!top.isEmpty() && !top.first().hash.isEmpty() && top.first().hash == record.hash)
            alreadyAtTop = true;
    }

    bool updatedExisting = false;
    const qint64 id = m_storage->insertOrUpdate(record, &updatedExisting);
    if (id == 0)
        return;

    // U16: capture feedback — sound + notification, suppressed when the
    // content was already at the top (re-copy of the same payload).
    if (!alreadyAtTop && m_settings && m_window) {
        if (m_settings->captureSoundEnabled())
            playCaptureSound();
        if (m_settings->captureNotificationEnabled() && m_settings->notificationsEnabled()) {
            const QString source = record.sourceApp.isEmpty()
                                       ? tr("Unknown source")
                                       : record.sourceApp;
            const QString text = record.textData.isEmpty() ? record.preview : record.textData;
            KNotification::event(
                QStringLiteral("capture"),
                tr("New clipboard entry"),
                tr("%1\n\n%2").arg(source, text.left(200)),
                QStringLiteral("edit-paste"),
                KNotification::CloseOnTimeout);
        }
    }

    // Queue OCR for new image entries (local tesseract, no network)
    if (!updatedExisting && record.type == ContentType::Image && record.hasBlob && m_ocr
        && m_settings && m_settings->ocrEnabled() && OcrWorker::isAvailable()) {
        m_ocr->recognize(id, record.blobData);
    }

    // Optional retention caps: checked every N captures to amortize the cost.
    const qint64 cap = m_settings->diskCapBytes();
    const qint64 maxEntries = m_settings->maxEntries();
    if ((cap > 0 || maxEntries > 0) && ++m_captureCounter % kDiskCapCheckInterval == 0) {
        if (cap > 0)
            m_storage->enforceDiskCap(cap);
        if (maxEntries > 0)
            m_storage->enforceMaxEntries(maxEntries);
    }
}

void ApplicationContext::toggleMainWindow()
{
    if (m_window->isVisible())
        m_window->hide();
    else
        showMainWindow();
}

void ApplicationContext::showMainWindow()
{
    if (!m_window)
        return;
    m_window->showNormal();
    m_window->raise();
    m_window->activateWindow();
}

void ApplicationContext::syncPortalSession()
{
    if (!m_portal || !m_settings)
        return;
    if (QGuiApplication::platformName() == QLatin1String("wayland")
        && m_settings->portalPasteEnabled())
        m_portal->ensureSession();
    else
        m_portal->closeSession();
}

void ApplicationContext::showQuickPaste()
{
    if (m_window->isVisible())
        m_window->hide();
    m_quickPaste->popupAtCursor();
}

void ApplicationContext::pasteEntry(qint64 entryId, PasteVariant variant, bool keepWindowOpen)
{
    ClipboardRecord record;
    if (!m_storage->fetchFull(entryId, &record))
        return;

    // Text variants reshape the payload before it reaches the clipboard.
    const bool wantsPlainText = variant == PasteVariant::PlainText
        || (variant == PasteVariant::Normal && m_settings->pasteAsPlainText());
    const bool textVariant = variant == PasteVariant::UpperCase
        || variant == PasteVariant::LowerCase || variant == PasteVariant::WithTimestamp;
    if ((wantsPlainText || textVariant)
        && (record.type == ContentType::Text || record.type == ContentType::RichText)) {
        if (record.type == ContentType::RichText) {
            QTextDocument document;
            document.setHtml(record.textData);
            record.textData = document.toPlainText();
            record.type = ContentType::Text;
        }
        if (variant == PasteVariant::UpperCase)
            record.textData = record.textData.toUpper();
        else if (variant == PasteVariant::LowerCase)
            record.textData = record.textData.toLower();
        else if (variant == PasteVariant::WithTimestamp)
            record.textData = QDateTime::currentDateTime().toString(
                                  QStringLiteral("[yyyy-MM-dd HH:mm] "))
                + record.textData;
    }
    // "Image → PNG file": swap in a Files record pointing at the temp PNG;
    // on failure the original image is pasted as usual.
    if (variant == PasteVariant::ImageAsPngFile && record.type == ContentType::Image
        && record.hasBlob) {
        const ClipboardRecord file = imageAsPngFileRecord(record);
        if (file.type == ContentType::Files)
            record = file;
    }

    // "Bump on paste": move the pasted entry back to the top of the history.
    if (m_settings->bumpOnPaste())
        m_storage->touchEntry(entryId);

    QWidget *hideTarget = nullptr;
    if (!keepWindowOpen && m_settings->closeAfterPaste()) {
        if (m_window->isVisible())
            hideTarget = m_window.get();
        else if (m_quickPaste->isVisible())
            hideTarget = m_quickPaste;
    }
    if (!m_paster)
        return;
    m_paster->paste(record, hideTarget);
}

ClipboardRecord ApplicationContext::imageAsPngFileRecord(const ClipboardRecord &image)
{
    sweepStaleTempPngs();
    QImage img;
    if (!img.loadFromData(image.blobData, "PNG"))
        return {};
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    QDir().mkpath(dir);
    // Unpredictable + owner-only + O_EXCL: no symlink hijack, no world read.
    QTemporaryFile temp(dir + QStringLiteral("/egoboard-XXXXXX.png"));
    temp.setAutoRemove(false);
    if (!temp.open())
        return {};
    QFile::setPermissions(temp.fileName(), QFile::ReadOwner | QFile::WriteOwner);
    const QString path = temp.fileName();
    temp.close();
    if (!img.save(path, "PNG")) {
        QFile::remove(path);
        return {};
    }
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
    // Track the temp for cleanup (P4-11): it must survive until the user
    // pastes into the target (async), so it is kept for 5 minutes and
    // removed on destruction; at most 5 are kept.
    m_tempPngFiles.append(path);
    while (m_tempPngFiles.size() > 5) {
        QFile::remove(m_tempPngFiles.takeFirst());
    }
    QTimer::singleShot(5 * 60 * 1000, this, [this, path] {
        QFile::remove(path);
        m_tempPngFiles.removeAll(path);
    });
    ClipboardRecord file;
    file.type = ContentType::Files;
    file.textData = QString::fromUtf8(
        QJsonDocument(QJsonArray{path}).toJson(QJsonDocument::Compact));
    file.sizeBytes = QFileInfo(path).size();
    file.preview = QStringLiteral("PNG file: %1").arg(QFileInfo(path).fileName());
    return file;
}

void ApplicationContext::cleanupTempPngs()
{
    for (const QString &path : m_tempPngFiles)
        QFile::remove(path);
    m_tempPngFiles.clear();
    sweepStaleTempPngs();
}

void ApplicationContext::deleteLastEntry()
{
    // Newest entry first. Pinned entries are protected: if the newest row is
    // pinned the hotkey does nothing rather than removing an older entry.
    const auto page = m_storage->fetchPage(FilterSpec{}, PageCursor{}, 1);
    if (page.isEmpty() || page.first().pinned)
        return;
    m_storage->remove(page.first().id);
}

void ApplicationContext::vacuumNow()
{
    QMetaObject::invokeMethod(m_vacuumWorker, &VacuumWorker::run, Qt::QueuedConnection);
}

QString ApplicationContext::maintenanceEncryptionKey() const
{
    if (!m_settings->encryptionEnabled() || !m_encryption)
        return QString();
    QString key;
    return m_encryption->readKey(&key) == EncryptionManager::Status::Ok ? key : QString();
}

void ApplicationContext::scheduleVacuumChecks()
{
    if (m_storage->databaseFileSize() > kVacuumSizeThresholdBytes)
        vacuumNow();
    m_vacuumTimer = new QTimer(this);
    m_vacuumTimer->setInterval(24 * 60 * 60 * 1000); // daily
    connect(m_vacuumTimer, &QTimer::timeout, this, [this] {
        if (m_storage->databaseFileSize() > kVacuumSizeThresholdBytes)
            vacuumNow();
    });
    m_vacuumTimer->start();
}

void ApplicationContext::scheduleIntegrityCheck()
{
    // One-shot background PRAGMA quick_check on a scratch connection: the GUI
    // connection belongs to the GUI thread, and a damaged file is much easier
    // to explain here than as scattered query errors later.
    const QString path = m_storage->databasePath();
    QString key;
    if (m_settings->encryptionEnabled() && m_encryption)
        m_encryption->readKey(&key);

    QThreadPool::globalInstance()->start([path, key = std::move(key)]() mutable {
        static std::atomic_int counter{0};
        const QString name =
            QStringLiteral("egoboard-integrity-%1").arg(counter.fetch_add(1));
        QString error;
        bool ok = false;
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
            db.setDatabaseName(path);
            if (!db.open()) {
                error = db.lastError().text();
            } else {
                if (!key.isEmpty() && !DatabaseSchema::setKey(db, key))
                    error = QObject::tr("the encryption key was rejected");
                else
                    ok = DatabaseSchema::quickCheck(db, &error);
                db.close();
            }
            db = QSqlDatabase(); // release the handle before removing the connection
        }
        QSqlDatabase::removeDatabase(name);
        EncryptionManager::wipeKey(key);
        if (ok)
            return;
        QMetaObject::invokeMethod(qApp, [error] {
            KNotification::event(
                QStringLiteral("integrityProblem"),
                QObject::tr("Database check failed"),
                QObject::tr("%1\n\nStorage settings can rebuild the search index and restore a "
                            "backup if needed.").arg(error),
                QStringLiteral("security-low"), KNotification::CloseOnTimeout);
        });
    });
}

void ApplicationContext::setCapturePaused(bool paused, bool fromLock)
{
    // Two independent reasons to pause: the user asked for it, or the session
    // is locked. Capture stays off while either applies.
    if (fromLock)
        m_lockPause = paused;
    else
        m_manualPause = paused;
    const bool effective = m_manualPause || m_lockPause;
    const bool changed = effective != m_capturePaused;
    m_capturePaused = effective;

    if (m_watcher)
        m_watcher->setPaused(effective);
    if (m_dataControl)
        m_dataControl->setPaused(effective);
    if (m_tray)
        m_tray->setPaused(effective);
    if (m_hotkeys)
        m_hotkeys->setPaused(effective);

    if (changed && m_fullGui) {
        KNotification::event(effective ? QStringLiteral("capturePaused")
                                       : QStringLiteral("captureResumed"),
                             effective ? QObject::tr("Clipboard capture paused")
                                       : QObject::tr("Clipboard capture resumed"),
                             fromLock ? (effective
                                             ? QObject::tr("The session is locked.")
                                             : QObject::tr("The session was unlocked."))
                                      : QObject::tr("Toggle it again with the tray icon or the "
                                                    "global shortcut."),
                             QStringLiteral("edit-paste"), KNotification::CloseOnTimeout);
    }
}

void ApplicationContext::bindSnippetShortcuts()
{
    if (!m_hotkeys || !m_snippets)
        return;
    m_snippetShortcutProblems = m_hotkeys->setSnippetShortcuts(m_snippets->snippets());
}

void ApplicationContext::pasteSnippet(qint64 snippetId)
{
    if (!m_snippets)
        return;
    const std::optional<Snippet> snippet = m_snippets->snippet(snippetId);
    if (!snippet)
        return;

    // The shortcut expands against whatever is on the clipboard right now and
    // pastes the result like a history entry would be pasted.
    const QString expanded = SnippetManager::expand(snippet->templateText,
                                                    QGuiApplication::clipboard()->text());
    if (expanded.isEmpty())
        return;

    ClipboardRecord record;
    record.type = ContentType::Text;
    record.textData = expanded;
    record.preview = expanded.left(120);
    record.sizeBytes = expanded.toUtf8().size();

    QWidget *hideTarget = nullptr;
    if (m_settings->closeAfterPaste() && m_window->isVisible())
        hideTarget = m_window.get();
    m_paster->paste(record, hideTarget);
}

void ApplicationContext::cycleRecentClipboard(int steps)
{
    // The tray menu shows the newest handful of entries; walking the same window
    // keeps the wheel and the menu consistent.
    constexpr int kCycleWindow = 10;
    const auto recent = m_storage->fetchPage(FilterSpec{}, PageCursor{}, kCycleWindow);
    if (recent.isEmpty()) {
        m_trayCycle.reset();
        return;
    }

    const int index = m_trayCycle.advance(steps, recent.size());
    if (index < 0)
        return;
    const ClipboardRecord &record = recent.at(index);
    ClipboardRecord full;
    if (!m_storage->fetchFull(record.id, &full))
        full = record;

    if (!m_paster->copyToClipboard(full))
        return;

    // Say what is on the clipboard now: without it a wheel scroll looks like it
    // did nothing (the paste target is the user's next Ctrl+V).
    const QString preview = record.preview.isEmpty() ? record.textData : record.preview;
    KNotification::event(QStringLiteral("trayCycle"),
                         tr("Copied from history (%1 of %2)")
                             .arg(m_trayCycle.position())
                             .arg(recent.size()),
                         preview.left(120), QStringLiteral("edit-copy"),
                         KNotification::CloseOnTimeout);
}

void ApplicationContext::onSessionLockChanged(bool locked)
{
    if (locked) {
        // Capture pause follows the live pause-on-lock setting; the trash
        // purge below happens on every lock regardless of it.
        if (m_settings && m_settings->pauseOnLock())
            setCapturePaused(true, true);
        // Soft-deleted rows keep their full payloads (text, blobs, OCR) for
        // the undo window; locking the session is the boundary where that
        // window closes, so deleted secrets must not sit on disk past the
        // lock. secure_delete=ON zeroes the purged pages.
        if (m_storage)
            m_storage->purgeTrash(QDateTime::currentMSecsSinceEpoch());
        return;
    }
    // Unlock: resume unless the user paused capture manually. Also reached
    // when pause-on-lock is off (m_lockPause never set), where it is a no-op.
    if (m_lockPause)
        setCapturePaused(false, true);
}

void ApplicationContext::watchSessionLock()
{
    // The lock signal is always watched: the capture pause follows the live
    // pause-on-lock setting (checked at event time), while the on-lock trash
    // purge is unconditional. KDE's screen locker (and the freedesktop
    // interface generally) announces lock state on the session bus; a missing
    // service simply means no lock awareness and the connect does nothing.
    if (!m_sessionLockWatched) {
        QDBusConnection bus = QDBusConnection::sessionBus();
        if (bus.isConnected()) {
            bus.connect(QStringLiteral("org.freedesktop.ScreenSaver"),
                        QStringLiteral("/ScreenSaver"),
                        QStringLiteral("org.freedesktop.ScreenSaver"),
                        QStringLiteral("ActiveChanged"),
                        this, SLOT(onSessionLockChanged(bool)));
            m_sessionLockWatched = true;
        }
    }
    // Follows the live toggle: disabling pause-on-lock while the session is
    // locked resumes capture immediately (the purge already ran at lock
    // time). Idempotent: safe to call on every SettingsManager::changed.
    if ((!m_settings || !m_settings->pauseOnLock()) && m_lockPause && !m_manualPause)
        setCapturePaused(false, true);
}

int ApplicationContext::benchmark(int entryCount, const QString &baselinePath, bool recordBaseline)
{
    QElapsedTimer timer;
    // 1M is the ceiling the keyset-depth proof is meant to cover; the run is
    // long there on purpose (a scale proof, not an everyday check).
    const int total = qBound(1, entryCount > 0 ? entryCount : 50000, 1'000'000);
    qInfo("egoboard benchmark: %d entries, database %s", total, qPrintable(m_storage->databasePath()));

    bool failed = false;
    QVector<BenchStage> stages;
    // Every stage keeps all its samples and is gated on p95, so one fast run
    // cannot hide a slow one.
    const auto record = [&failed, &stages](const QString &label, const QVector<qint64> &samples,
                                          qint64 budgetMs) {
        stages.append(BenchStage{label, samples, budgetMs});
        const qint64 p50 = benchPercentile(samples, 0.50);
        const qint64 p95 = benchPercentile(samples, 0.95);
        const bool ok = p95 <= budgetMs;
        failed = failed || !ok;
        qInfo("  %-46s p50 %6lld ms  p95 %6lld ms  (budget %6lld ms, n=%lld)  %s",
              qPrintable(label), p50, p95, budgetMs, qint64(samples.size()),
              ok ? "ok" : "OVER BUDGET");
    };

    // Query stages are cheap and repeatable, so they get a real distribution;
    // fixture stages that mutate the scratch database run once.

    // --- bulk insertion ------------------------------------------------------
    // Inserted in fixed chunks so the stage yields a distribution: later chunks
    // carry the bigger B-tree and FTS indexes, which is exactly the cost a
    // growing history pays. Each chunk is one transaction, as a bulk import is.
    constexpr int kBulkChunks = 5;
    QVector<qint64> insertSamples;
    insertSamples.reserve(kBulkChunks);
    int inserted = 0;
    for (int chunk = 0; chunk < kBulkChunks && inserted < total; ++chunk) {
        const int chunkStart = inserted;
        const int chunkEnd = chunk + 1 == kBulkChunks ? total : (chunk + 1) * total / kBulkChunks;
        timer.start();
        m_storage->beginBulk();
        for (int i = chunkStart; i < chunkEnd; ++i) {
            ClipboardRecord record;
            record.type = ContentType::Text;
            record.textData =
                QStringLiteral("benchmark entry %1 — searchable words: postgres error index")
                    .arg(i);
            record.preview = record.textData.left(120);
            record.sizeBytes = record.textData.size();
            record.timestamp = 1700000000000LL + i;
            record.sourceApp = (i % 7 == 0) ? QStringLiteral("kate") : QStringLiteral("firefox");
            record.hash = QCryptographicHash::hash(record.textData.toUtf8(),
                                                  QCryptographicHash::Sha256)
                              .toHex();
            m_storage->insertOrUpdate(record);
        }
        m_storage->endBulk(true);
        insertSamples.append(timer.elapsed());
        inserted = chunkEnd;
    }
    if (m_storage->stats().entryCount != total) {
        qCritical("benchmark: expected %d rows, got %lld", total,
                  m_storage->stats().entryCount);
        return 1;
    }
    record(QStringLiteral("insert %1 (bulk, %2 chunks)").arg(total).arg(kBulkChunks),
           insertSamples, qMax<qint64>(2000, total / kBulkChunks)); // 1 ms/entry allowance

    // Query stages are cheap and repeatable: nine runs each, gated on p95.
    constexpr int kQueryRuns = 9;

    // --- first page of the list ---------------------------------------------
    QVector<qint64> pageSamples;
    pageSamples.reserve(kQueryRuns);
    qsizetype pageRows = 0;
    bool hasMore = false;
    for (int run = 0; run < kQueryRuns; ++run) {
        timer.restart();
        const auto page = m_storage->fetchPage(FilterSpec{}, {}, 200, &hasMore);
        pageSamples.append(timer.elapsed());
        pageRows = page.size();
    }
    record(QStringLiteral("page 1 (200 rows)"), pageSamples, 100);
    if (pageRows != 200 || !hasMore) {
        qCritical("benchmark: page 1 returned %lld rows (hasMore=%d)", qint64(pageRows), hasMore);
        return 1;
    }

    // --- deep paging through the keyset cursor -------------------------------
    QVector<qint64> pagingSamples;
    pagingSamples.reserve(kQueryRuns);
    int walked = 0;
    for (int run = 0; run < kQueryRuns; ++run) {
        timer.restart();
        PageCursor cursor;
        walked = 0;
        for (int i = 0; i < 50; ++i) {
            bool more = false;
            const auto p = m_storage->fetchPage(FilterSpec{}, cursor, 200, &more);
            if (p.isEmpty())
                break;
            walked += p.size();
            cursor = PageCursor{true, p.last().timestamp, p.last().id, p.last().useCount};
            if (!more)
                break;
        }
        pagingSamples.append(timer.elapsed());
    }
    record(QStringLiteral("paging %1 rows").arg(walked), pagingSamples, 500);
    if (walked < qMin(total, 10000)) {
        qCritical("benchmark: deep paging stopped early after %d rows", walked);
        return 1;
    }

    // --- keyset depth invariance (O(1) paging proof) -------------------------
    // A keyset page must cost the same at the bottom of the history as at the
    // top: that is the claim behind "instant at 500k+ entries". The cursor is
    // walked to each depth untimed, then one page is fetched from it so a page
    // whose cost grows with the row number shows up as a latency that grows
    // with depth. Microseconds are kept for the ratio gate because a single
    // page sits below the millisecond timer's resolution.
    const auto cursorAtDepth = [this](int depth, PageCursor *out) {
        PageCursor walk;
        int seen = 0;
        while (seen < depth) {
            bool more = false;
            const auto page = m_storage->fetchPage(FilterSpec{}, walk, 200, &more);
            if (page.isEmpty() || !more)
                return false;
            seen += int(page.size());
            walk = PageCursor{true, page.last().timestamp, page.last().id, page.last().useCount};
        }
        *out = walk;
        return true;
    };
    struct KeysetDepthSample {
        int depth = 0;
        QVector<qint64> samplesUs;
    };
    // Top page, middle and the last page that still has a full page behind it.
    const int keysetDepths[] = {200, total / 2, qMax(200, total - 200)};
    QVector<KeysetDepthSample> keysetSamples;
    keysetSamples.reserve(3);
    for (const int depth : keysetDepths) {
        PageCursor cursor;
        if (!cursorAtDepth(depth, &cursor)) {
            qCritical("benchmark: cannot park a keyset cursor at row %d", depth);
            return 1;
        }
        KeysetDepthSample entry;
        entry.depth = depth;
        entry.samplesUs.reserve(kKeysetDepthRuns);
        for (int run = 0; run < kKeysetDepthRuns; ++run) {
            QElapsedTimer fetchTimer;
            fetchTimer.start();
            const auto page = m_storage->fetchPage(FilterSpec{}, cursor, 200, nullptr);
            entry.samplesUs.append(fetchTimer.nsecsElapsed() / 1000);
            if (page.isEmpty()) {
                qCritical("benchmark: keyset page at row %d returned no rows", depth);
                return 1;
            }
        }
        keysetSamples.append(entry);
    }
    const auto microsecondsToMilliseconds = [](qint64 us) { return (us + 999) / 1000; };
    QVector<qint64> keysetMilliseconds;
    for (const KeysetDepthSample &entry : keysetSamples) {
        keysetMilliseconds.clear();
        keysetMilliseconds.reserve(entry.samplesUs.size());
        for (const qint64 us : entry.samplesUs)
            keysetMilliseconds.append(microsecondsToMilliseconds(us));
        record(QStringLiteral("keyset page @ row %1").arg(entry.depth), keysetMilliseconds,
               kKeysetPageBudgetMs);
    }
    const qint64 shallowP95Us = benchPercentile(keysetSamples.first().samplesUs, 0.95);
    const qint64 deepestP95Us = benchPercentile(keysetSamples.last().samplesUs, 0.95);
    const qint64 keysetLimitUs =
        qMax(qint64(kKeysetDepthFactor * double(shallowP95Us)),
             shallowP95Us + kKeysetDepthSlackUs);
    const bool keysetFlat = deepestP95Us <= keysetLimitUs;
    failed = failed || !keysetFlat;
    qInfo("  %-46s p95 %6lld us  (row %d: %lld us -> limit %lld us)  %s",
          "keyset depth invariance (deepest page)", qint64(deepestP95Us),
          keysetSamples.last().depth, qint64(shallowP95Us), keysetLimitUs,
          keysetFlat ? "ok" : "GROWS WITH DEPTH");

    // --- VACUUM must not stall the GUI connection ----------------------------
    // VACUUM runs on VacuumWorker's own thread and connection, so the GUI
    // connection can keep serving pages while it compacts. The stage records
    // the worst page the user would have waited for; a maintenance pass that
    // held the write lock for its whole run would show up here.
    bool vacuumDone = false;
    bool vacuumOk = false;
    const QMetaObject::Connection vacuumConnection =
        connect(this, &ApplicationContext::vacuumFinished, this,
                [&vacuumDone, &vacuumOk](bool ok, qint64) {
                    vacuumDone = true;
                    vacuumOk = ok;
                });
    QElapsedTimer vacuumTimer;
    vacuumTimer.start();
    qint64 worstPageUs = 0;
    int pagesDuringVacuum = 0;
    vacuumNow();
    while (!vacuumDone && vacuumTimer.elapsed() < kVacuumProofTimeoutMs) {
        QElapsedTimer pageTimer;
        pageTimer.start();
        const auto page = m_storage->fetchPage(FilterSpec{}, {}, 200, nullptr);
        worstPageUs = qMax(worstPageUs, pageTimer.nsecsElapsed() / 1000);
        if (page.isEmpty()) {
            qCritical("benchmark: paging failed while VACUUM ran");
            break;
        }
        ++pagesDuringVacuum;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        QThread::msleep(2); // leave the write lock to the worker most of the time
    }
    disconnect(vacuumConnection);
    QVector<qint64> vacuumSamples{microsecondsToMilliseconds(worstPageUs)};
    record(QStringLiteral("page during VACUUM (worst)"), vacuumSamples, kVacuumStallBudgetMs);
    const qint64 rowsAfterVacuum = m_storage->stats().entryCount;
    qInfo("  %-46s %d pages served in %lld ms", "VACUUM ran off the GUI thread",
          pagesDuringVacuum, qint64(vacuumTimer.elapsed()));
    if (!vacuumDone || !vacuumOk || pagesDuringVacuum == 0 || rowsAfterVacuum != total) {
        qCritical("benchmark: VACUUM proof failed (finished=%d ok=%d pages=%d rows=%lld)",
                  vacuumDone, vacuumOk, pagesDuringVacuum, rowsAfterVacuum);
        return 1;
    }

    // --- MostUsed sort (indexed) ---------------------------------------------
    QVector<qint64> mostUsedSamples;
    mostUsedSamples.reserve(kQueryRuns);
    qsizetype mostUsedRows = 0;
    for (int run = 0; run < kQueryRuns; ++run) {
        timer.restart();
        FilterSpec mostUsed;
        mostUsed.sortMode = FilterSpec::SortMode::MostUsed;
        const auto mostUsedPage = m_storage->fetchPage(mostUsed, {}, 200, nullptr);
        mostUsedSamples.append(timer.elapsed());
        mostUsedRows = mostUsedPage.size();
    }
    record(QStringLiteral("most-used page"), mostUsedSamples, 100);
    if (mostUsedRows != 200) {
        qCritical("benchmark: most-used page returned %lld rows", qint64(mostUsedRows));
        return 1;
    }

    // --- FTS query ------------------------------------------------------------
    QVector<qint64> ftsSamples;
    ftsSamples.reserve(kQueryRuns);
    qsizetype ftsHits = 0;
    for (int run = 0; run < kQueryRuns; ++run) {
        timer.restart();
        FilterSpec search;
        search.searchText = QStringLiteral("postgres error");
        const auto hits = m_storage->fetchPage(search, {}, 200, nullptr);
        ftsSamples.append(timer.elapsed());
        ftsHits = hits.size();
    }
    // FTS cost follows the corpus size, so the budget scales with the entry
    // count instead of pinning the 100k tuning point (500 ms at 100k).
    record(QStringLiteral("FTS query"), ftsSamples,
           qMax<qint64>(500, qint64(500) * total / 100000));
    if (ftsHits == 0) {
        qCritical("benchmark: FTS query returned no hits");
        return 1;
    }

    QSqlDatabase db = m_storage->database();
    QSqlQuery seedTag(db);
    if (!seedTag.exec(QStringLiteral("INSERT OR IGNORE INTO tags (name) VALUES ('bench-export-tag')"))) {
        qCritical("benchmark: cannot create export tag fixture: %s",
                  qPrintable(seedTag.lastError().text()));
        return 1;
    }
    QSqlQuery tagIdQuery(db);
    if (!tagIdQuery.exec(QStringLiteral("SELECT id FROM tags WHERE name = 'bench-export-tag'"))
        || !tagIdQuery.next()) {
        qCritical("benchmark: cannot read export tag fixture id");
        return 1;
    }
    const qint64 exportTagId = tagIdQuery.value(0).toLongLong();
    QSqlQuery taggedEntries(db);
    if (!taggedEntries.exec(QStringLiteral("SELECT id FROM entries ORDER BY id LIMIT 10"))) {
        qCritical("benchmark: cannot read export tag fixture entries: %s",
                  qPrintable(taggedEntries.lastError().text()));
        return 1;
    }
    QSqlQuery linkExportTag(db);
    linkExportTag.prepare(QStringLiteral(
        "INSERT OR IGNORE INTO entry_tags (entry_id, tag_id) VALUES (?, ?)"));
    int taggedEntryCount = 0;
    while (taggedEntries.next()) {
        linkExportTag.bindValue(0, taggedEntries.value(0).toLongLong());
        linkExportTag.bindValue(1, exportTagId);
        if (!linkExportTag.exec()) {
            qCritical("benchmark: cannot link export tag fixture: %s",
                      qPrintable(linkExportTag.lastError().text()));
            return 1;
        }
        ++taggedEntryCount;
    }

    // --- export ---------------------------------------------------------------
    // Keep scratch exports inside the owner-only database directory instead
    // of fixed shared-/tmp names a local attacker could pre-symlink.
    const QString exportPath =
        QDir(QFileInfo(m_storage->databasePath()).absolutePath())
            .filePath(QStringLiteral("egoboard-bench-export.json"));
    ExportImportManager::ExportRequest request;
    request.path = exportPath;
    request.scope = ExportImportManager::Scope::Everything;
    // Export rewrites the same file, so it can be sampled a few times too.
    constexpr int kHeavyRuns = 3;
    QVector<qint64> exportSamples;
    exportSamples.reserve(kHeavyRuns);
    QString error;
    bool exported = false;
    for (int run = 0; run < kHeavyRuns; ++run) {
        timer.restart();
        exported = m_io->exportToFile(request, &error);
        exportSamples.append(timer.elapsed());
        if (!exported)
            break;
    }
    record(QStringLiteral("export (JSON)"), exportSamples, qMax<qint64>(5000, total / 5));
    bool exportTagsValid = false;
    QFile exportedFile(exportPath);
    if (exported && exportedFile.open(QIODevice::ReadOnly)) {
        const QJsonDocument document = QJsonDocument::fromJson(exportedFile.readAll());
        if (document.isObject()) {
            for (const QJsonValue &entryValue :
                 document.object().value(QStringLiteral("entries")).toArray()) {
                const QJsonArray tags = entryValue.toObject().value(QStringLiteral("tags")).toArray();
                if (tags.contains(QStringLiteral("bench-export-tag"))) {
                    exportTagsValid = true;
                    break;
                }
            }
        }
    }
    QFile::remove(exportPath);
    if (!exported || !exportTagsValid || taggedEntryCount != 10) {
        qCritical("benchmark: export or batched tag metadata failed: %s",
                  exported ? "tag fixture missing" : qPrintable(error));
        return 1;
    }

    // --- group-tree rebuild (10k nodes, reverse hierarchy order) ------------
    // Names sort parent-before-child, forcing the old fixed-point builder to
    // rescan the remaining descendants once per level.
    static constexpr int kGroupBranches = 20;
    static constexpr int kGroupLevels = 500;
    static constexpr int kGroupCount = 1 + kGroupBranches * kGroupLevels;
    if (!db.transaction()) {
        qCritical("benchmark: cannot begin group-tree fixture transaction: %s",
                  qPrintable(db.lastError().text()));
        return 1;
    }
    QSqlQuery insertGroup(db);
    insertGroup.prepare(QStringLiteral(
        "INSERT INTO groups (parent_id, name, color, icon) VALUES (:parent, :name, '', '')"));
    insertGroup.bindValue(QStringLiteral(":parent"), QVariant());
    insertGroup.bindValue(QStringLiteral(":name"), QStringLiteral("bench-group-root"));
    if (!insertGroup.exec()) {
        db.rollback();
        qCritical("benchmark: group-tree root insert failed: %s",
                  qPrintable(insertGroup.lastError().text()));
        return 1;
    }
    const qint64 rootGroupId = insertGroup.lastInsertId().toLongLong();
    QVector<qint64> parentIds(kGroupBranches, rootGroupId);
    bool groupsInserted = true;
    for (int level = 0; level < kGroupLevels && groupsInserted; ++level) {
        QVector<qint64> currentIds;
        currentIds.reserve(kGroupBranches);
        for (int branch = 0; branch < kGroupBranches; ++branch) {
            insertGroup.bindValue(QStringLiteral(":parent"),
                                  parentIds.at(branch) == 0
                                      ? QVariant()
                                      : QVariant(parentIds.at(branch)));
            insertGroup.bindValue(QStringLiteral(":name"),
                                  QStringLiteral("bench-group-%1-%2")
                                      .arg(level + 1, 4, 10, QLatin1Char('0'))
                                      .arg(branch, 2, 10, QLatin1Char('0')));
            if (!insertGroup.exec()) {
                qCritical("benchmark: group-tree fixture insert failed: %s",
                          qPrintable(insertGroup.lastError().text()));
                groupsInserted = false;
                break;
            }
            currentIds.append(insertGroup.lastInsertId().toLongLong());
        }
        parentIds = currentIds;
    }
    if (!groupsInserted || !db.commit()) {
        db.rollback();
        return 1;
    }
    static constexpr int kGroupFixtureEntries = 1000;
    QSqlQuery entryIds(db);
    if (!entryIds.exec(QStringLiteral("SELECT id FROM entries ORDER BY id LIMIT %1")
                           .arg(kGroupFixtureEntries))) {
        qCritical("benchmark: cannot load group-entry fixture ids: %s",
                  qPrintable(entryIds.lastError().text()));
        return 1;
    }
    QSqlQuery insertMembership(db);
    insertMembership.prepare(QStringLiteral(
        "INSERT OR IGNORE INTO entry_groups (entry_id, group_id) VALUES (?, ?)"));
    int groupFixtureEntries = 0;
    while (groupFixtureEntries < kGroupFixtureEntries && entryIds.next()) {
        const qint64 entryId = entryIds.value(0).toLongLong();
        const qint64 leafGroupId = parentIds.at(groupFixtureEntries % kGroupBranches);
        for (const qint64 groupId : {rootGroupId, leafGroupId}) {
            insertMembership.bindValue(0, entryId);
            insertMembership.bindValue(1, groupId);
            if (!insertMembership.exec()) {
                qCritical("benchmark: group-entry fixture insert failed: %s",
                          qPrintable(insertMembership.lastError().text()));
                return 1;
            }
        }
        ++groupFixtureEntries;
    }

        QVector<qint64> groupTreeSamples;
    QVector<qint64> groupDragSamples;
    groupTreeSamples.reserve(kQueryRuns);
    groupDragSamples.reserve(kQueryRuns);
    bool groupTreeValid = true;
    bool groupDragMimeValid = false;
    int visitedGroups = 0;
    for (int run = 0; run < kQueryRuns; ++run) {
        timer.restart();
        GroupTreeModel model(m_bookmarks);
        groupTreeSamples.append(timer.elapsed());
        groupTreeValid = model.rowCount() == 1;
        const QModelIndex root = model.index(0, 0);
        groupTreeValid = groupTreeValid && model.rowCount(root) == kGroupBranches;
        visitedGroups = 1;
        for (int branch = 0; branch < kGroupBranches; ++branch) {
            QModelIndex node = model.index(branch, 0, root);
            QModelIndex previous = root;
            int depth = 0;
            for (; depth < kGroupLevels && node.isValid(); ++depth) {
                ++visitedGroups;
                if (previous.isValid() && model.parent(node) != previous)
                    groupTreeValid = false;
                if (depth + 1 < kGroupLevels && model.rowCount(node) != 1)
                    groupTreeValid = false;
                previous = node;
                node = model.index(0, 0, node);
            }
            if (depth != kGroupLevels || node.isValid())
                groupTreeValid = false;
        }

        QModelIndexList dragIndexes;
        dragIndexes.reserve(1024);
        for (int branch = 0; branch < kGroupBranches && dragIndexes.size() < 1024; ++branch) {
            QModelIndex node = model.index(branch, 0);
            while (node.isValid() && dragIndexes.size() < 1024) {
                dragIndexes.append(node);
                node = model.index(0, 0, node);
            }
        }
        timer.restart();
        std::unique_ptr<QMimeData> dragMime(model.mimeData(dragIndexes));
        groupDragSamples.append(timer.elapsed());
        groupDragMimeValid = dragMime
            && dragMime->hasFormat(QStringLiteral("application/x-egoboard-group-ids"));
    }
    const QString groupExportPath =
        QDir(QFileInfo(m_storage->databasePath()).absolutePath())
            .filePath(QStringLiteral("egoboard-bench-groups.json"));
    ExportImportManager::ExportRequest groupExport;
    groupExport.scope = ExportImportManager::Scope::GroupSubtree;
    groupExport.groupId = rootGroupId;
    groupExport.path = groupExportPath;
    QString groupExportError;
    QVector<qint64> groupExportSamples;
    groupExportSamples.reserve(kHeavyRuns);
    bool groupExported = false;
    for (int run = 0; run < kHeavyRuns; ++run) {
        timer.restart();
        groupExported = m_io->exportToFile(groupExport, &groupExportError);
        groupExportSamples.append(timer.elapsed());
        if (!groupExported)
            break;
    }
    bool groupExportValid = false;
    QVector<qint64> groupImportSamples;
    bool groupImportValid = false;
    QFile groupExportFile(groupExportPath);
    if (groupExported && groupExportFile.open(QIODevice::ReadOnly)) {
        const QJsonDocument document = QJsonDocument::fromJson(groupExportFile.readAll());
        bool groupTagFound = false;
        if (document.isObject()) {
            for (const QJsonValue &entryValue :
                 document.object().value(QStringLiteral("entries")).toArray()) {
                if (entryValue.toObject().value(QStringLiteral("tags")).toArray().contains(
                        QStringLiteral("bench-export-tag"))) {
                    groupTagFound = true;
                    break;
                }
            }
        }
        if (document.isObject()
            && document.object().value(QStringLiteral("entries")).toArray().size()
                   == groupFixtureEntries
            && document.object().value(QStringLiteral("memberships")).toArray().size()
                   == groupFixtureEntries * 2
            && document.object().value(QStringLiteral("groups")).toArray().size()
                   == kGroupCount
            && groupTagFound) {
            QJsonObject fixture = document.object();
            const QJsonArray groups = fixture.value(QStringLiteral("groups")).toArray();
            QJsonArray childFirstGroups;
            for (qsizetype i = groups.size(); i > 0; --i)
                childFirstGroups.append(groups.at(i - 1));
            fixture.insert(QStringLiteral("groups"), childFirstGroups);
            groupExportFile.close();
            QFile reorderedExport(groupExportPath);
            if (reorderedExport.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                const QByteArray payload = QJsonDocument(fixture).toJson(QJsonDocument::Compact);
                groupExportValid = reorderedExport.write(payload) == payload.size();
            }
        }
    }
    if (groupExportValid) {
        timer.restart();
        const ExportImportManager::ImportResult imported =
            m_io->importFromFile(groupExportPath, ExportImportManager::ImportMode::Merge);
        groupImportSamples.append(timer.elapsed());
        groupImportValid = imported.ok && imported.groupsImported == 0;
    }
    QFile::remove(groupExportPath);
    record(QStringLiteral("group tree rebuild (10k)"), groupTreeSamples, 1000);
    record(QStringLiteral("group drag MIME (1k)"), groupDragSamples, 100);
    record(QStringLiteral("group subtree export (10k)"), groupExportSamples, 2000);
    record(QStringLiteral("group import path match (10k, child-first)"), groupImportSamples, 10000);
    QSqlQuery clearGroups(db);
    if (!clearGroups.exec(QStringLiteral("DELETE FROM groups"))) {
        qCritical("benchmark: group-tree fixture cleanup failed: %s",
                  qPrintable(clearGroups.lastError().text()));
        return 1;
    }
    if (!groupTreeValid || visitedGroups != kGroupCount) {
        qCritical("benchmark: group tree has %d of %d expected nodes",
                  visitedGroups, kGroupCount);
        return 1;
    }
    if (!groupDragMimeValid) {
        qCritical("benchmark: group drag MIME payload was not created");
        return 1;
    }
    if (!groupExportValid) {
        qCritical("benchmark: group subtree export failed: %s",
                  groupExported ? "unexpected exported entry count" : qPrintable(groupExportError));
        return 1;
    }
    if (!groupImportValid) {
        qCritical("benchmark: group import path matching failed");
        return 1;
    }

    // --- fail-on-regression policy -------------------------------------------
    // The recorded baseline (bench/baseline-<entries>.json) holds the p50/p95
    // each stage reached on the reference run. A stage fails the gate when its
    // p95 grows past baseline * kBenchRegressionFactor.
    const QString baselineFile =
        baselinePath.isEmpty() ? benchBaselineDefaultPath(total) : baselinePath;
    if (recordBaseline) {
        QJsonObject stageJson;
        for (const BenchStage &stage : stages) {
            QJsonObject entry;
            entry.insert(QStringLiteral("p50"), double(benchPercentile(stage.samplesMs, 0.50)));
            entry.insert(QStringLiteral("p95"), double(benchPercentile(stage.samplesMs, 0.95)));
            entry.insert(QStringLiteral("budgetMs"), double(stage.budgetMs));
            entry.insert(QStringLiteral("samples"), int(stage.samplesMs.size()));
            stageJson.insert(stage.label, entry);
        }
        QJsonObject root;
        root.insert(QStringLiteral("schema"), kBenchBaselineSchema);
        root.insert(QStringLiteral("entries"), total);
        root.insert(QStringLiteral("recorded"), QDate::currentDate().toString(Qt::ISODate));
        root.insert(QStringLiteral("regressionFactor"), kBenchRegressionFactor);
        root.insert(QStringLiteral("regressionSlackMs"), double(kBenchRegressionSlackMs));
        root.insert(QStringLiteral("stages"), stageJson);
        QDir().mkpath(QFileInfo(baselineFile).absolutePath());
        QFile out(baselineFile);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            qCritical("benchmark: cannot write baseline %s", qPrintable(baselineFile));
            return 1;
        }
        out.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
        out.close();
        qInfo("egoboard benchmark: baseline recorded at %s", qPrintable(baselineFile));
    } else if (!QFileInfo::exists(baselineFile)) {
        qInfo("egoboard benchmark: no baseline at %s "
              "(record one with --bench-record-baseline)",
              qPrintable(baselineFile));
    } else {
        QFile file(baselineFile);
        if (!file.open(QIODevice::ReadOnly)) {
            qCritical("benchmark: cannot read baseline %s", qPrintable(baselineFile));
            return 1;
        }
        constexpr qint64 kMaxBaselineBytes = 16 * 1024 * 1024;
        if (file.size() > kMaxBaselineBytes) {
            file.close();
            qCritical("benchmark: baseline %s is too large", qPrintable(baselineFile));
            return 1;
        }
        const QByteArray baselineRaw = file.read(kMaxBaselineBytes + 1);
        file.close();
        if (baselineRaw.size() > kMaxBaselineBytes) {
            qCritical("benchmark: baseline %s is too large", qPrintable(baselineFile));
            return 1;
        }
        const QJsonDocument document = QJsonDocument::fromJson(baselineRaw);
        const QJsonObject root = document.object();
        // A broken or foreign baseline must fail loudly, not silently disable
        // the regression gate.
        if (!document.isObject()
            || root.value(QStringLiteral("schema")).toInt() != kBenchBaselineSchema
            || root.value(QStringLiteral("entries")).toInt() != total) {
            qCritical("benchmark: baseline %s is not schema %d for %d entries",
                      qPrintable(baselineFile), kBenchBaselineSchema, total);
            return 1;
        }
        const QJsonObject stageBaseline = root.value(QStringLiteral("stages")).toObject();
        int compared = 0;
        for (const BenchStage &stage : stages) {
            const QJsonObject entry = stageBaseline.value(stage.label).toObject();
            if (entry.isEmpty())
                continue; // stage added after the baseline was recorded
            const double p95Raw = entry.value(QStringLiteral("p95")).toDouble(0.0);
            const qint64 baselineP95 = std::isfinite(p95Raw)
                ? qint64(qBound(0.0, p95Raw, 9.0e15))
                : 0;
            const qint64 limit =
                qMax(kBenchRegressionFloorMs,
                     qMax(qint64(std::ceil(double(baselineP95) * kBenchRegressionFactor)),
                          baselineP95 + kBenchRegressionSlackMs));
            const qint64 p95 = benchPercentile(stage.samplesMs, 0.95);
            const bool ok = p95 <= limit;
            failed = failed || !ok;
            ++compared;
            qInfo("  %-46s p95 %6lld ms  (baseline %lld ms -> limit %lld ms)  %s",
                  qPrintable(stage.label), p95, baselineP95, limit,
                  ok ? "ok" : "REGRESSION");
        }
        qInfo("egoboard benchmark: compared %d stages against %s (factor %.2f)", compared,
              qPrintable(baselineFile), kBenchRegressionFactor);
    }

    if (failed) {
        qCritical("egoboard benchmark: OVER BUDGET OR REGRESSION");
        return 1;
    }
    qInfo("egoboard benchmark: OK");
    return 0;
}

int ApplicationContext::smokeTest()
{
    // --smoke: headless end-to-end verification of the core wiring.
    qint64 id1 = 0, id2 = 0;
    {
        ClipboardRecord record;
        record.type = ContentType::Text;
        record.textData = QStringLiteral("smoke hello");
        record.preview = QStringLiteral("smoke hello");
        record.hash = QByteArrayLiteral("aaaa1111");
        record.timestamp = QDateTime::currentMSecsSinceEpoch();
        record.sourceApp = QStringLiteral("smoke-app");
        id1 = m_storage->insertOrUpdate(record);
    }
    {
        ClipboardRecord duplicate;
        duplicate.type = ContentType::Text;
        duplicate.textData = QStringLiteral("smoke hello");
        duplicate.hash = QByteArrayLiteral("aaaa1111");
        duplicate.timestamp = QDateTime::currentMSecsSinceEpoch() + 1000;
        bool updated = false;
        id2 = m_storage->insertOrUpdate(duplicate, &updated);
    }
    if (id1 == 0 || id2 != id1) {
        qCritical("smoke: dedup failed (%lld vs %lld)", id1, id2);
        return 1;
    }
    const auto stats = m_storage->stats();
    if (stats.entryCount != 1) {
        qCritical("smoke: expected 1 entry, got %lld", stats.entryCount);
        return 1;
    }

    const qint64 group = m_bookmarks->createGroup(QStringLiteral("Smoke"), 0, QStringLiteral("#ff0000"),
                                                  QStringLiteral("starred"));
    if (group == 0 || !m_bookmarks->assignEntry(id1, group)) {
        qCritical("smoke: group/assign failed");
        return 1;
    }

    FilterSpec filter;
    filter.searchText = QStringLiteral("smoke");
    const auto page = m_storage->fetchPage(filter, {}, 10);
    if (page.size() != 1 || page.first().id != id1) {
        qCritical("smoke: filtered fetch failed");
        return 1;
    }

    const QString exportPath =
        QDir(QFileInfo(m_storage->databasePath()).absolutePath())
            .filePath(QStringLiteral("egoboard-smoke-export.json"));
    ExportImportManager::ExportRequest request;
    request.scope = ExportImportManager::Scope::Everything;
    request.path = exportPath;
    QString error;
    if (!m_io->exportToFile(request, &error)) {
        qCritical("smoke: export failed: %s", qPrintable(error));
        return 1;
    }
    if (!m_storage->clearHistory(true)) {
        qCritical("smoke: clear failed");
        return 1;
    }
    const auto result = m_io->importFromFile(exportPath, ExportImportManager::ImportMode::Merge);
    if (!result.ok || result.entriesImported != 1) {
        qCritical("smoke: import failed: %s", qPrintable(result.error));
        return 1;
    }
    if (m_storage->stats().entryCount != 1) {
        qCritical("smoke: entry count after import wrong");
        return 1;
    }

    // Phase 3 smoke: TransformEngine + SnippetManager
    {
        auto r = TransformEngine::apply(TransformEngine::TransformId::Uppercase, QStringLiteral("hello"));
        if (!r.ok || r.output != QLatin1String("HELLO")) {
            qCritical("smoke: TransformEngine uppercase failed");
            return 1;
        }
        auto r2 = TransformEngine::apply(TransformEngine::TransformId::JsonPretty, QStringLiteral("{\"a\":1}"));
        if (!r2.ok || !r2.output.contains(QLatin1String("\"a\""))) {
            qCritical("smoke: TransformEngine json-pretty failed: %s", qPrintable(r2.error));
            return 1;
        }
        auto chain = TransformEngine::applyChain(QStringLiteral("  hello world  "),
            {TransformEngine::TransformId::Trim, TransformEngine::TransformId::Uppercase});
        if (!chain.ok || chain.output != QLatin1String("HELLO WORLD")) {
            qCritical("smoke: TransformEngine chain failed");
            return 1;
        }
    }
    {
        const qint64 sid = m_snippets->createSnippet(QStringLiteral("Smoke Snippet"), QStringLiteral("hi {{clipboard}} [{{date}}]"), {});
        if (sid == 0) {
            qCritical("smoke: createSnippet failed");
            return 1;
        }
        const QString expanded = m_snippets->expandSnippet(sid, QStringLiteral("world"));
        if (!expanded.startsWith(QLatin1String("hi world ["))) {
            qCritical("smoke: snippet expand failed: %s", qPrintable(expanded));
            return 1;
        }
        if (!m_snippets->deleteSnippet(sid)) {
            qCritical("smoke: deleteSnippet failed");
            return 1;
        }
    }

    // Phase 4 smoke: LayerShellHelper (headless-safe, no window needed)
    {
        const QString plat = LayerShellHelper::platformName();
        const bool wl = LayerShellHelper::isWayland();
        const bool avail = LayerShellHelper::isAvailable();
        // On offscreen (CI) expect !wayland && !available; on wayland
        // expect available when LayerShellQt was linked. Either way must not crash.
        if (plat.isEmpty()) {
            qCritical("smoke: LayerShellHelper plat empty");
            return 1;
        }
        if (wl && !avail) {
#ifdef EGOBOARD_HAVE_LAYERSHELLQT
            qCritical("smoke: on wayland but LayerShellQt reports unavailable");
            return 1;
#endif
        }
        if (!wl && avail) {
            qCritical("smoke: LayerShellHelper claims available off wayland (%s)", qPrintable(plat));
            return 1;
        }
        const QString diag = LayerShellHelper::diagnostics();
        if (diag.isEmpty() || !diag.contains(plat, Qt::CaseInsensitive)) {
            qCritical("smoke: LayerShellHelper diagnostics malformed");
            return 1;
        }
        if (diag.contains(QStringLiteral("LayerShellQt")) && wl) {
            // ok — built with LayerShellQt
        }
    }

    // Phase 4B smoke: wlr-data-control (headless-safe, offscreen inactive)
    {
        const QString plat = WlrDataControlHelper::platformName();
        const bool supported = WlrDataControlHelper::isSupported();
        if (plat.isEmpty()) { qCritical("smoke: WlrDataControl plat empty"); return 1; }
        WlrDataControlHelper tmpHelper(m_settings, m_tracker.get());
        const QString diag = tmpHelper.diagnostics();
        if (diag.isEmpty() || !diag.contains(plat, Qt::CaseInsensitive)) {
            qCritical("smoke: WlrDataControl diagnostics malformed: %s", qPrintable(diag));
            return 1;
        }
        if (plat == QLatin1String("offscreen")) {
            if (supported) { qCritical("smoke: wlr-data-control should not be supported on offscreen"); return 1; }
            if (tmpHelper.isActive()) { qCritical("smoke: wlr-data-control unexpectedly active on offscreen"); return 1; }
        }
    }

    // Track E smoke: SQLCipher opt-in (graceful when not built)
    {
        EncryptionManager enc;
        const QString status = enc.walletStatusText();
        if (status.isEmpty()) { qCritical("smoke: EncryptionManager status empty"); return 1; }
        // Storage probes must not crash even without SQLCipher
        const bool avail = m_storage->isSqlCipherAvailable();
        const QString ver = m_storage->cipherVersion();
#ifdef EGOBOARD_HAVE_SQLCIPHER
        Q_UNUSED(avail); Q_UNUSED(ver);
#else
        if (avail || !ver.isEmpty()) { qCritical("smoke: SQLCipher claimed available without build flag"); return 1; }
#endif
        if (!m_storage->verifyEncryptionKey()) {
            // empty DB with no key should still verify as file is plaintext
        }
        const QString gen = EncryptionManager::generateKey();
        if (gen.isEmpty() || gen.size() < 16) { qCritical("smoke: generateKey failed"); return 1; }
    }

    qInfo("egoboard smoke test: OK");
    return 0;
}
