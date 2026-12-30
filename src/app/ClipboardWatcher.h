#pragma once

#include "ActiveWindowTracker.h"
#include "ClipboardRecord.h"

#include <QClipboard>
#include <QObject>
#include <QTimer>

class IActiveWindowTracker;
class SettingsManager;
class CaptureGate;

// Monitors QClipboard (both X11 and KWin Wayland sessions), classifies the
// content, applies size/sensitive-data policy and emits finished records for
// storage. Bursts of clipboard updates (apps setting several formats) are
// coalesced by a debounce timer.
class ClipboardWatcher : public QObject {
    Q_OBJECT
public:
    ClipboardWatcher(QClipboard *clipboard, SettingsManager *settings,
                     IActiveWindowTracker *activeWindow, QObject *parent = nullptr);

    void start();
    void setDebounceInterval(int ms) { m_debounce.setInterval(qBound(50, ms, 5000)); }

    // Paused capture: clipboard changes are ignored until resumed (manual pause
    // in the tray/hotkey, or the session being locked).
    void setPaused(bool paused) { m_paused = paused; }
    bool isPaused() const { return m_paused; }

    // While a Wayland data-control device is live it owns focus-free clipboard
    // and primary-selection observation; QClipboard must not also read offers
    // synchronously on the GUI thread (or capture each selection twice).
    void setDataControlActive(bool active);
    bool isDataControlActive() const { return m_dataControlActive; }

    // Shared hash-based self-write gate (also fed by WlrDataControlHelper and
    // AutoPaster): captures whose record hash matches a registered own
    // clipboard write are dropped and reported via suppressedOwnChange()
    // instead of being recorded as new history entries.
    void setCaptureGate(CaptureGate *gate) { m_gate = gate; }

signals:
    void captured(const ClipboardRecord &record);
    void excludedSensitive(const QString &reason);
    void redactedSensitive(const QString &kinds); // Redact mode: secrets replaced
    void suppressedOwnChange();

private slots:
    void processPending();
    void onClipboardChanged(QClipboard::Mode mode);
    // Keeps the primary-selection connection in sync with the live setting
    // (no restart): connects when enabled, disconnects when disabled.
    void syncPrimarySelection();

private:
    ClipboardRecord buildRecord(const QMimeData *mimeData) const;

    QClipboard *m_clipboard = nullptr;
    SettingsManager *m_settings = nullptr;
    IActiveWindowTracker *m_activeWindow = nullptr;
    CaptureGate *m_gate = nullptr; // shared self-write gate, not owned
    QTimer m_debounce;
    QClipboard::Mode m_pendingMode = QClipboard::Clipboard;
    // Source window captured at the clipboard-change event, not after the
    // debounce: copying from an ignored app (e.g. a password manager) and
    // switching windows during the debounce must not lose/bypass attribution.
    ActiveWindowInfo m_pendingSource;
    bool m_hasPendingSource = false;
    bool m_paused = false;
    bool m_started = false;
    bool m_primaryConnected = false; // mirrors syncPrimarySelection() state
    bool m_dataControlActive = false; // external capture path is live
};
