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

void KWinCursorTracker::unloadScript(const QString &pluginName)
{
    if (pluginName.isEmpty())
        return;
    // Fire-and-forget: KWin drops the script from its session.
    QDBusMessage unload = QDBusMessage::createMethodCall(
        QStringLiteral("org.kde.KWin"), QStringLiteral("/Scripting"),
        QStringLiteral("org.kde.kwin.Scripting"), QStringLiteral("unloadScript"));
    unload.setArguments({pluginName});
    QDBusConnection::sessionBus().call(unload, QDBus::NoBlock);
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
    unloadScript(pluginName);
    // The temp script must survive until KWin has loaded it; remove it now
    // that the query is done (success, timeout or failure alike).
    if (!scriptPath.isEmpty())
        QFile::remove(scriptPath);
    if (callback)
        callback(pos);
    startNext();
}

void KWinCursorTracker::startNext()
{
    if (m_inFlight || m_queue.isEmpty())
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
    // Run accepted: the script will report over D-Bus ReportCursorPos;
    // the overall timeout timer decides the fallback.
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
    if (tracker->m_inFlight) {
        tracker->m_queue.enqueue(Pending{callback, timeoutMs});
        return;
    }
    tracker->m_queue.enqueue(Pending{callback, timeoutMs});
    tracker->startNext();
}

void KWinCursorTracker::reportGlobalPos(int x, int y)
{
    KWinCursorTracker *tracker = self();
    if (!tracker->m_inFlight || !tracker->m_callback)
        return; // stale report for a query that already timed out
    // A successful report proves KWin is alive: clear any backoff.
    tracker->m_unavailableUntilMs = 0;
    tracker->finishCurrent(QPoint(x, y));
}
