#pragma once
#include <QHash>
#include <QObject>
#include <QTimer>
#include <QStringList>
#include <QVector>

#include <functional>

#include "ActiveWindowTracker.h"
#include "ClipboardRecord.h"

class SettingsManager;
class QMimeData;
class CaptureGate;

// Privileged Wayland helper for focus-free clipboard observation.
//
// Two protocols, same role: wlr-data-control-unstable-v1 (wlroots: Sway,
// Hyprland, ...) and its standardized successor ext-data-control-v1 (KDE
// KWin >= 6, which dropped the wlr variant in Plasma 6.5). Both are tried;
// whichever the compositor exposes is used. When neither is available the
// helper stays inactive and capture falls back to QClipboard (which on
// Wayland only sees the clipboard while our window is focused).
class WlrDataControlHelper : public QObject {
    Q_OBJECT
public:
    explicit WlrDataControlHelper(SettingsManager *settings,
                                  IActiveWindowTracker *tracker,
                                  QObject *parent = nullptr);
    ~WlrDataControlHelper() override;

    static bool isWayland();
    static QString platformName();
    static bool isSupported();
    // The wl_seat retry loop is bounded (500 ms apart) so a compositor that
    // never publishes a seat cannot keep the helper polling forever.
    static int seatRetryLimit();

    // Concurrent non-blocking pipe drain over all offer flavor fds at once.
    // Takes ownership of every fd in jobs (closes all of them before returning,
    // even on timeout) and runs blocking poll() up to budgetMs — call OFF the
    // GUI thread. A flavor that stalls without writing or closing never starves
    // other flavors; cap bounds bytes kept per flavor.
    static QHash<QString, QByteArray> readOfferPipes(
        const QVector<QPair<QString, int>> &jobs, qint64 cap, qint64 budgetMs);

    bool isActive() const;
    int protocolVersion() const;
    QString diagnostics() const;

    // Everything the status line depends on. diagnostics() fills it from the
    // live objects; describeStatus() is pure so every state, including the
    // "neither protocol" warning, is testable without a compositor.
    struct StatusInputs {
        bool wayland = false;
        QString platform;
        // Set after the first 500 ms registry check. Before that, "no
        // protocol" is unknown, not missing.
        bool registrySettled = false;
        bool wlrManager = false; // zwlr_data_control_manager_v1 active
        bool wlrDevice = false;
        int wlrVersion = 0;
        bool extManager = false; // ext_data_control_manager_v1 active
        bool extDevice = false;
        int extVersion = 0;
    };
    static QString describeStatus(const StatusInputs &in);

    void start();
    void stop();

    // Paused capture: new selections are ignored until resumed.
    void setPaused(bool paused) { m_paused = paused; }
    bool isPaused() const { return m_paused; }

    // Shared hash-based self-write gate (also fed by ClipboardWatcher and
    // AutoPaster): captures whose record hash matches a registered own
    // clipboard write are dropped instead of being recorded as new entries.
    void setCaptureGate(CaptureGate *gate) { m_gate = gate; }

signals:
    void captured(const ClipboardRecord &record);
    void excludedSensitive(const QString &reason);
    void redactedSensitive(const QString &kinds); // Redact mode: secrets replaced
    void activeChanged(bool active);

private:
    void onManagerActiveChanged();
    void onExtManagerActiveChanged();
    void onDeviceSelection(void *offerId, bool primary);
    void onExtDeviceSelection(void *offerId, bool primary);
    void onOfferMime(void *offerId, const QString &mime);
    void onExtOfferMime(void *offerId, const QString &mime);
    void handleSelection(void *offerId, bool primary, const ActiveWindowInfo &source);
    void handleExtSelection(void *offerId, bool primary, const ActiveWindowInfo &source);
    // Shared first half of both selection handlers (kept in one place so the
    // wlr and ext paths cannot drift apart): paused/suppress guards, capture
    // type flags, the disabled-type pre-filter, mime ordering and the async
    // fetch. `receive` issues one receive() call against the protocol's
    // offer object; `source` is the window attribution at selection time.
    void dispatchSelection(const QStringList &mimes,
                           const std::function<void(const QString &, int)> &receive,
                           const ActiveWindowInfo &source);
    // Async mime fetch: pipes are created + receive() is issued on the GUI
    // thread (Wayland objects are not thread-safe), then the concurrent poll
    // loop runs on a worker thread. The completion rebuilds the QMimeData on
    // the GUI thread and feeds emitRecordFromMimeData().
    // `receive` issues one receive() call for (mime, writeFd).
    void fetchMimesAsync(const QStringList &candidates, qint64 cap,
                         bool wantFiles, bool wantImage, bool wantText, bool wantRich,
                         const std::function<void(const QString &, int)> &receive,
                         const ActiveWindowInfo &source);
    void buildMimeFromBlobs(const QHash<QString, QByteArray> &blobs, bool wantFiles,
                            bool wantImage, bool wantText, bool wantRich, int generation,
                            const ActiveWindowInfo &source);
    // Shared second half of both selection handlers: builds the record from
    // an already-filled QMimeData, applies the sensitive-data policy and
    // emits captured(). Takes ownership of mimeData.
    void emitRecordFromMimeData(QMimeData *mimeData, const ActiveWindowInfo &source);
    void tryCreateDevice();
    void tryCreateExtDevice();
    void destroyDevice();
    void destroyExtDevice();
    // One bounded retry counter per protocol (see seatRetryLimit()).
    int m_wlrSeatAttempts = 0;
    int m_extSeatAttempts = 0;

    struct OfferState {
        void *id = nullptr;
        QStringList mimes;
    };

    SettingsManager *m_settings = nullptr;
    IActiveWindowTracker *m_tracker = nullptr;

    class Manager;
    class Device;
    class Offer;
    Manager *m_manager = nullptr;
    Device *m_device = nullptr;
    QHash<void*, OfferState> m_offers;
    QHash<void*, Offer*> m_offerObjects;

    class ExtManager;
    class ExtDevice;
    class ExtOffer;
    ExtManager *m_extManager = nullptr;
    ExtDevice *m_extDevice = nullptr;
    QHash<void*, OfferState> m_extOffers;
    QHash<void*, ExtOffer*> m_extOfferObjects;

    QTimer m_readDebounce;
    void *m_pendingOffer = nullptr;
    bool m_pendingPrimary = false;
    ActiveWindowInfo m_pendingSource;

    QTimer m_extReadDebounce;
    void *m_extPendingOffer = nullptr;
    bool m_extPendingPrimary = false;
    ActiveWindowInfo m_extPendingSource;

    CaptureGate *m_gate = nullptr; // shared self-write gate, not owned
    bool m_started = false;
    bool m_registrySettled = false;
    bool m_paused = false;
    // Invalidates in-flight async reads: a completion whose generation no
    // longer matches is dropped (a newer selection superseded it, or stop()
    // was called). Bumped on every dispatch and on stop().
    int m_readGeneration = 0;
    friend class Device;
    friend class Offer;
    friend class ExtDevice;
    friend class ExtOffer;
};
