#include "KWinCursorTracker.h"

#include "LayerShellHelper.h"

#include <QCoreApplication>
#include <QCursor>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QTemporaryFile>
#include <QTimer>

#include <memory>

namespace {
// Reports the global cursor position back to egoboard. Runs inside KWin.
// Math.round keeps the arguments integral — KWin marshals integral JS numbers
// as D-Bus int32 (fractional ones would arrive as double and miss the slot).
// The control interface is the automation surface KWin is allowlisted for.
constexpr auto kCursorScript = R"(
var p = workspace.cursorPos;
callDBus("org.egoboard.Egoboard", "/org/egoboard/Egoboard",
         "org.egoboard.Egoboard.Control", "ReportCursorPos", Math.round(p.x), Math.round(p.y));
)";

// Bound how long the next queued query waits for unloadScript's reply (or a
// wedged KWin's silence) so stale script messages drain before the next run.
constexpr int kUnloadAckTimeoutMs = 200;

// Epoch for the backoff horizon (QElapsedTimer inside self()).
QElapsedTimer &epoch()
{
    static QElapsedTimer timer;
    static const bool started = (timer.start(), true);
    Q_UNUSED(started);
    return timer;
}
qint64 nowMs()
{
    return epoch().elapsed();
}
} // namespace

bool KWinCursorTracker::s_forceWayland = false;
bool KWinCursorTracker::s_forceWaylandSet = false;

KWinCursorTracker::KWinCursorTracker(QObject *parent)
    : QObject(parent)
{
    m_timeoutTimer = new QTimer(this);
    m_timeoutTimer->setSingleShot(true);
    connect(m_timeoutTimer, &QTimer::timeout, this, [this] {
        // KWin did not answer in time — best effort.
        failCurrent();
    });
}

KWinCursorTracker *KWinCursorTracker::self()
{
    static KWinCursorTracker *instance = new KWinCursorTracker(QGuiApplication::instance());
    return instance;
}

bool KWinCursorTracker::isWaylandPath() const
{
    if (s_forceWaylandSet)
        return s_forceWayland;
    return LayerShellHelper::isWayland();
}

void KWinCursorTracker::setForceWaylandForTest(bool force)
{
    s_forceWayland = force;
    s_forceWaylandSet = true;
}

void KWinCursorTracker::clearForceWaylandForTest()
{
    s_forceWaylandSet = false;
}

void KWinCursorTracker::resetStateForTest()
{
    KWinCursorTracker *tracker = self();
    tracker->m_queue.clear();
    tracker->m_callback = nullptr;
    tracker->m_activeScriptName.clear();
    tracker->m_scriptPath.clear();
    tracker->m_inFlight = false;
    tracker->m_unloading = false;
    ++tracker->m_unloadGeneration; // ignore late unload completions from before reset
    tracker->m_unavailableUntilMs = 0;
    tracker->m_timeoutTimer->stop();
}

int KWinCursorTracker::queuedForTest()
{
    return self()->m_queue.size();
}

bool KWinCursorTracker::inFlightForTest()
{
    return self()->m_inFlight;
}

bool KWinCursorTracker::unavailableForTest()
{
    KWinCursorTracker *tracker = self();
    return tracker->m_unavailableUntilMs > nowMs();
}

void KWinCursorTracker::expireBackoffForTest()
{
    self()->m_unavailableUntilMs = 0;
}

void KWinCursorTracker::unloadScriptAsync(const QString &pluginName,
                                          const QString &scriptPath,
                                          quint64 unloadGeneration)
{
    const auto finishedFlag = std::make_shared<bool>(false);
    const auto finishUnload = [this, finishedFlag, scriptPath, unloadGeneration]() {
        if (*finishedFlag)
            return;
        *finishedFlag = true;
        if (unloadGeneration != m_unloadGeneration)
            return; // superseded by resetStateForTest()
        m_unloading = false;
        // The temp script is removed only after KWin acknowledged unloading
        // (or timed out on unload), so even an in-flight loadScript found it.
        if (!scriptPath.isEmpty())
            QFile::remove(scriptPath);
        startNext();
    };

    QDBusMessage unload = QDBusMessage::createMethodCall(
        QStringLiteral("org.kde.KWin"), QStringLiteral("/Scripting"),
        QStringLiteral("org.kde.kwin.Scripting"), QStringLiteral("unloadScript"));
    unload.setArguments({pluginName});
    QDBusPendingCall call = QDBusConnection::sessionBus().asyncCall(unload);
    auto *watcher = new QDBusPendingCallWatcher(call, this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [watcher, finishUnload](QDBusPendingCallWatcher *) {
                watcher->deleteLater();
                finishUnload();
            });
    // Safety net so a lost reply cannot wedge the FIFO forever; finishUnload
    // runs at most once (shared flag).
    QTimer::singleShot(kUnloadAckTimeoutMs, this, finishUnload);
}

void KWinCursorTracker::failCurrent()
{
    // Back off instead of latching permanently (P4-11): KWin may have
    // restarted, and the next query after this horizon re-probes.
    m_unavailableUntilMs = nowMs() + kUnavailableRetryMs;
    finishCurrent(QCursor::pos());
}

void KWinCursorTracker::finishCurrent(const QPoint &pos)
{
    if (!m_inFlight && !m_callback)
        return;
    const auto callback = std::move(m_callback);
    m_callback = nullptr;
    const QString pluginName = m_activeScriptName;
    m_activeScriptName.clear();
    const QString scriptPath = m_scriptPath;
    m_scriptPath.clear();
    m_inFlight = false;
    m_timeoutTimer->stop();
    if (callback)
        callback(pos); // deliver position immediately (unchanged latency)

    // Drain the old script before starting the next queued query: KWin runs
    // messages from our bus connection in order on its main thread, so once
    // unloadScript's reply arrives every ReportCursorPos script A could emit
    // has already been delivered to us (and dropped with m_inFlight == false).
    if (pluginName.isEmpty() || !QDBusConnection::sessionBus().isConnected()) {
        if (!scriptPath.isEmpty())
            QFile::remove(scriptPath);
        startNext();
        return;
    }
    const quint64 unloadGen = ++m_unloadGeneration;
    m_unloading = true;
    unloadScriptAsync(pluginName, scriptPath, unloadGen);
}

void KWinCursorTracker::startNext()
{
    if (m_inFlight || m_unloading || m_queue.isEmpty())
        return;
    const Pending pending = m_queue.dequeue();
    if (!pending.callback)
        return;
    // Backoff: fall back immediately without touching D-Bus.
    if (m_unavailableUntilMs > nowMs()) {
        pending.callback(QCursor::pos());
        startNext();
        return;
    }
    // Unique, owner-only temp file: a fixed /tmp name is world-writable and
    // KWin only needs it until the run call returns. Async replies keep this
    // path alive in m_scriptPath until finishCurrent() removes it, so the
    // file must outlive this scope (setAutoRemove(false) + manual remove).
    QTemporaryFile script(QDir::tempPath() + QStringLiteral("/egoboard-cursor-XXXXXX.js"));
    script.setAutoRemove(false);
    if (!script.open() || script.write(kCursorScript) != qint64(qstrlen(kCursorScript)) || !script.flush()) {
        m_unavailableUntilMs = nowMs() + kUnavailableRetryMs;
        pending.callback(QCursor::pos());
        startNext();
        return;
    }
    const QString scriptPath = script.fileName();
    script.close(); // KWin reads the file by path, not via our handle.
    m_scriptPath = scriptPath;

    const QString pluginBase =
        QStringLiteral("egoboard-cursor-%1-%2")
            .arg(QCoreApplication::applicationPid())
            .arg(++m_loadCounter);
    // Reusing a plugin name collides with KWin's still-pending unload, so
    // every query gets a fresh name. The retry-with-suffix loop is gone:
    // async replies + the generation guard make a collision answer into a
    // failure + fallback instead of a second blocking round-trip.
    const QString pluginName = pluginBase;

    m_callback = pending.callback;
    m_activeScriptName = pluginName;
    m_inFlight = true;
    const quint64 generation = ++m_generation;
    // The overall timeout covers the whole load→run→report round-trip.
    m_timeoutTimer->start(qMax(20, pending.timeoutMs));

    QDBusMessage load = QDBusMessage::createMethodCall(
        QStringLiteral("org.kde.KWin"), QStringLiteral("/Scripting"),
        QStringLiteral("org.kde.kwin.Scripting"), QStringLiteral("loadScript"));
    load.setArguments({scriptPath, pluginName});
    QDBusPendingCall call = QDBusConnection::sessionBus().asyncCall(load);
    auto *watcher = new QDBusPendingCallWatcher(call, this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, generation, pluginName](QDBusPendingCallWatcher *w) {
                onLoadReply(generation, pluginName, w);
            });
}

void KWinCursorTracker::onLoadReply(quint64 generation, const QString &pluginName,
                                    QDBusPendingCallWatcher *watcher)
{
    watcher->deleteLater();
    if (generation != m_generation || !m_inFlight)
        return; // stale reply for a query that already timed out
    QDBusPendingReply<> reply(*watcher);
    if (reply.isError() || reply.isValid() == false) {
        failCurrent();
        return;
    }
    // QDBusPendingReply<int> is the loadScript return; parse via the
    // message already validated above. Reuse the reply's argument.
    const QDBusMessage message = reply.reply();
    if (message.type() != QDBusMessage::ReplyMessage || message.arguments().isEmpty()) {
        failCurrent();
        return;
    }
    const int scriptId = message.arguments().first().toInt();
    if (scriptId <= 0) {
        failCurrent();
        return;
    }
    QDBusMessage run = QDBusMessage::createMethodCall(
        QStringLiteral("org.kde.KWin"), QStringLiteral("/Scripting/Script%1").arg(scriptId),
        QStringLiteral("org.kde.kwin.Script"), QStringLiteral("run"));
    QDBusPendingCall call = QDBusConnection::sessionBus().asyncCall(run);
    auto *runWatcher = new QDBusPendingCallWatcher(call, this);
    connect(runWatcher, &QDBusPendingCallWatcher::finished, this,
            [this, generation, pluginName](QDBusPendingCallWatcher *w) {
                onRunReply(generation, pluginName, w);
            });
}

void KWinCursorTracker::onRunReply(quint64 generation, const QString & /*pluginName*/,
                                   QDBusPendingCallWatcher *watcher)
{
    watcher->deleteLater();
    if (generation != m_generation || !m_inFlight)
        return;
    QDBusPendingReply<> reply(*watcher);
    if (reply.isError()) {
        failCurrent();
        return;
    }
    // Run accepted. Note the script may report over ReportCursorPos during
    // run() (before this reply arrives); finishCurrent() or the timeout timer
    // owns teardown once a report/fallback has been delivered.
}

void KWinCursorTracker::queryGlobal(const std::function<void(const QPoint &)> &callback,
                                    int timeoutMs)
{
    if (!callback)
        return;
    KWinCursorTracker *tracker = self();

    // X11 reports the exact position; off KWin-Wayland this is best effort.
    // During the backoff horizon, also fall back without touching D-Bus —
    // but only on the Wayland path; X11 never touches D-Bus anyway.
    if (!tracker->isWaylandPath()) {
        callback(QCursor::pos());
        return;
    }
    if (tracker->m_unavailableUntilMs > nowMs()) {
        callback(QCursor::pos());
        return;
    }

    // Serialize overlapping queries (P4-11): previously a second query
    // overwrote m_callback and the first popup never appeared.
    tracker->m_queue.enqueue(Pending{callback, timeoutMs});
    tracker->startNext(); // no-op while in flight or waiting on unloadScript
}

void KWinCursorTracker::reportGlobalPos(int x, int y)
{
    KWinCursorTracker *tracker = self();
    if (!tracker->m_inFlight || !tracker->m_callback)
        return; // stale report for a query that already finished or timed out
    // A successful report proves KWin is alive: clear any backoff.
    tracker->m_unavailableUntilMs = 0;
    tracker->finishCurrent(QPoint(x, y));
}
