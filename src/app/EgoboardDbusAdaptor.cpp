#include "EgoboardDbusAdaptor.h"

#include "IClipboardStorage.h"
#include "FilterSpec.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusError>
#include <QDBusMessage>

#include <unistd.h>

namespace {

// Read calls (Search/SearchDetailed/Preview) from the session bus. KRunner
// queries on every keystroke, so the burst is generous; the sustained rate
// only stops a same-UID script from scraping the history in a tight loop.
constexpr double kReadBurst = 60.0;
constexpr double kReadPerSecond = 20.0;
// Search text is bounded before it reaches FTS.
constexpr int kMaxQueryChars = 256;

} // namespace

EgoboardDbusAdaptor::EgoboardDbusAdaptor(IClipboardStorage *storage, QObject *parent)
    : QObject(parent)
    , m_storage(storage)
    , m_readTokens(kReadBurst)
{
    m_readClock.start();
}

bool EgoboardDbusAdaptor::takeReadToken()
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

bool EgoboardDbusAdaptor::registerService()
{
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return false;
    if (!bus.registerService(QStringLiteral("org.egoboard.Egoboard")))
        return false;
    // Only Q_SCRIPTABLE slots are exported, and no signals: the internal
    // paste/pin/delete signals are wired in-process and never go on the bus.
    bus.registerObject(QStringLiteral("/org/egoboard/Egoboard"), this,
                       QDBusConnection::ExportScriptableSlots);
    return true;
}

bool EgoboardDbusAdaptor::isCallerAuthorized() const
{
    if (!calledFromDBus())
        return true;
    const QString service = message().service();
    if (service.isEmpty())
        return false;
    QDBusConnection bus = connection();
    QDBusConnectionInterface *iface = bus.interface();
    if (!iface)
        return false;
    const uint callerUid = iface->serviceUid(service);
    return callerUid == uint(::getuid());
}

QStringList EgoboardDbusAdaptor::Search(const QString &query, int limit)
{
    QStringList out;
    if (!m_storage) return out;
    if (!isCallerAuthorized()) {
        sendErrorReply(QDBusError::AccessDenied, QStringLiteral("Not authorized"));
        return out;
    }
    if (!takeReadToken()) {
        sendErrorReply(QDBusError::LimitsExceeded, QStringLiteral("Too many requests"));
        return out;
    }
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
    if (!isCallerAuthorized()) {
        sendErrorReply(QDBusError::AccessDenied, QStringLiteral("Not authorized"));
        return out;
    }
    if (!takeReadToken()) {
        sendErrorReply(QDBusError::LimitsExceeded, QStringLiteral("Too many requests"));
        return out;
    }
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
    if (!isCallerAuthorized()) {
        sendErrorReply(QDBusError::AccessDenied, QStringLiteral("Not authorized"));
        return {};
    }
    if (!takeReadToken()) {
        sendErrorReply(QDBusError::LimitsExceeded, QStringLiteral("Too many requests"));
        return {};
    }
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
    if (!isCallerAuthorized()) {
        sendErrorReply(QDBusError::AccessDenied, QStringLiteral("Not authorized"));
        return false;
    }
    if (!entryExists(id))
        return false;
    // ApplicationContext re-checks fetchFull() when handling the queued signal
    // so a row removed immediately after this check still cannot be pasted.
    emit pasteRequested(id);
    return true;
}

bool EgoboardDbusAdaptor::Copy(qint64 id)
{
    if (!isCallerAuthorized()) {
        sendErrorReply(QDBusError::AccessDenied, QStringLiteral("Not authorized"));
        return false;
    }
    if (!entryExists(id))
        return false;
    emit copyRequested(id);
    return true;
}

bool EgoboardDbusAdaptor::Pin(qint64 id, bool pinned)
{
    if (!isCallerAuthorized()) {
        sendErrorReply(QDBusError::AccessDenied, QStringLiteral("Not authorized"));
        return false;
    }
    if (!entryExists(id))
        return false;
    emit pinRequested(id, pinned);
    return true;
}

bool EgoboardDbusAdaptor::Delete(qint64 id)
{
    if (!isCallerAuthorized()) {
        sendErrorReply(QDBusError::AccessDenied, QStringLiteral("Not authorized"));
        return false;
    }
    if (!entryExists(id))
        return false;
    emit deleteRequested(id);
    return true;
}

bool EgoboardDbusAdaptor::ShowWindow()
{
    if (!isCallerAuthorized()) {
        sendErrorReply(QDBusError::AccessDenied, QStringLiteral("Not authorized"));
        return false;
    }
    emit showWindowRequested();
    return true;
}

bool EgoboardDbusAdaptor::ShowQuickPaste()
{
    if (!isCallerAuthorized()) {
        sendErrorReply(QDBusError::AccessDenied, QStringLiteral("Not authorized"));
        return false;
    }
    emit showQuickPasteRequested();
    return true;
}

void EgoboardDbusAdaptor::ReportCursorPos(int x, int y)
{
    if (!isCallerAuthorized())
        return;
    emit cursorPosReported(x, y);
}
