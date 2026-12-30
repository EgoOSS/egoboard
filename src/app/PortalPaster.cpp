#include "PortalPaster.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QUuid>

namespace {
constexpr auto kPortalPath = "/org/freedesktop/portal/desktop";
constexpr auto kRemoteDesktop = "org.freedesktop.portal.RemoteDesktop";
constexpr auto kRequestIface = "org.freedesktop.portal.Request";
constexpr auto kSessionIface = "org.freedesktop.portal.Session";
// SelectDevices types bitfield: keyboard only (no pointer capture).
constexpr uint kDeviceKeyboard = 1;
// Remember the grant until explicitly revoked, so consent is per session,
// not per paste; turning the toggle off stops all portal use.
constexpr uint kPersistUntilRevoked = 2;
// XKB keysyms for the Ctrl+V chord.
constexpr quint32 kKeysymControlL = 0xFFE3;
constexpr quint32 kKeysymV = 0x0076;
// One attempt (consent dialog included) never outlives this; expiry falls
// back to the notification path instead of hanging a paste.
constexpr int kSessionTimeoutMs = 30000;
} // namespace

PortalPaster::PortalPaster(QObject *parent)
    : QObject(parent)
{
    m_guard.setSingleShot(true);
    connect(&m_guard, &QTimer::timeout, this,
            [this] { failAttempt(Failure::Timeout); });
    // A portal restart kills every session handle it issued and brings the
    // service back under a new owner; watch that so a wanted session heals
    // itself instead of silently staying down until the next toggle.
    m_serviceWatcher = new QDBusServiceWatcher(
        portalServiceName(), QDBusConnection::sessionBus(),
        QDBusServiceWatcher::WatchForOwnerChange, this);
    connect(m_serviceWatcher, &QDBusServiceWatcher::serviceOwnerChanged, this,
            [this](const QString &, const QString &, const QString &newOwner) {
                onPortalServiceChanged(!newOwner.isEmpty());
            });
}

QString PortalPaster::portalServiceName()
{
    return QStringLiteral("org.freedesktop.portal.Desktop");
}

bool PortalPaster::isServicePresent(const QString &service)
{
    const QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return false;
    return bus.interface()->isServiceRegistered(service);
}

QVector<PortalPaster::KeyPress> PortalPaster::ctrlVPlan()
{
    return {
        {kKeysymControlL, true},
        {kKeysymV, true},
        {kKeysymV, false},
        {kKeysymControlL, false},
    };
}

PortalPaster::Method PortalPaster::pasteMethod(bool isWayland, bool portalReady)
{
    if (!isWayland)
        return Method::XTest; // xdotool/notification fallbacks stay in AutoPaster
    return portalReady ? Method::Portal : Method::Notification;
}

PortalPaster::Method PortalPaster::pasteMethodForPlatform(const QString &platformName,
                                                          bool portalReady)
{
    if (platformName == QLatin1String("wayland"))
        return pasteMethod(true, portalReady);
    if (platformName == QLatin1String("xcb"))
        return pasteMethod(false, portalReady);
    return Method::Notification; // offscreen & friends: no key injection here
}

QString PortalPaster::reToggleHint(Failure failure)
{
    switch (failure) {
    case Failure::Denied:
        return tr("Permission for portal paste was denied or dismissed. Pastes fall "
                  "back to the manual Ctrl+V notification. Toggle the portal paste "
                  "setting off and on to ask again.");
    case Failure::Timeout:
        return tr("Plasma did not answer the portal paste request in time. Pastes "
                  "fall back to the manual Ctrl+V notification. Toggle the portal "
                  "paste setting off and on to try again.");
    case Failure::PortalError:
        break;
    }
    return tr("The desktop portal stopped answering (it may have restarted). Pastes "
              "fall back to the manual Ctrl+V notification meanwhile. Toggle the "
              "portal paste setting off and on to try again.");
}

bool PortalPaster::shouldReestablish(bool wanted, bool attemptInFlight, bool hasSession,
                                     bool servicePresent)
{
    return wanted && servicePresent && !attemptInFlight && !hasSession;
}

QString PortalPaster::extractSessionHandle(const QVariantMap &results)
{
    // RemoteDesktop CreateSession returns session_handle as D-Bus type 'o'
    // (QDBusObjectPath): QVariant::toString() on that is empty (verified).
    const QVariant value = results.value(QStringLiteral("session_handle"));
    const QString path = value.value<QDBusObjectPath>().path();
    if (!path.isEmpty())
        return path;
    return value.toString();
}

void PortalPaster::ensureSession()
{
    m_wanted = true; // intent survives portal restarts (see onPortalServiceChanged)
    if (hasSession() || m_step != Step::Idle)
        return; // live, or an attempt already in flight
    if (!isAvailable()) {
        emit sessionChanged(false);
        return;
    }
    endAttempt(); // clean any stray request match/watchers and bump generation
    m_portal = new QDBusInterface(portalServiceName(), QString::fromLatin1(kPortalPath),
                                  QString::fromLatin1(kRemoteDesktop),
                                  QDBusConnection::sessionBus(), this);
    m_step = Step::Creating;
    m_guard.start(kSessionTimeoutMs);
    QVariantMap options;
    // Unpredictable per-request tokens (spec requires unique handle_tokens;
    // sequential egoboard-N leaks session count and is guessable).
    options.insert(QStringLiteral("handle_token"),
                   QStringLiteral("egoboard-%1").arg(
                       QUuid::createUuid().toString(QUuid::WithoutBraces)));
    options.insert(QStringLiteral("session_handle_token"),
                   QStringLiteral("egoboard-%1").arg(
                       QUuid::createUuid().toString(QUuid::WithoutBraces)));
    callRemoteDesktop(QStringLiteral("CreateSession"), {options});
}

void PortalPaster::closeSession()
{
    m_wanted = false; // opt-out stops any automatic re-establish as well
    const bool wasActive = m_started || m_step != Step::Idle;
    const QString sessionToClose = m_sessionPath;
    endAttempt();
    if (!sessionToClose.isEmpty()) {
        QDBusInterface session(portalServiceName(), sessionToClose,
                               QString::fromLatin1(kSessionIface),
                               QDBusConnection::sessionBus());
        session.asyncCall(QStringLiteral("Close"));
    }
    if (wasActive)
        emit sessionChanged(false);
}

bool PortalPaster::paste()
{
    if (!hasSession() || !m_portal)
        return false;
    for (const KeyPress &press : ctrlVPlan()) {
        QVariantMap options;
        options.insert(QStringLiteral("handle_token"),
                       QStringLiteral("egoboard-%1").arg(
                           QUuid::createUuid().toString(QUuid::WithoutBraces)));
        // Fire-and-forget through the live session only: no reply to wait on,
        // so a dead session degrades to a no-op instead of a second paste.
        m_portal->asyncCall(QStringLiteral("NotifyKeyboardKeysym"),
                            QVariant::fromValue(QDBusObjectPath(m_sessionPath)), options,
                            press.keysym, press.press);
    }
    return true;
}

void PortalPaster::failAttempt(Failure failure)
{
    endAttempt();
    emit sessionChanged(false);
    // Never silent: the hint tells the user what happened and that toggling
    // the portal paste setting off and on retries the consent flow.
    emit attemptFailed(reToggleHint(failure));
}

void PortalPaster::disconnectRequest()
{
    if (!m_requestPath.isEmpty()) {
        QDBusConnection::sessionBus().disconnect(
            portalServiceName(), m_requestPath, QString::fromLatin1(kRequestIface),
            QStringLiteral("Response"), this, SLOT(onPortalResponse(uint, QVariantMap)));
        m_requestPath.clear();
    }
}

void PortalPaster::endAttempt()
{
    ++m_attemptGeneration; // invalidate in-flight pending-call replies of this attempt
    m_guard.stop();
    m_step = Step::Idle;
    m_started = false;
    disconnectRequest();
    m_sessionPath.clear();
    delete m_portal; // also destroys QDBusPendingCallWatchers parented to it
    m_portal = nullptr;
}

void PortalPaster::onPortalServiceChanged(bool present)
{
    if (!present) {
        // The portal went away (restart or crash): any session handle died
        // with it. Teardown without a failure hint — the return below heals it.
        if (m_step != Step::Idle || hasSession()) {
            const bool hadSession = hasSession();
            endAttempt();
            if (hadSession)
                emit sessionChanged(false);
        }
        return;
    }
    if (shouldReestablish(m_wanted, m_step != Step::Idle, hasSession(), present))
        ensureSession();
}

void PortalPaster::callRemoteDesktop(const QString &method, const QVariantList &args)
{
    if (!m_portal || m_step == Step::Idle) {
        failAttempt(Failure::PortalError);
        return;
    }
    QDBusMessage call = QDBusMessage::createMethodCall(
        portalServiceName(), QString::fromLatin1(kPortalPath),
        QString::fromLatin1(kRemoteDesktop), method);
    call.setArguments(args);
    const quint64 generation = m_attemptGeneration;
    // Parent the watcher to m_portal so endAttempt()/closeSession() deleting
    // m_portal destroys the watcher and disconnects its lambda immediately.
    auto *watcher = new QDBusPendingCallWatcher(
        QDBusConnection::sessionBus().asyncCall(call), m_portal);
    connect(watcher, &QDBusPendingCallWatcher::finished, m_portal,
            [this, generation](QDBusPendingCallWatcher *w) {
                w->deleteLater();
                if (generation != m_attemptGeneration || !m_portal || m_step == Step::Idle)
                    return; // attempt was cancelled or superseded meanwhile
                QDBusPendingReply<QDBusObjectPath> reply = *w;
                if (reply.isError() || !reply.isValid()) {
                    failAttempt(Failure::PortalError);
                    return;
                }
                // The method result is the request path; the outcome arrives
                // later through the Response signal on that path.
                disconnectRequest(); // never leave a replaced match rule behind
                m_requestPath = reply.value().path();
                if (m_requestPath.isEmpty()) {
                    failAttempt(Failure::PortalError);
                    return;
                }
                QDBusConnection::sessionBus().connect(
                    portalServiceName(), m_requestPath, QString::fromLatin1(kRequestIface),
                    QStringLiteral("Response"), this,
                    SLOT(onPortalResponse(uint, QVariantMap)));
            });
}

void PortalPaster::onPortalResponse(uint response, const QVariantMap &results)
{
    // Disconnect before any early return so an Idle-state reply cannot leave a
    // permanent D-Bus match rule attached to us.
    disconnectRequest();
    if (m_step == Step::Idle)
        return;
    if (response != 0) { // denied or dismissed: fall back, never retry alone
        failAttempt(Failure::Denied);
        return;
    }
    if (m_step == Step::Creating) {
        const QString session = extractSessionHandle(results);
        if (session.isEmpty() || !session.startsWith(QLatin1Char('/'))) {
            failAttempt(Failure::PortalError);
            return;
        }
        m_sessionPath = session;
        m_step = Step::Selecting;
        QVariantMap options;
        options.insert(QStringLiteral("handle_token"),
                       QStringLiteral("egoboard-%1").arg(
                           QUuid::createUuid().toString(QUuid::WithoutBraces)));
        options.insert(QStringLiteral("types"), kDeviceKeyboard);
        callRemoteDesktop(QStringLiteral("SelectDevices"),
                          {QVariant::fromValue(QDBusObjectPath(m_sessionPath)), options});
        return;
    }
    if (m_step == Step::Selecting) {
        m_step = Step::Starting;
        QVariantMap options;
        options.insert(QStringLiteral("handle_token"),
                       QStringLiteral("egoboard-%1").arg(
                           QUuid::createUuid().toString(QUuid::WithoutBraces)));
        options.insert(QStringLiteral("persist_mode"), kPersistUntilRevoked);
        // RemoteDesktop.Start is (o session_handle, s parent_window, a{sv});
        // an empty parent string means the portal picks the parent itself.
        callRemoteDesktop(QStringLiteral("Start"),
                          {QVariant::fromValue(QDBusObjectPath(m_sessionPath)),
                           QString(), options});
        return;
    }
    // Starting answered granted (response == 0 checked above): the session
    // is live; further pastes only send keysyms, never another prompt.
    m_started = true;
    m_guard.stop();
    m_step = Step::Idle;
    emit sessionChanged(true);
}
