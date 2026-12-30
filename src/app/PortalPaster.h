#pragma once

#include <QObject>
#include <QString>
#include <QTimer>
#include <QVector>

class QDBusInterface;
class QDBusServiceWatcher;

// Wayland portal paste (opt-in): asks the compositor to press Ctrl+V through
// org.freedesktop.portal RemoteDesktop after its own permission prompt, so
// pasting works where client key injection is prohibited. Best-effort by
// design: a missing portal, denied consent or timeout simply leaves the
// session down and the caller keeps the manual-paste notification fallback —
// pastes are only ever sent through a live session, never twice. A denied or
// timed-out attempt reports a re-toggle hint (never silently), and while the
// caller wants a session the portal going away and coming back (a portal
// restart) re-runs the consent flow automatically.
class PortalPaster : public QObject {
    Q_OBJECT
public:
    explicit PortalPaster(QObject *parent = nullptr);

    static QString portalServiceName(); // "org.freedesktop.portal.Desktop"
    // Sync probe for a service on the session bus (cheap; false with no bus).
    static bool isServicePresent(const QString &service);
    static bool isAvailable() { return isServicePresent(portalServiceName()); }

    // Ctrl+V as portal keysym presses (XKB keysyms with press states).
    struct KeyPress {
        quint32 keysym = 0;
        bool press = false;
    };
    static QVector<KeyPress> ctrlVPlan();

    // First-choice paste method (pure): X11 always tries key injection first
    // (the xdotool/notification fallbacks stay inside AutoPaster); Wayland
    // uses the portal only when opted in AND its session is live.
    enum class Method { XTest, Portal, Notification };
    static Method pasteMethod(bool isWayland, bool portalReady);
    // Same decision for a QGuiApplication::platformName() string ("xcb" →
    // key injection, "wayland" → portal/portal-ready decision, anything else
    // has no injection path). Callers pass the platform name directly so the
    // isX11/isWayland inversion that once kept the portal path unreachable on
    // Wayland cannot come back.
    static Method pasteMethodForPlatform(const QString &platformName, bool portalReady);

    // Why a consent attempt ended badly.
    enum class Failure { Denied, Timeout, PortalError };
    // Pure user-facing hint (the "re-toggle hint"): what happened, that the
    // manual Ctrl+V notification fallback stays, and how to retry.
    static QString reToggleHint(Failure failure);
    // Pure: whether the portal returning to the bus should start a new
    // consent attempt — only when the caller still wants a session and no
    // attempt/session is already in place.
    static bool shouldReestablish(bool wanted, bool attemptInFlight, bool hasSession,
                                  bool servicePresent);
    // Pure: session_handle in RemoteDesktop CreateSession's Response is a
    // D-Bus object path ('o' → QDBusObjectPath, whose QVariant::toString() is
    // empty!), with QString fallback for plain-string fixtures.
    static QString extractSessionHandle(const QVariantMap &results);

    // Begin the per-session consent flow (async; the compositor may prompt).
    // Reports through sessionChanged(): true once the session is live.
    void ensureSession();
    void closeSession();
    // True only after Start was granted; m_sessionPath alone is assigned
    // before SelectDevices/Start, where pastes must still fall back.
    bool hasSession() const { return m_started && !m_sessionPath.isEmpty(); }

    // Sends Ctrl+V through the live session; false without one (the caller
    // falls back to the notification path — never hangs, never double-pastes).
    bool paste();

signals:
    void sessionChanged(bool ready);
    // A consent attempt failed (denied/dismissed, timeout, portal error).
    // The hint is ready for a notification — these failures are never silent.
    void attemptFailed(const QString &hint);

private slots:
    // Must be a registered Qt slot: QDBusConnection::connect(SLOT(...)) looks
    // up moc metadata and silently fails when a plain method is not listed.
    void onPortalResponse(uint response, const QVariantMap &results);

private:
    void failAttempt(Failure failure);
    // Silent teardown of a half-finished attempt or dead session (no failure
    // report, no signals) — the caller decides what to emit.
    void endAttempt();
    void disconnectRequest();
    void onPortalServiceChanged(bool present);
    void callRemoteDesktop(const QString &method, const QVariantList &args);

    enum class Step { Idle, Creating, Selecting, Starting };
    Step m_step = Step::Idle;
    QString m_sessionPath;
    QString m_requestPath;
    QTimer m_guard;
    QDBusInterface *m_portal = nullptr; // RemoteDesktop endpoint, owned here
    QDBusServiceWatcher *m_serviceWatcher = nullptr; // portal restart detection
    // Caller intent: set by ensureSession(), cleared by closeSession(). While
    // wanted, a portal service (re)appearance re-runs the consent flow.
    bool m_wanted = false;
    // Set only when RemoteDesktop.Start answered granted (response == 0).
    bool m_started = false;
    // Invalidates pending method-call watcher lambdas of earlier attempts.
    quint64 m_attemptGeneration = 0;
};
