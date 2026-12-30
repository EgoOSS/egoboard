#pragma once

#include <QObject>
#include <QPoint>
#include <QQueue>
#include <QTimer>

#include <functional>

class QDBusPendingCallWatcher;

// Resolves the GLOBAL cursor position, which Wayland hides from clients:
// QCursor::pos() only knows where the pointer last touched OUR windows, so
// popups triggered by a global hotkey would anchor to a stale position.
//
// On Wayland + KWin we ask the compositor: a tiny helper script (KWin
// scripting API) reports workspace.cursorPos back over D-Bus (see
// EgoboardDbusAdaptor::ReportCursorPos). Everywhere else — X11 (exact) and
// non-KWin Wayland (best effort) — the callback runs with QCursor::pos().
//
// P4-11: the query is fully async (QDBusPendingCall, never QDBus::Block, so
// the GUI thread is not stalled up to ~2 s), overlapping queryGlobal() calls
// are serialized through a FIFO queue (previously a second query overwrote
// the first callback), and a failed probe backs off for
// kUnavailableRetryMs instead of latching a permanent "unavailable" flag
// (KWin may restart; the next query re-probes).
class KWinCursorTracker : public QObject {
    Q_OBJECT
public:
    // Runs callback on the GUI thread with the best cursor position available.
    // On KWin this waits up to timeoutMs for the compositor to answer.
    // Never blocks the calling thread; overlapping queries are serialized.
    static void queryGlobal(const std::function<void(const QPoint &)> &callback,
                            int timeoutMs = 250);

    // Called by the D-Bus adaptor when KWin reports the position.
    static void reportGlobalPos(int x, int y);

    // How long a failed probe suppresses new D-Bus attempts before the next
    // query re-probes the compositor.
    static constexpr int kUnavailableRetryMs = 30000;

    // --- Test seams (offscreen, no compositor required) -------------------
    // Forces the Wayland+KWin path regardless of QGuiApplication::platformName()
    // so the async/queue/backoff logic is testable offscreen. -1 = auto.
    static void setForceWaylandForTest(bool force);
    static void clearForceWaylandForTest();
    static void resetStateForTest();
    static int queuedForTest();
    static bool inFlightForTest();
    static bool unavailableForTest();
    static void expireBackoffForTest();

private:
    explicit KWinCursorTracker(QObject *parent);
    static KWinCursorTracker *self();
    struct Pending {
        std::function<void(const QPoint &)> callback;
        int timeoutMs = 250;
    };
    void startNext();
    void finishCurrent(const QPoint &pos);
    void failCurrent();
    void onLoadReply(quint64 generation, const QString &pluginName, struct QDBusPendingCallWatcher *watcher);
    void onRunReply(quint64 generation, const QString &pluginName, struct QDBusPendingCallWatcher *watcher);
    void unloadScriptAsync(const QString &pluginName, const QString &scriptPath,
                           quint64 unloadGeneration);
    bool isWaylandPath() const;

    QQueue<Pending> m_queue;
    std::function<void(const QPoint &)> m_callback;
    QTimer *m_timeoutTimer = nullptr;
    QString m_activeScriptName;
    QString m_scriptPath;
    int m_loadCounter = 0;
    quint64 m_generation = 0;
    quint64 m_unloadGeneration = 0;
    bool m_inFlight = false;
    bool m_unloading = false; // unloadScript ack/timeout pending before next startNext()
    qint64 m_unavailableUntilMs = 0; // elapsed()-based backoff horizon (0 = available)
    static bool s_forceWayland;
    static bool s_forceWaylandSet;
};
