#include "EgoboardDbusAdaptor.h"

#include "IClipboardStorage.h"
#include "FilterSpec.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusError>
#include <QDBusMessage>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QVariantMap>

#include <climits>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

// Read calls (Search/SearchDetailed/Preview) from the session bus. KRunner
// queries on every keystroke, so the burst is generous; the sustained rate
// only stops a same-UID script from scraping the history in a tight loop.
constexpr double kReadBurst = 60.0;
constexpr double kReadPerSecond = 20.0;
// Search text is bounded before it reaches FTS.
constexpr int kMaxQueryChars = 256;

// Same-UID peer check shared by both interfaces. UID and PID come from ONE
// GetConnectionCredentials snapshot where the broker supports it, so the PID
// used for the executable lookup cannot belong to a different connection
// than the UID that was checked.
struct CallerCredentials {
    uint uid = 0;
    uint pid = 0;
};

CallerCredentials callerCredentials(const QString &service, const QDBusConnection &bus)
{
    CallerCredentials out;
    if (service.isEmpty())
        return out;
    QDBusConnectionInterface *iface = bus.interface();
    if (!iface)
        return out;
    const QDBusMessage reply = iface->callWithArgumentList(
        QDBus::Block, QStringLiteral("GetConnectionCredentials"), {QVariant(service)});
    if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty()) {
        const QVariantMap map = qdbus_cast<QVariantMap>(reply.arguments().constFirst());
        const auto uidIt = map.constFind(QStringLiteral("UnixUserID"));
        const auto pidIt = map.constFind(QStringLiteral("ProcessID"));
        if (uidIt != map.constEnd() && pidIt != map.constEnd()) {
            out.uid = uidIt->toUInt();
            out.pid = pidIt->toUInt();
            return out;
        }
    }
    // Broker without GetConnectionCredentials: the two separate calls.
    out.uid = iface->serviceUid(service);
    out.pid = iface->servicePid(service);
    return out;
}

const QStringList &systemInstallRoots()
{
    static const QStringList roots = {
        QStringLiteral("/usr/"),
        QStringLiteral("/opt/"),
        QStringLiteral("/snap/"),
        QStringLiteral("/nix/store/"),
        QStringLiteral("/var/lib/flatpak/"),
        QStringLiteral("/run/current-system/"),
    };
    return roots;
}

// Verify metadata of the executable inode itself via open()+fstat() (atomic
// with respect to path replacement between stat and use) and apply the pure
// ownership/writability policy. Root-owned + non-writable system binaries and
// our own non-group/other-writable binary pass; a writable binary or a
// user-owned replacement under a system path fails closed.
bool liveExecutableMetadataAllowed(const QString &canonicalPath)
{
    if (canonicalPath.isEmpty())
        return false;
    const QByteArray native = QFile::encodeName(canonicalPath);
    const int fd = ::open(native.constData(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return false;
    struct stat st {};
    const int rc = ::fstat(fd, &st);
    ::close(fd);
    if (rc != 0)
        return false;
    return EgoboardDbusAdaptor::isTrustedExecutableStat(
        canonicalPath, quint32(st.st_uid), S_ISREG(st.st_mode),
        (st.st_mode & (S_IWGRP | S_IWOTH)) != 0);
}

// The caller's process executable (/proc/<pid>/exe), empty when it cannot be
// determined. The /proc/<pid> directory is pinned by fd before the exe link
// is read: the kernel keeps the task alive for the fd's lifetime, so the
// readlink can never resolve through a recycled PID to a different process.
QString callerExecutable(uint pid)
{
    if (!pid)
        return {};
    const QByteArray procPath = QByteArrayLiteral("/proc/") + QByteArray::number(pid);
    const int dir = ::open(procPath.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dir < 0)
        return {};
    char buffer[PATH_MAX];
    const ssize_t length = ::readlinkat(dir, "exe", buffer, sizeof(buffer) - 1);
    ::close(dir);
    if (length <= 0)
        return {};
    return QFile::decodeName(QByteArray(buffer, int(length)));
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
    // Trusted automation clients: KRunner's per-match actions, KWin
    // scripting (ReportCursorPos) and a second egoboard instance (the
    // ShowWindow activation fallback), resolved from the caller's
    // /proc/<pid>/exe. The basename alone is not enough: a same-UID attacker
    // can copy any binary to /tmp/egoboard or /tmp/krunner and the basename
    // would match, so the canonical path must also be trusted.
    // Rejected: relative paths, world-writable temp locations (/tmp, /dev/shm,
    // /run/user), the home directory (user-writable), deleted executables
    // ("(deleted)" suffix) and anything outside the system install roots.
    // Allowed: system installs (package-manager / Nix-store / Flatpak paths)
    // and the running egoboard binary itself (development builds live in the home
    // directory, so path equality with our own executable is the dev case).
    if (executablePath.isEmpty())
        return false;
    if (executablePath.contains(QLatin1String("(deleted)")))
        return false;
    const QFileInfo info(executablePath);
    if (!info.isAbsolute())
        return false;
    const QString resolved = info.canonicalFilePath().isEmpty()
        ? executablePath
        : info.canonicalFilePath();
    static const QStringList automation = {
        QStringLiteral("krunner"),
        QStringLiteral("kwin_wayland"),
        QStringLiteral("kwin_x11"),
        QStringLiteral("kwin"),
    };
    const QStringList &systemRoots = systemInstallRoots();
    static const QStringList tempRoots = {
        QStringLiteral("/tmp/"),
        QStringLiteral("/dev/shm/"),
        QStringLiteral("/run/user/"),
    };
    const QString base = QFileInfo(resolved).fileName();
    if (base == QLatin1String("egoboard")) {
        const QString own = QFileInfo(QCoreApplication::applicationFilePath())
                                .canonicalFilePath();
        if (!own.isEmpty() && resolved == own)
            return true;
        for (const QString &root : systemRoots) {
            if (resolved.startsWith(root))
                return true;
        }
        return false;
    }
    if (!automation.contains(base))
        return false;
    for (const QString &temp : tempRoots) {
        if (resolved.startsWith(temp) || resolved == temp.mid(0, temp.size() - 1))
            return false;
    }
    const QString home = QDir::homePath();
    if (!home.isEmpty() && (resolved == home || resolved.startsWith(home + QLatin1Char('/'))))
        return false;
    for (const QString &root : systemRoots) {
        if (resolved.startsWith(root))
            return true;
    }
    return false;
}

bool EgoboardDbusAdaptor::isTrustedExecutableStat(const QString &canonicalPath,
                                                  quint32 ownerId, bool regularFile,
                                                  bool groupOrOtherWritable)
{
    if (canonicalPath.isEmpty() || !regularFile || groupOrOtherWritable)
        return false;
    const QString own = QFileInfo(QCoreApplication::applicationFilePath())
                            .canonicalFilePath();
    if (!own.isEmpty() && canonicalPath == own)
        return true; // our own running binary (dev build may be user-owned)
    for (const QString &root : systemInstallRoots()) {
        if (canonicalPath.startsWith(root))
            return ownerId == 0; // system installs must be root-owned
    }
    return false;
}

bool EgoboardDbusAdaptor::controlMethodAllowed(const QString &methodName,
                                               const QString &executablePath)
{
    if (!isTrustedControlClient(executablePath))
        return false;
    const QString base = QFileInfo(executablePath).fileName();
    // KWin only needs to report the cursor position back. Its scripting
    // interface is reachable by any same-UID process, so letting the KWin
    // process invoke the mutating/window methods would be a confused-deputy
    // bypass of the client allowlist.
    if (base == QLatin1String("kwin")
        || base == QLatin1String("kwin_wayland")
        || base == QLatin1String("kwin_x11")) {
        return methodName == QLatin1String("ReportCursorPos");
    }
    // KRunner is equally scriptable (any runner plugin runs inside it), so it
    // is scoped to exactly the per-match actions it ships: Paste, Copy, Pin
    // and Delete. The window-raising methods stay reserved for a second
    // egoboard instance.
    if (base == QLatin1String("krunner")) {
        return methodName == QLatin1String("Paste")
            || methodName == QLatin1String("Copy")
            || methodName == QLatin1String("Pin")
            || methodName == QLatin1String("Delete");
    }
    return true; // our own binary (second-instance activation, dev builds)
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
    return callerCredentials(message().service(), connection()).uid == uint(::getuid());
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
    const QDBusMessage current = message();
    const QString service = current.service();
    // One credentials snapshot: the UID check and the executable lookup
    // below describe the same connection (see callerCredentials).
    const CallerCredentials creds = callerCredentials(service, connection());
    if (creds.uid != uint(::getuid()))
        return false;
    // Beyond same-UID: only the known automation clients may drive the
    // control interface, and each client is scoped to the methods it actually
    // needs (KWin: cursor reports; KRunner: its per-match actions). Also
    // verify the executable inode's ownership and write bits via
    // open()+fstat(), not path text alone.
    const QString rawExe = callerExecutable(creds.pid);
    if (rawExe.isEmpty())
        return false;
    const QFileInfo info(rawExe);
    const QString canonical =
        info.canonicalFilePath().isEmpty() ? rawExe : info.canonicalFilePath();
    return EgoboardDbusAdaptor::controlMethodAllowed(current.member(), canonical)
        && liveExecutableMetadataAllowed(canonical);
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
