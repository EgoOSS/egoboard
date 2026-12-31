#pragma once

#include "CaptureGate.h"
#include "ClipboardRecord.h"
#include "TrayCycle.h"
#include "TextAppearance.h"
#include "ui/DesignTokens.h"

#include <QObject>
#include <QThread>

#include <memory>

class AutoPaster;
class BookmarkManager;
class ClipboardWatcher;
class EgoboardDbusAdaptor;
class ExpireScheduler;
class ExportImportManager;
class HotkeyManager;
class IActiveWindowTracker;
class MainWindow;
class QuickPasteMenu;
class QMenu;
class QTimer;
class PortalPaster;
class ScreencastWatcher;
class ScriptActionManager;
class SettingsManager;
class SnippetManager;
class StorageManager;
class SystemThemeWatcher;
class TrayController;
class EncryptionManager;
class VacuumWorker;
class WlrDataControlHelper;
class BackupService;
class OcrWorker;

// Composition root: owns every subsystem and wires the signal/slot graph.
// fullGui == false gives a headless configuration (storage/bookmarks/io only)
// used by the --smoke self-check.
class ApplicationContext : public QObject {
    Q_OBJECT
public:
    explicit ApplicationContext(const QString &databasePath, bool fullGui = true,
                                QObject *parent = nullptr);
    ~ApplicationContext() override;

    void start();
    int smokeTest();
    // Synthetic scale check (--bench): bulk-loads entries into a scratch
    // database and reports p50/p95 page/FTS/insert/export timings against
    // budgets. With a baseline it also fails on a p95 regression;
    // `recordBaseline` writes this run's numbers to `baselinePath` (an empty
    // path means bench/baseline-<entries>.json next to the sources).
    int benchmark(int entryCount, const QString &baselinePath = QString(),
                  bool recordBaseline = false);

    SettingsManager *settings() const { return m_settings; }
    StorageManager *storage() const { return m_storage; }
    BookmarkManager *bookmarks() const { return m_bookmarks; }
    ExportImportManager *io() const { return m_io; }
    SnippetManager *snippets() const { return m_snippets; }
    ScriptActionManager *scripts() const { return m_scripts; }
    WlrDataControlHelper *dataControl() const { return m_dataControl; }
    AutoPaster *autoPaster() const { return m_paster; }
    HotkeyManager *hotkeys() const { return m_hotkeys; }
    MainWindow *window() const { return m_window.get(); }
    QuickPasteMenu *quickPaste() const { return m_quickPaste; }
    BackupService *backupService() const { return m_backup; }

    enum class PasteVariant {
        Normal, // as stored (still honors "always paste as plain text")
        PlainText, // strip HTML formatting
        UpperCase,
        LowerCase,
        WithTimestamp, // prepend "[yyyy-MM-dd HH:mm] "
        ImageAsPngFile, // save the image to a temp PNG, paste as a file
    };

    void toggleMainWindow();
    void showMainWindow();
    void showQuickPaste();
    void pasteEntry(qint64 entryId, PasteVariant variant = PasteVariant::Normal,
                    bool keepWindowOpen = false);
    void deleteLastEntry(); // drop the newest capture (global hotkey)
    void vacuumNow();
    void setCapturePaused(bool paused, bool fromLock = false);
    bool isCapturePaused() const { return m_capturePaused; }

    // Expands a snippet with the current clipboard text and pastes it into the
    // active window (global snippet shortcut).
    void pasteSnippet(qint64 snippetId);

    // Wheel over the tray icon: puts the entry `steps` further into the recent
    // history on the clipboard (positive = older) and says which one it is.
    void cycleRecentClipboard(int steps);

    // Snippet shortcuts that could not be bound (invalid, reserved or shared
    // with another snippet) — shown in Settings rather than failing silently.
    QStringList snippetShortcutProblems() const { return m_snippetShortcutProblems; }

    // The one appearance entry path: installs the color scheme, icon theme,
    // text appearance, accent, corner radius and interface density the settings
    // hold into the running app (palette, icon search paths, UI font, restyle
    // of every open window). Startup, every settings change and Plasma's own
    // theme changes all go through here, so nothing else applies appearance.
    // force re-applies values that did not change, for when Plasma rewrote a
    // scheme file behind them.
    void applyAppearance(bool force = false);

signals:
    void vacuumFinished(bool ok, qint64 databaseSizeBytes);

protected:
    // Applies the configured window opacity to every top-level window as it is
    // shown, so no window needs to know about the setting.
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    // DBus ScreenSaver ActiveChanged: pause/resume capture while locked (per
    // the pause-on-lock setting), and purge the soft-delete trash when the
    // session locks — deleted entries carry full payloads, and a lock is the
    // natural boundary for "the undo window is over".
    void onSessionLockChanged(bool locked);

private:
    void onCaptured(const ClipboardRecord &record);
    // Opt-in portal paste follows the toggle without a restart: enabled (on
    // Wayland, portal present) opens the consented session, anything else
    // closes it and pastes keep the notification fallback.
    void syncPortalSession();
    // Re-registers the snippet hotkeys from the database and records the ones
    // that could not be bound.
    void bindSnippetShortcuts();
    void scheduleVacuumChecks();
    // One-shot background PRAGMA quick_check; notifies only when it fails.
    void scheduleIntegrityCheck();
    // Subscribes to the session's screen-lock signal for pause-on-lock.
    // Follows the live toggle: connecting/disconnecting on every
    // SettingsManager::changed, so enabling/disabling pause-on-lock takes
    // effect without a restart (P4-11).
    void watchSessionLock();
    // "Image -> PNG file" paste helper: writes the temp PNG and registers
    // it for delayed/destruction cleanup (P4-11: previously leaked in /tmp).
    ClipboardRecord imageAsPngFileRecord(const ClipboardRecord &image);
    void cleanupTempPngs();
    // The KWallet-held SQLCipher key for off-thread maintenance connections
    // (backup service, vacuum worker); empty when encryption is off.
    QString maintenanceEncryptionKey() const;
    // Window opacity: pushed to every top-level window that is already up.
    void applyWindowOpacityToOpenWindows();

    bool m_fullGui = true;

    SettingsManager *m_settings = nullptr;
    StorageManager *m_storage = nullptr;
    BookmarkManager *m_bookmarks = nullptr;
    ExportImportManager *m_io = nullptr;
    SnippetManager *m_snippets = nullptr;
    ScriptActionManager *m_scripts = nullptr;
    EgoboardDbusAdaptor *m_dbus = nullptr;
    std::shared_ptr<IActiveWindowTracker> m_tracker;
    // One hash-based self-write gate shared by the QClipboard capture path,
    // the data-control capture path and the paster (security hardening).
    CaptureGate m_captureGate;
    ClipboardWatcher *m_watcher = nullptr;
    WlrDataControlHelper *m_dataControl = nullptr;
    ExpireScheduler *m_expire = nullptr;
    AutoPaster *m_paster = nullptr;
    PortalPaster *m_portal = nullptr; // opt-in Wayland RemoteDesktop source
    ScreencastWatcher *m_cast = nullptr; // R6 best-effort sharing detection
    HotkeyManager *m_hotkeys = nullptr;
    TrayController *m_tray = nullptr;
    std::unique_ptr<MainWindow> m_window;
    QuickPasteMenu *m_quickPaste = nullptr;

    VacuumWorker *m_vacuumWorker = nullptr;
    QThread *m_vacuumThread = nullptr;
    QTimer *m_vacuumTimer = nullptr;
    QTimer *m_retentionTimer = nullptr;
    OcrWorker *m_ocr = nullptr;
    EncryptionManager *m_encryption = nullptr;
    BackupService *m_backup = nullptr;
    SystemThemeWatcher *m_systemTheme = nullptr;
    // Memoized so saving the settings dialog (one write per key) does not
    // re-apply the appearance once per changed setting.
    QString m_appliedColorTheme;
    QString m_appliedIconTheme;
    TextAppearance::Overrides m_appliedText;
    int m_appliedCornerRadius = -1;
    DesignTokens::Density m_appliedDensity = DesignTokens::Density::Comfortable;
    int m_captureCounter = 0;
    bool m_capturePaused = false;
    bool m_manualPause = false; // set by tray/hotkey, survives lock pauses
    bool m_lockPause = false;
    QStringList m_snippetShortcutProblems;
    TrayCycle m_trayCycle; // wheel-over-icon position in the recent entries
    bool m_sessionLockWatched = false;
    QStringList m_tempPngFiles; // tracked ImageAsPngFile temps for cleanup
};
