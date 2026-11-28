#include "EgoboardDbusAdaptor.h"

#include "IClipboardStorage.h"
#include "FilterSpec.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusError>
#include <QDBusMessage>
#include <QFile>
#include <QFileInfo>

#include <unistd.h>

namespace {

// Read calls (Search/SearchDetailed/Preview) from the session bus. KRunner
// queries on every keystroke, so the burst is generous; the sustained rate
// only stops a same-UID script from scraping the history in a tight loop.
constexpr double kReadBurst = 60.0;
constexpr double kReadPerSecond = 20.0;
// Search text is bounded before it reaches FTS.
constexpr int kMaxQueryChars = 256;

// Same-UID peer check shared by both interfaces.
bool sameUidCaller(const QString &service, const QDBusConnection &bus)
{
    if (service.isEmpty())
        return false;
    QDBusConnectionInterface *iface = bus.interface();
    if (!iface)
        return false;
    return iface->serviceUid(service) == uint(::getuid());
}

// The caller's process executable (/proc/<pid>/exe), empty when it cannot be
// determined. Only meaningful for same-UID callers (checked first).
QString callerExecutable(const QString &service, const QDBusConnection &bus)
{
    QDBusConnectionInterface *iface = bus.interface();
    if (!iface)
        return {};
    const uint pid = iface->servicePid(service);
    if (!pid)
        return {};
    return QFile::symLinkTarget(QStringLiteral("/proc/%1/exe").arg(pid));
}

} // namespace

EgoboardDbusAdaptor::EgoboardDbusAdaptor(IClipboardStorage *storage, QObject *parent)
    : QObject(parent)
    , m_storage(storage)
{
    // The two exported interfaces live on child adaptors: the read interface
    // (same-UID + rate limit) and the control interface (same-UID + client
    // allowlist) enforce different caller policies on one object.
    m_read = new EgoboardReadAdaptor(this);
    m_control = new EgoboardControlAdaptor(this);
}

EgoboardDbusAdaptor::~EgoboardDbusAdaptor() = default;

bool EgoboardDbusAdaptor::registerService()
{
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return false;
    if (!bus.registerService(QStringLiteral("org.egoboard.Egoboard")))
        return false;
    // ExportAdaptors exports both interface shims (and nothing else): the
    // internal paste/pin/delete signals are wired in-process and never go on
    // the bus. The contract is checked in as data/org.egoboard.Egoboard.xml.
    bus.registerObject(QStringLiteral("/org/egoboard/Egoboard"), this,
                       QDBusConnection::ExportAdaptors);
    return true;
}

bool EgoboardDbusAdaptor::isTrustedControlClient(const QString &executablePath)
{
    // Basenames of the desktop components that legitimately drive the control
    // interface. Resolved from the caller's /proc/<pid>/exe, so a same-UID
    // script or renamed binary is refused: only KRunner's per-match actions,
    // KWin scripting (ReportCursorPos) and a second egoboard instance (the
    // ShowWindow activation fallback) qualify.
    static const QStringList trusted = {
        QStringLiteral("krunner"),
        QStringLiteral("kwin_wayland"),
        QStringLiteral("kwin_x11"),
        QStringLiteral("kwin"),
        QStringLiteral("egoboard"),
    };
    return trusted.contains(QFileInfo(executablePath).fileName());
}

QStringList EgoboardDbusAdaptor::Search(const QString &query, int limit)
{
    QStringList out;
    if (!m_storage) return out;
    if (limit <= 0) limit = 10;
    limit = qBound(1, limit, 50);
    FilterSpec filter;
    filter.searchText = query.left(kMaxQueryChars);
    bool hasMore = false;
    const auto page = m_storage->fetchPage(filter, {}, limit, &hasMore);
    out.reserve(page.size());
    for (const auto &r : page) {
        if (r.sensitive)
            continue; // never disclose secrets over D-Bus
        out.append(QString::number(r.id) + QLatin1Char('\t') + r.preview.left(200).replace(QLatin1Char('\n'), QLatin1Char(' ')));
    }
    return out;
}

QStringList EgoboardDbusAdaptor::SearchDetailed(const QString &query, int limit)
{
    QStringList out;
    if (!m_storage) return out;
    if (limit <= 0) limit = 10;
    limit = qBound(1, limit, 50);
    FilterSpec filter;
    filter.searchText = query.left(kMaxQueryChars);
    bool hasMore = false;
    const auto page = m_storage->fetchPage(filter, {}, limit, &hasMore);
    out.reserve(page.size());
    for (const ClipboardRecord &record : page) {
        if (record.sensitive)
            continue; // never disclose secrets over D-Bus
        EntryRow row;
        row.id = record.id;
        row.type = EntryRow::contentTypeId(record.type);
        row.sourceApp = record.sourceApp;
        row.sourceWindow = record.sourceWindow;
        row.pinned = record.pinned;
        row.timestamp = record.timestamp;
        row.preview = record.preview.isEmpty() ? record.textData : record.preview;
        out.append(row.encode());
    }
    return out;
}

QString EgoboardDbusAdaptor::Preview(qint64 id)
{
    if (!m_storage)
        return {};
    ClipboardRecord record;
    if (!m_storage->fetchFull(id, &record))
        return {};
    if (record.sensitive)
        return {}; // never disclose secrets over D-Bus
    const QString text = record.textData.isEmpty() ? record.preview : record.textData;
    return text.left(EntryRow::kMaxPreviewChars);
}

bool EgoboardDbusAdaptor::entryExists(qint64 id) const
{
    if (!m_storage || id <= 0)
        return false;
    ClipboardRecord record;
    return m_storage->fetchFull(id, &record);
}

bool EgoboardDbusAdaptor::Paste(qint64 id)
{
    if (!entryExists(id))
        return false;
    // ApplicationContext re-checks fetchFull() when handling the queued signal
    // so a row removed immediately after this check still cannot be pasted.
    emit pasteRequested(id);
    return true;
}

bool EgoboardDbusAdaptor::Copy(qint64 id)
{
    if (!entryExists(id))
        return false;
    emit copyRequested(id);
    return true;
}

bool EgoboardDbusAdaptor::Pin(qint64 id, bool pinned)
{
    if (!entryExists(id))
        return false;
    emit pinRequested(id, pinned);
    return true;
}

bool EgoboardDbusAdaptor::Delete(qint64 id)
{
    if (!entryExists(id))
        return false;
    emit deleteRequested(id);
    return true;
}

bool EgoboardDbusAdaptor::ShowWindow()
{
    emit showWindowRequested();
    return true;
}

bool EgoboardDbusAdaptor::ShowQuickPaste()
{
    emit showQuickPasteRequested();
    return true;
}

void EgoboardDbusAdaptor::ReportCursorPos(int x, int y)
{
    emit cursorPosReported(x, y);
}

// --- org.egoboard.Egoboard (read) -------------------------------------------

EgoboardReadAdaptor::EgoboardReadAdaptor(EgoboardDbusAdaptor *service)
    : QDBusAbstractAdaptor(service)
    , m_service(service)
{
    m_readClock.start();
}

bool EgoboardReadAdaptor::isCallerAuthorized() const
{
    if (!calledFromDBus())
        return true;
    return sameUidCaller(message().service(), connection());
}

bool EgoboardReadAdaptor::takeReadToken()
{
    if (!calledFromDBus())
        return true;
    const double elapsedSec = m_readClock.restart() / 1000.0;
    m_readTokens = qMin(kReadBurst, m_readTokens + elapsedSec * kReadPerSecond);
    if (m_readTokens < 1.0)
        return false;
    m_readTokens -= 1.0;
    return true;
}

QStringList EgoboardReadAdaptor::Search(const QString &query, int limit)
{
    if (!isCallerAuthorized()) {
        sendErrorReply(QDBusError::AccessDenied, QStringLiteral("Not authorized"));
        return {};
    }
    if (!takeReadToken()) {
        sendErrorReply(QDBusError::LimitsExceeded, QStringLiteral("Too many requests"));
        return {};
    }
    return m_service->Search(query, limit);
}

QStringList EgoboardReadAdaptor::SearchDetailed(const QString &query, int limit)
{
    if (!isCallerAuthorized()) {
        sendErrorReply(QDBusError::AccessDenied, QStringLiteral("Not authorized"));
        return {};
    }
    if (!takeReadToken()) {
        sendErrorReply(QDBusError::LimitsExceeded, QStringLiteral("Too many requests"));
        return {};
    }
    return m_service->SearchDetailed(query, limit);
}

QString EgoboardReadAdaptor::Preview(qint64 id)
{
    if (!isCallerAuthorized()) {
        sendErrorReply(QDBusError::AccessDenied, QStringLiteral("Not authorized"));
        return {};
    }
    if (!takeReadToken()) {
        sendErrorReply(QDBusError::LimitsExceeded, QStringLiteral("Too many requests"));
        return {};
    }
    return m_service->Preview(id);
}

int EgoboardReadAdaptor::Ping(int v)
{
    if (!isCallerAuthorized()) {
        sendErrorReply(QDBusError::AccessDenied, QStringLiteral("Not authorized"));
        return 0;
    }
    return m_service->Ping(v);
}

// --- org.egoboard.Egoboard.Control (control) --------------------------------

EgoboardControlAdaptor::EgoboardControlAdaptor(EgoboardDbusAdaptor *service)
    : QDBusAbstractAdaptor(service)
    , m_service(service)
{
}

bool EgoboardControlAdaptor::isCallerAuthorized() const
{
    if (!calledFromDBus())
        return true; // in-process wiring and tests
    const QString service = message().service();
    if (!sameUidCaller(service, connection()))
        return false;
    // Beyond same-UID: only the known automation clients may drive the
    // control interface, so a random same-UID process cannot paste, copy,
    // pin or delete entries.
    return EgoboardDbusAdaptor::isTrustedControlClient(
        callerExecutable(service, connection()));
}

bool EgoboardControlAdaptor::Paste(qint64 id)
{
    if (!isCallerAuthorized()) {
        sendErrorReply(QDBusError::AccessDenied, QStringLiteral("Not authorized"));
        return false;
    }
    return m_service->Paste(id);
}

bool EgoboardControlAdaptor::Copy(qint64 id)
{
    if (!isCallerAuthorized()) {
        sendErrorReply(QDBusError::AccessDenied, QStringLiteral("Not authorized"));
        return false;
    }
    return m_service->Copy(id);
}

bool EgoboardControlAdaptor::Pin(qint64 id, bool pinned)
{
    if (!isCallerAuthorized()) {
        sendErrorReply(QDBusError::AccessDenied, QStringLiteral("Not authorized"));
        return false;
    }
    return m_service->Pin(id, pinned);
}

bool EgoboardControlAdaptor::Delete(qint64 id)
{
    if (!isCallerAuthorized()) {
        sendErrorReply(QDBusError::AccessDenied, QStringLiteral("Not authorized"));
        return false;
    }
    return m_service->Delete(id);
}

bool EgoboardControlAdaptor::ShowWindow()
{
    if (!isCallerAuthorized()) {
        sendErrorReply(QDBusError::AccessDenied, QStringLiteral("Not authorized"));
        return false;
    }
    return m_service->ShowWindow();
}

bool EgoboardControlAdaptor::ShowQuickPaste()
{
    if (!isCallerAuthorized()) {
        sendErrorReply(QDBusError::AccessDenied, QStringLiteral("Not authorized"));
        return false;
    }
    return m_service->ShowQuickPaste();
}

void EgoboardControlAdaptor::ReportCursorPos(int x, int y)
{
    if (!isCallerAuthorized())
        return;
    m_service->ReportCursorPos(x, y);
}
