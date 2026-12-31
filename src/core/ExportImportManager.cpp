#include "ExportImportManager.h"

#include "ContentType.h"
#include "SensitiveDataDetector.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QIODevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaType>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSqlError>
#include <QSqlQuery>
#include <QSet>
#include <QStandardPaths>
#include <QUrl>

#include <algorithm>
#include <atomic>
#include <climits>
#include <cmath>
#include <functional>
#include <limits>
#include <queue>
#include <utility>
#include <vector>

#include <zlib.h>

namespace {

// Automatic backups: egoboard-backup-20260918-034512.json (name order is
// chronological, which is what pruning relies on).
constexpr auto kBackupPrefix = "egoboard-backup-";

// JSON numbers are doubles; converting an out-of-range value to qint64 is
// undefined behaviour. Clamp in double space before the cast (same policy as
// the entry timestamp/size fields).
qint64 clampedJsonInt64(const QJsonValue &value)
{
    const double raw = value.toDouble(0.0);
    if (!std::isfinite(raw))
        return 0;
    constexpr double kLimit = 9.0e15;
    if (raw >= kLimit)
        return qint64(kLimit);
    if (raw <= -kLimit)
        return qint64(-kLimit);
    return qint64(raw);
}

// Filename-safe prefix for image export: imported exports may carry a
// non-hex historical hash, which must never contribute path separators or
// dots. Hyphens/underscores stay allowed so pre-existing names are stable.
QString safeHashPrefix(const QByteArray &hash)
{
    QString out;
    out.reserve(8);
    for (const QChar c : QString::fromLatin1(hash.left(8))) {
        if (c.isLetterOrNumber() || c == QLatin1Char('-') || c == QLatin1Char('_'))
            out.append(c);
        if (out.size() >= 8)
            break;
    }
    return out.isEmpty() ? QStringLiteral("nohash") : out;
}

QString safeExtension(const QString &extension)
{
    QString out;
    for (const QChar c : extension.trimmed().toLower()) {
        if (c.isLetterOrNumber() && out.size() < 8)
            out.append(c);
    }
    return out.isEmpty() ? QStringLiteral("png") : out;
}

// One list line for an imported entry, matching the capture previews.
QString singleLinePreview(const QString &text, int maxLength = 180)
{
    QString line = text.simplified();
    if (line.size() > maxLength)
        line = line.left(maxLength - 1) + QChar(0x2026);
    return line;
}

// --- helpers for the reading formats (CSV / Markdown / HTML) -----------------

bool writeTextFile(const QString &path, const QString &content, QString *error)
{
    // Write to a temporary file and rename only after a full write: a
    // disk-full or interrupted export must not leave a truncated file that
    // looks valid (and could later wipe history on an Overwrite import).
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error)
            *error = QObject::tr("Cannot write %1: %2").arg(path, file.errorString());
        return false;
    }
    // Exports can hold passwords: 0600 goes on the temp handle before the
    // first byte, so the complete file is never world-readable, not even
    // between commit and a later chmod.
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    const QByteArray payload = content.toUtf8();
    if (file.write(payload) != payload.size()) {
        file.cancelWriting();
        if (error)
            *error = QObject::tr("Write to %1 failed: %2").arg(path, file.errorString());
        return false;
    }
    if (!file.commit()) {
        if (error)
            *error = QObject::tr("Cannot write %1: %2").arg(path, file.errorString());
        return false;
    }
    return true;
}

// RFC 4180: quote when the field holds a delimiter, a quote or a line break.
QString csvField(const QString &value)
{
    if (!value.contains(QLatin1Char(',')) && !value.contains(QLatin1Char('"'))
        && !value.contains(QLatin1Char('\n')) && !value.contains(QLatin1Char('\r')))
        return value;
    QString quoted = value;
    quoted.replace(QLatin1Char('"'), QStringLiteral("\"\""));
    return QLatin1Char('"') + quoted + QLatin1Char('"');
}

// CSV formula-injection guard (security hardening): clipboard text can be
// attacker-influenced, and a spreadsheet application opening the export
// evaluates cells that begin with '=' or '@', and with '+' or '-' when not
// followed by a digit, as formulas (classic DDE/WEBSERVICE exfiltration
// payload). A leading space neutralizes the formula while leaving the
// content readable; regular numbers (-5, +2.5) and prose are untouched.
QString csvSafeField(const QString &value)
{
    // Only the very first character can trigger formula evaluation.
    const QChar c = value.isEmpty() ? QChar() : value.front();
    const bool nextIsDigit = value.size() > 1 && value.at(1).isDigit();
    if (c == QLatin1Char('=') || c == QLatin1Char('@') || c == QLatin1Char('\t')
        || ((c == QLatin1Char('+') || c == QLatin1Char('-')) && !nextIsDigit))
        return QLatin1Char(' ') + value;
    return value;
}

// csvField with the formula-injection guard applied: the user-data columns
// (source app/window, tags, text) come from clipboard content, so they get
// both treatments; app-controlled columns (ISO timestamp, type tag) skip it.
QString csvSafeQuotedField(const QString &value)
{
    return csvField(csvSafeField(value));
}

QString htmlEscaped(const QString &value)
{
    QString out = value;
    out.replace(QLatin1Char('&'), QStringLiteral("&amp;"));
    out.replace(QLatin1Char('<'), QStringLiteral("&lt;"));
    out.replace(QLatin1Char('>'), QStringLiteral("&gt;"));
    out.replace(QLatin1Char('"'), QStringLiteral("&quot;"));
    return out;
}

// A fence long enough to survive any backtick run inside the block.
QString markdownFence(const QString &text)
{
    int longest = 0;
    int current = 0;
    for (const QChar c : text) {
        current = c == QLatin1Char('`') ? current + 1 : 0;
        longest = qMax(longest, current);
    }
    return QString(QLatin1Char('`')).repeated(qMax(3, longest + 1));
}

// Metadata lines (source app, window title, tags) come from other
// applications — a window title is attacker-influenceable web content — and
// must not inject headings, links or inline HTML into a rendered Markdown
// export: one line, no control characters, HTML-escaped angle brackets and
// ampersands, backslash-escaped Markdown active characters.
QString markdownSafeMetadata(const QString &value)
{
    const QString line = value.simplified().left(512);
    QString out;
    out.reserve(line.size());
    for (const QChar c : line) {
        switch (c.unicode()) {
        case '<': out += QStringLiteral("&lt;"); break;
        case '>': out += QStringLiteral("&gt;"); break;
        case '&': out += QStringLiteral("&amp;"); break;
        case '[': case ']': case '`': case '*': case '_':
            out += QLatin1Char('\\');
            out += c;
            break;
        default: out += c; break;
        }
    }
    return out;
}

QStringList backupFiles(const QString &folder)
{
    QDir dir(folder);
    QStringList names;
    const QString prefix = QString::fromLatin1(kBackupPrefix);
    for (const QString &name : dir.entryList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot,
                                             QDir::Name)) {
        if (!name.startsWith(prefix))
            continue;
        const QFileInfo info(dir.filePath(name));
        if (info.isSymLink())
            continue;
        if ((info.isFile() && (info.suffix() == QLatin1String("json")
                               || info.suffix().compare(QLatin1String("zip"),
                                                        Qt::CaseInsensitive) == 0))
            || (info.isDir() && info.suffix() == QLatin1String("backup")))
            names.append(name);
    }
    QStringList paths;
    paths.reserve(names.size());
    for (const QString &name : names)
        paths << dir.absoluteFilePath(name);
    return paths; // ascending by name == oldest first
}

ContentType typeFromTag(const QString &tag)
{
    if (tag == QLatin1String("richtext"))
        return ContentType::RichText;
    if (tag == QLatin1String("image"))
        return ContentType::Image;
    if (tag == QLatin1String("files"))
        return ContentType::Files;
    return ContentType::Text;
}

QSet<qint64> descendantGroupIds(const QVector<BookmarkGroup> &allGroups, qint64 rootId)
{
    QSet<qint64> result;
    result.reserve(allGroups.size());
    result.insert(rootId);
    QHash<qint64, QVector<qint64>> childrenByParent;
    childrenByParent.reserve(allGroups.size());
    for (const BookmarkGroup &group : allGroups) {
        if (group.parentId != 0)
            childrenByParent[group.parentId].append(group.id);
    }
    QList<qint64> pending;
    pending.reserve(allGroups.size());
    if (rootId == 0) {
        for (const BookmarkGroup &group : allGroups) {
            if (group.parentId == 0 && !result.contains(group.id)) {
                result.insert(group.id);
                pending.append(group.id);
            }
        }
    } else {
        pending.append(rootId);
    }
    for (qsizetype next = 0; next < pending.size(); ++next) {
        const auto children = childrenByParent.constFind(pending.at(next));
        if (children == childrenByParent.cend())
            continue;
        for (const qint64 childId : children.value()) {
            if (result.contains(childId))
                continue; // also terminates safely if malformed input cycles
            result.insert(childId);
            pending.append(childId);
        }
    }
    return result;
}

// --- image export (U17) ------------------------------------------------------

// One streamed batch: small enough to keep a progress dialog responsive
// between batches and to bound memory no matter how large the history grows.
constexpr int kImageExportPageSize = 200;
// Suffix attempts before giving up (row ids make true collisions impossible;
// this only guards pathological pre-existing directory content).
constexpr int kImageExportNameAttempts = 1000;

// Deterministic, collision-safe base name: capture time + row id + content
// hash prefix. The id alone already guarantees uniqueness within a database;
// the timestamp keeps folder listings chronological and the hash prefix makes
// identical re-exports recognizable.
QString imageFileBaseName(const ClipboardRecord &record)
{
    const QString stamp = QDateTime::fromMSecsSinceEpoch(record.timestamp)
                              .toString(QStringLiteral("yyyyMMdd-HHmmss-zzz"));
    const QString hash = safeHashPrefix(record.hash);
    return QStringLiteral("egoboard-%1-%2-%3").arg(stamp).arg(record.id).arg(hash);
}

QString imageScopeName(ExportImportManager::ImageExportRequest::Scope scope)
{
    using Scope = ExportImportManager::ImageExportRequest::Scope;
    switch (scope) {
    case Scope::Selection:
        return QStringLiteral("selection");
    case Scope::CurrentFilter:
        return QStringLiteral("filter");
    case Scope::PinnedOnly:
        return QStringLiteral("pinned");
    case Scope::GroupSubtree:
        return QStringLiteral("group");
    case Scope::Everything:
        break;
    }
    return QStringLiteral("everything");
}

} // namespace

// --- CopyQ `.cpq` parsing (P2-C) ------------------------------------------------
// Mirrors upstream CopyQ `src/item/serialize.cpp` (decompressMime/idToMime,
// deserializeDataV2 + the deprecated v1 branch) and
// `src/gui/mainwindow.cpp` (exportDataV4/importDataV4 header + tab layout).
// QtCore-only: plain file read, no new dependency, never touches a running
// CopyQ instance. Encrypted v5 (password-derived QCA key) is refused with a
// precise note instead of a speculative parse.
namespace CopyQImport {

constexpr int kMaxItems = 100000; // upstream MAX_ITEMS
constexpr int kMaxTabs = 1000;
constexpr int kMaxFormatsPerItem = 256;
constexpr qint64 kMaxPayloadBytes = 32LL * 1024 * 1024;
constexpr qint64 kMaxFileBytes = 512LL * 1024 * 1024;
constexpr int kMaxTextChars = 1024 * 1024;
constexpr int kMaxBlobBytes = 10 * 1024 * 1024;
// Per-format qCompress header ceiling. qUncompress itself ignores a lying
// header and grows to the real stream size, so decompression below uses a
// bounded inflate loop that never writes past maxOutputBytes.
constexpr qint64 kMaxUncompressedBytes = 32LL * 1024 * 1024;
// Aggregate uncompressed budget retained per item: without it 256 distinct
// MIME keys each decompressing up to 32 MiB would retain ~8 GiB for ONE item.
constexpr qint64 kMaxItemRetainedBytes = 32LL * 1024 * 1024;
// Bounded QDataStream QVariant reader budgets (never call in >> QVariant /
// in >> QVariantMap on untrusted bytes: deep nesting overflows the stack and
// Qt's associative loader can restore status Ok after an inner failure).
constexpr int kMaxVariantDepth = 8;
constexpr quint32 kMaxVariantMapKeys = 1024;
constexpr quint32 kMaxVariantListItems = 4096;
constexpr quint32 kMaxStringListItems = 4096;
constexpr qint64 kMaxMetaStringBytes = 1024 * 1024;
constexpr qint64 kMaxMetaKeyBytes = 16384;

// Reads a Qt length-prefixed QByteArray/QString only after validating the
// declared length against both the caller's cap and the bytes actually left
// in the stream. QDataStream's own operators allocate from the prefix before
// checking the device, so a tiny crafted CopyQ file could announce gigabytes.
bool readBoundedBytes(QDataStream *stream, qint64 capBytes, QByteArray *out)
{
    quint32 length = 0;
    *stream >> length;
    if (stream->status() != QDataStream::Ok)
        return false;
    if (length == 0xffffffffu) { // Qt null QByteArray
        out->clear();
        return true;
    }
    if (qint64(length) > capBytes) {
        stream->setStatus(QDataStream::ReadCorruptData);
        return false;
    }
    QIODevice *device = stream->device();
    if (device && !device->isSequential() && qint64(length) > device->bytesAvailable()) {
        stream->setStatus(QDataStream::ReadPastEnd);
        return false;
    }
    QByteArray bytes;
    bytes.resize(qsizetype(length));
    if (length > 0) {
        const int got = stream->readRawData(bytes.data(), int(length));
        if (got != int(length)) {
            stream->setStatus(QDataStream::ReadPastEnd);
            return false;
        }
    }
    *out = bytes;
    return true;
}

bool readBoundedString(QDataStream *stream, qint64 capBytes, QString *out)
{
    QByteArray raw;
    if (!readBoundedBytes(stream, capBytes, &raw))
        return false;
    if (raw.size() % 2 != 0) {
        stream->setStatus(QDataStream::ReadCorruptData);
        return false;
    }
    // Re-frame the already bounded bytes with the length prefix QDataStream
    // expects and decode through it, so byte order/version follow the outer
    // stream exactly. The allocation is bounded by capBytes either way.
    QByteArray framed;
    framed.reserve(4 + raw.size());
    {
        QDataStream prefix(&framed, QIODevice::WriteOnly);
        prefix.setVersion(stream->version());
        prefix.setByteOrder(stream->byteOrder());
        prefix << quint32(raw.size());
    }
    framed.append(raw);
    QDataStream inner(framed);
    inner.setVersion(stream->version());
    inner.setByteOrder(stream->byteOrder());
    inner.setFloatingPointPrecision(stream->floatingPointPrecision());
    QString decoded;
    inner >> decoded;
    if (inner.status() != QDataStream::Ok) {
        stream->setStatus(QDataStream::ReadCorruptData);
        return false;
    }
    *out = decoded;
    return true;
}

// Reads the qCompress header (4-byte big-endian expected size) and refuses
// payloads that announce an expansion past the cap. Malformed/short payloads
// are rejected too. This check alone is NOT enough: qUncompress also ignores
// the header when the stream is larger, which boundedUncompress below caps.
bool announcedUncompressedSizeWithinCap(const QByteArray &payload)
{
    if (payload.size() < 4)
        return false;
    const quint32 expected = (quint32(quint8(payload.at(0))) << 24)
        | (quint32(quint8(payload.at(1))) << 16)
        | (quint32(quint8(payload.at(2))) << 8)
        | quint32(quint8(payload.at(3)));
    return qint64(expected) <= kMaxUncompressedBytes;
}

enum class InflateResult { Ok, TooLarge, Corrupt };

// Hard-capped zlib inflate on the stream after qCompress's 4-byte header.
// Stops as soon as output would exceed maxOutputBytes, so neither an honest
// big header nor a lying small header can balloon memory past the budget.
InflateResult boundedUncompress(const QByteArray &payload, qint64 maxOutputBytes, QByteArray *out)
{
    if (!out || payload.size() < 5 || maxOutputBytes <= 0)
        return InflateResult::Corrupt;
    out->clear();
    z_stream zs{};
    zs.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(payload.constData() + 4));
    zs.avail_in = uInt(payload.size() - 4);
    if (inflateInit(&zs) != Z_OK)
        return InflateResult::Corrupt;

    InflateResult result = InflateResult::Ok;
    char chunk[64 * 1024];
    for (;;) {
        zs.next_out = reinterpret_cast<Bytef *>(chunk);
        zs.avail_out = uInt(sizeof(chunk));
        const int ret = inflate(&zs, Z_NO_FLUSH);
        const qsizetype produced = qsizetype(sizeof(chunk) - zs.avail_out);
        if (ret != Z_OK && ret != Z_STREAM_END) {
            result = InflateResult::Corrupt;
            break;
        }
        if (produced > 0) {
            if (qint64(out->size()) + produced > maxOutputBytes) {
                result = InflateResult::TooLarge;
                break;
            }
            out->append(chunk, produced);
        }
        if (ret == Z_STREAM_END)
            break; // complete zlib stream including Adler-32 verified by inflate
        if (produced == 0 && zs.avail_in == 0) {
            result = InflateResult::Corrupt; // truncated stream cannot progress
            break;
        }
    }
    inflateEnd(&zs);
    if (result != InflateResult::Ok)
        out->clear();
    return result;
}

// The only MIME formats toRecord() below can turn into a history entry.
// CopyQ items also carry notes, window titles and arbitrary custom MIME keys;
// consuming their bytes without decompressing or storing them keeps each
// item bounded to the formats actually used.
bool isRetainedCopyQMime(const QString &mime)
{
    return mime == QLatin1String("text/plain")
        || mime == QLatin1String("text/plain;charset=utf-8")
        || mime == QLatin1String("text/html")
        || mime == QLatin1String("text/uri-list")
        || mime.startsWith(QLatin1String("image/"));
}

// Bounded QDataStream QVariant reader for CopyQ v3/v4 metadata at Qt_4_7.
// Wire layout verified against Qt 6: `quint32 typeTag` + `quint8 isNull` +
// type payload (payload bytes are present even for null QVariants). Every
// string/byte-array length is checked against bytesAvailable() before any
// allocation, every container count is bounded by both a constant cap and
// remaining device bytes, and recursion stops at kMaxVariantDepth. Unknown
// type tags fail closed instead of desyncing the stream.
bool readBoundedVariant(QDataStream *stream, QVariant *out, int depth, QString *error)
{
    if (depth > kMaxVariantDepth) {
        stream->setStatus(QDataStream::ReadCorruptData);
        if (error && error->isEmpty())
            *error = QObject::tr("Corrupt CopyQ export: metadata nesting is too deep.");
        return false;
    }
    quint32 typeId = 0;
    qint8 isNull = 0;
    *stream >> typeId >> isNull;
    Q_UNUSED(isNull);
    if (stream->status() != QDataStream::Ok)
        return false;

    const auto failValue = [stream, error]() {
        stream->setStatus(QDataStream::ReadCorruptData);
        if (error && error->isEmpty())
            *error = QObject::tr("Corrupt CopyQ export: unsupported metadata value.");
        return false;
    };
    const auto bytesLeft = [stream]() -> qint64 {
        QIODevice *device = stream->device();
        return device ? qMax<qint64>(0, device->bytesAvailable()) : 0;
    };
    const auto hasBytes = [bytesLeft](int n) -> bool {
        return bytesLeft() >= n;
    };
    const auto containerCountOk = [stream, bytesLeft](quint32 count, quint32 cap,
                                                     quint64 minBytesPerItem) -> bool {
        if (count > cap || quint64(count) * minBytesPerItem > quint64(bytesLeft())) {
            stream->setStatus(QDataStream::ReadCorruptData);
            return false;
        }
        return true;
    };

    switch (typeId) {
    case 0: { // invalid QVariant(): 4-byte trailing sentinel in Qt_4_7
        quint32 sentinel = 0;
        if (!hasBytes(4)) {
            stream->setStatus(QDataStream::ReadPastEnd);
            return false;
        }
        *stream >> sentinel;
        if (stream->status() != QDataStream::Ok)
            return false;
        if (out)
            *out = QVariant();
        return true;
    }
    case QMetaType::Bool: {
        qint8 v = 0;
        if (!hasBytes(1)) {
            stream->setStatus(QDataStream::ReadPastEnd);
            return false;
        }
        *stream >> v;
        if (out)
            *out = QVariant(v != 0);
        break;
    }
    case QMetaType::Int: {
        qint32 v = 0;
        if (!hasBytes(4)) {
            stream->setStatus(QDataStream::ReadPastEnd);
            return false;
        }
        *stream >> v;
        if (out)
            *out = QVariant(v);
        break;
    }
    case QMetaType::UInt: {
        quint32 v = 0;
        if (!hasBytes(4)) {
            stream->setStatus(QDataStream::ReadPastEnd);
            return false;
        }
        *stream >> v;
        if (out)
            *out = QVariant(v);
        break;
    }
    case QMetaType::LongLong: {
        qint64 v = 0;
        if (!hasBytes(8)) {
            stream->setStatus(QDataStream::ReadPastEnd);
            return false;
        }
        *stream >> v;
        if (out)
            *out = QVariant(v);
        break;
    }
    case QMetaType::ULongLong: {
        quint64 v = 0;
        if (!hasBytes(8)) {
            stream->setStatus(QDataStream::ReadPastEnd);
            return false;
        }
        *stream >> v;
        if (out)
            *out = QVariant(v);
        break;
    }
    case QMetaType::Double:
    case 0x87: { // QDataStream Qt_4_7 float tag (0x87) also writes an 8-byte double
        double v = 0.0;
        if (!hasBytes(8)) {
            stream->setStatus(QDataStream::ReadPastEnd);
            return false;
        }
        *stream >> v;
        if (out)
            *out = QVariant(v);
        break;
    }
    case QMetaType::QChar: {
        quint16 v = 0;
        if (!hasBytes(2)) {
            stream->setStatus(QDataStream::ReadPastEnd);
            return false;
        }
        *stream >> v;
        if (out)
            *out = QVariant(QChar(v));
        break;
    }
    case QMetaType::QString: {
        QString s;
        if (!readBoundedString(stream, kMaxMetaStringBytes, &s)) {
            if (error && error->isEmpty())
                *error = QObject::tr("Corrupt CopyQ export: invalid metadata string.");
            return false;
        }
        if (out)
            *out = s;
        break;
    }
    case QMetaType::QByteArray:
    case QMetaType::QUrl: { // QUrl at Qt_4_7 also writes length-prefixed bytes
        QByteArray b;
        const qint64 cap = qMin<qint64>(bytesLeft(), kMaxFileBytes);
        if (!readBoundedBytes(stream, cap, &b)) {
            if (error && error->isEmpty())
                *error = QObject::tr("Corrupt CopyQ export: invalid metadata bytes.");
            return false;
        }
        if (out)
            *out = b;
        break;
    }
    case QMetaType::QStringList: {
        quint32 count = 0;
        *stream >> count;
        if (stream->status() != QDataStream::Ok)
            return false;
        if (!containerCountOk(count, kMaxStringListItems, 4)) {
            if (error && error->isEmpty())
                *error = QObject::tr("Corrupt CopyQ export: too many strings in metadata.");
            return false;
        }
        QStringList list;
        for (quint32 i = 0; i < count; ++i) {
            QString item;
            if (!readBoundedString(stream, kMaxMetaStringBytes, &item)) {
                if (error && error->isEmpty())
                    *error = QObject::tr("Corrupt CopyQ export: invalid metadata string list.");
                return false;
            }
            if (out)
                list.append(item);
        }
        if (out)
            *out = list;
        break;
    }
    case QMetaType::QVariantList: {
        quint32 count = 0;
        *stream >> count;
        if (stream->status() != QDataStream::Ok)
            return false;
        if (!containerCountOk(count, kMaxVariantListItems, 5)) {
            if (error && error->isEmpty())
                *error = QObject::tr("Corrupt CopyQ export: too many items in metadata list.");
            return false;
        }
        QVariantList list;
        for (quint32 i = 0; i < count; ++i) {
            QVariant item;
            if (!readBoundedVariant(stream, out ? &item : nullptr, depth + 1, error))
                return false;
            if (out)
                list.append(item);
        }
        if (out)
            *out = list;
        break;
    }
    case QMetaType::QVariantMap: {
        quint32 count = 0;
        *stream >> count;
        if (stream->status() != QDataStream::Ok)
            return false;
        if (!containerCountOk(count, kMaxVariantMapKeys, 9)) {
            if (error && error->isEmpty())
                *error = QObject::tr("Corrupt CopyQ export: too many keys in metadata map.");
            return false;
        }
        QVariantMap map;
        for (quint32 i = 0; i < count; ++i) {
            QString key;
            if (!readBoundedString(stream, kMaxMetaKeyBytes, &key)) {
                if (error && error->isEmpty())
                    *error = QObject::tr("Corrupt CopyQ export: invalid metadata key.");
                return false;
            }
            QVariant value;
            if (!readBoundedVariant(stream, out ? &value : nullptr, depth + 1, error))
                return false;
            if (out)
                map.insert(key, value);
        }
        if (out)
            *out = map;
        break;
    }
    default:
        return failValue();
    }
    return stream->status() == QDataStream::Ok;
}

// Reads a top-level QVariantMap from a QDataStream (which is serialized as
// `quint32 entryCount` followed by `QString key` + `QVariant value` pairs,
// without an outer QVariant type tag).
bool readBoundedVariantMap(QDataStream *stream, QVariantMap *out, QString *error)
{
    quint32 count = 0;
    *stream >> count;
    if (stream->status() != QDataStream::Ok) {
        if (error && error->isEmpty())
            *error = QObject::tr("Corrupt CopyQ export: cannot read metadata map.");
        return false;
    }
    QIODevice *device = stream->device();
    const quint64 left = device ? quint64(qMax<qint64>(0, device->bytesAvailable())) : 0;
    if (count > kMaxVariantMapKeys || quint64(count) * 9ULL > left) {
        stream->setStatus(QDataStream::ReadCorruptData);
        if (error && error->isEmpty())
            *error = QObject::tr("Corrupt CopyQ export: invalid metadata map size.");
        return false;
    }
    QVariantMap map;
    for (quint32 i = 0; i < count; ++i) {
        QString key;
        if (!readBoundedString(stream, kMaxMetaKeyBytes, &key)) {
            if (error && error->isEmpty())
                *error = QObject::tr("Corrupt CopyQ export: invalid metadata key.");
            return false;
        }
        QVariant value;
        if (!readBoundedVariant(stream, &value, 1, error))
            return false;
        map.insert(key, value);
    }
    if (out)
        *out = map;
    return true;
}

QString decompressMime(const QString &compressed, bool *ok)
{
    if (ok)
        *ok = false;
    if (compressed.isEmpty())
        return {};
    bool hexOk = false;
    const int id = QStringView(compressed).mid(0, 1).toInt(&hexOk, 16);
    if (!hexOk)
        return {};
    if (id == 0) {
        if (ok)
            *ok = true;
        return compressed.mid(1);
    }
    QString prefix;
    switch (id) {
    case 1: prefix = QStringLiteral("application/x-copyq-owner-window-title"); break;
    case 2: prefix = QStringLiteral("application/x-copyq-item-notes"); break;
    case 3: prefix = QStringLiteral("application/x-copyq-"); break;
    case 4: prefix = QStringLiteral("text/plain"); break;
    case 5: prefix = QStringLiteral("text/html"); break;
    case 6: prefix = QStringLiteral("text/uri-list"); break;
    case 7: prefix = QStringLiteral("image/"); break;
    case 8: prefix = QStringLiteral("text/"); break;
    case 9: prefix = QStringLiteral("application/"); break;
    case 10: prefix = QStringLiteral("audio/"); break;
    case 11: prefix = QStringLiteral("video/"); break;
    default: return {};
    }
    if (ok)
        *ok = true;
    return prefix + compressed.mid(1);
}

// collectPayloads=false is the preview mode: items are counted from the
// stream without decompressing or materializing payloads, so previewing a
// multi-tab export never inflates payloads on the GUI thread.
bool readItemV2Body(QDataStream *stream, QVariantMap *data, bool collectPayloads, QString *error)
{
    qint32 mapSize = 0;
    *stream >> mapSize;
    if (stream->status() != QDataStream::Ok) {
        if (error)
            *error = QObject::tr("Corrupt CopyQ export: cannot read the item format count.");
        return false;
    }
    if (mapSize < 0 || mapSize > kMaxFormatsPerItem) {
        if (error)
            *error = QObject::tr("Corrupt CopyQ export: invalid format count %1.").arg(mapSize);
        stream->setStatus(QDataStream::ReadCorruptData);
        return false;
    }
    qint64 retainedBytes = 0;
    for (qint32 i = 0; i < mapSize; ++i) {
        QString compressed;
        constexpr qint64 kMaxMimeChars = 4096;
        if (!readBoundedString(stream, kMaxMimeChars, &compressed)) {
            if (error)
                *error = QObject::tr("Corrupt CopyQ export: invalid MIME type.");
            return false;
        }
        bool mimeOk = false;
        const QString mime = decompressMime(compressed, &mimeOk);
        if (stream->status() != QDataStream::Ok || !mimeOk) {
            if (error)
                *error = QObject::tr("Corrupt CopyQ export: invalid MIME type.");
            stream->setStatus(QDataStream::ReadCorruptData);
            return false;
        }
        bool compressFlag = false;
        *stream >> compressFlag;
        QByteArray payload;
        if (!readBoundedBytes(stream, kMaxPayloadBytes, &payload)) {
            if (error)
                *error = QObject::tr("Corrupt CopyQ export: item payload exceeds the size limit.");
            return false;
        }
        if (stream->status() != QDataStream::Ok) {
            if (error)
                *error = QObject::tr("Corrupt CopyQ export: cannot read item data.");
            return false;
        }
        if (payload.size() > kMaxPayloadBytes) {
            if (error)
                *error = QObject::tr("Corrupt CopyQ export: item payload exceeds the size limit.");
            stream->setStatus(QDataStream::ReadCorruptData);
            return false;
        }
        if (compressFlag && !announcedUncompressedSizeWithinCap(payload)) {
            if (error)
                *error = QObject::tr("Corrupt CopyQ export: the compressed item payload "
                                     "announces an oversized expansion.");
            stream->setStatus(QDataStream::ReadCorruptData);
            return false;
        }
        // Large CopyQ items may reference an external `.dat` file (`FILE:`
        // holds the exporter's path, not portable bytes): skip the format.
        if (mime.startsWith(QLatin1String("FILE:")))
            continue;
        if (!collectPayloads || !isRetainedCopyQMime(mime))
            continue; // not used by toRecord() (or preview): never decompress/retain
        const qint64 budgetLeft = kMaxItemRetainedBytes - retainedBytes;
        if (budgetLeft <= 0)
            continue;
        QByteArray uncompressed = payload;
        if (compressFlag) {
            QByteArray inflated;
            const InflateResult ir = boundedUncompress(payload, budgetLeft, &inflated);
            if (ir == InflateResult::TooLarge)
                continue; // optional extra format exceeds per-item budget: skip it
            if (ir != InflateResult::Ok || inflated.isEmpty()) {
                if (error)
                    *error = QObject::tr("Corrupt CopyQ export: cannot decompress item data.");
                stream->setStatus(QDataStream::ReadCorruptData);
                return false;
            }
            uncompressed = inflated;
        }
        retainedBytes += uncompressed.size();
        data->insert(mime, uncompressed);
    }
    return stream->status() == QDataStream::Ok;
}

bool readOneItem(QDataStream *stream, QVariantMap *data, bool collectPayloads, QString *error)
{
    qint32 marker = 0;
    *stream >> marker;
    if (stream->status() != QDataStream::Ok) {
        if (error)
            *error = QObject::tr("Corrupt CopyQ export: cannot read item.");
        return false;
    }
    if (marker == -3) {
        if (error)
            *error = QObject::tr("This CopyQ export is encrypted (CopyQ v5, password-protected); "
                                 "export it from CopyQ without a password and import the "
                                 "unencrypted file.");
        stream->setStatus(QDataStream::ReadCorruptData);
        return false;
    }
    if (marker == -2)
        return readItemV2Body(stream, data, collectPayloads, error);
    if (marker < 0) {
        if (error)
            *error = QObject::tr("Corrupt CopyQ export: unsupported item version %1.").arg(marker);
        stream->setStatus(QDataStream::ReadCorruptData);
        return false;
    }
    // Deprecated v1 item: marker is the MIME count, mimes are literal and
    // payloads are qCompressed.
    if (marker > kMaxFormatsPerItem) {
        if (error)
            *error = QObject::tr("Corrupt CopyQ export: invalid format count %1.").arg(marker);
        stream->setStatus(QDataStream::ReadCorruptData);
        return false;
    }
    qint64 retainedBytes = 0;
    for (qint32 i = 0; i < marker; ++i) {
        QString mime;
        constexpr qint64 kMaxMimeChars = 4096;
        if (!readBoundedString(stream, kMaxMimeChars, &mime)) {
            if (error)
                *error = QObject::tr("Corrupt CopyQ export: invalid MIME type.");
            return false;
        }
        QByteArray payload;
        if (!readBoundedBytes(stream, kMaxPayloadBytes, &payload)) {
            if (error)
                *error = QObject::tr("Corrupt CopyQ export: item payload exceeds the size limit.");
            return false;
        }
        if (stream->status() != QDataStream::Ok) {
            if (error)
                *error = QObject::tr("Corrupt CopyQ export: cannot read item data.");
            return false;
        }
        if (!payload.isEmpty() && !announcedUncompressedSizeWithinCap(payload)) {
            if (error)
                *error = QObject::tr("Corrupt CopyQ export: the compressed item payload "
                                     "announces an oversized expansion.");
            stream->setStatus(QDataStream::ReadCorruptData);
            return false;
        }
        if (mime.startsWith(QLatin1String("FILE:")))
            continue;
        if (!collectPayloads || !isRetainedCopyQMime(mime))
            continue;
        const qint64 budgetLeft = kMaxItemRetainedBytes - retainedBytes;
        if (budgetLeft <= 0)
            continue;
        QByteArray uncompressed = payload;
        if (!payload.isEmpty()) {
            QByteArray inflated;
            const InflateResult ir = boundedUncompress(payload, budgetLeft, &inflated);
            if (ir == InflateResult::TooLarge)
                continue;
            if (ir != InflateResult::Ok || inflated.isEmpty()) {
                if (error)
                    *error = QObject::tr("Corrupt CopyQ export: cannot decompress item data.");
                stream->setStatus(QDataStream::ReadCorruptData);
                return false;
            }
            uncompressed = inflated;
        }
        retainedBytes += uncompressed.size();
        data->insert(mime, uncompressed);
    }
    return stream->status() == QDataStream::Ok;
}

using TabStartVisitor = std::function<void(const QString &tabName, int rowCount)>;
using ItemVisitor = std::function<bool(const QVariantMap &data)>;

// Streams one item at a time through onItem: each item's QVariantMap is
// destroyed before the next row starts, so neither preview nor import retains
// a tab's (or file's) expanded payloads in RAM. Visitor false aborts without
// touching *error; callers supply their own abort/cancel reason.
bool streamTabBody(QDataStream *tabIn, const QString &tabName, bool collectPayloads,
                   const TabStartVisitor &onTabStart, const ItemVisitor &onItem,
                   int *totalSoFar, QString *error)
{
    qint32 rowCount = 0;
    *tabIn >> rowCount;
    if (tabIn->status() != QDataStream::Ok) {
        if (error)
            *error = QObject::tr("Corrupt CopyQ export: cannot read tab contents.");
        return false;
    }
    if (rowCount < 0 || rowCount > kMaxItems) {
        if (error)
            *error = QObject::tr("Corrupt CopyQ export: invalid item count %1.").arg(rowCount);
        return false;
    }
    if (*totalSoFar + rowCount > kMaxItems) {
        if (error)
            *error = QObject::tr("The CopyQ export holds too many entries.");
        return false;
    }
    *totalSoFar += rowCount;
    if (onTabStart)
        onTabStart(tabName, rowCount);
    for (qint32 i = 0; i < rowCount; ++i) {
        QVariantMap data;
        if (!readOneItem(tabIn, &data, collectPayloads, error))
            return false;
        if (onItem && !onItem(data))
            return false;
    }
    return tabIn->status() == QDataStream::Ok;
}

bool streamCopyQItems(const QString &path, bool collectPayloads,
                      const TabStartVisitor &onTabStart, const ItemVisitor &onItem,
                      QString *error)
{
    const QFileInfo info(path);
    if (info.isSymLink()) {
        if (error)
            *error = QObject::tr("A CopyQ export cannot be imported through a symbolic link.");
        return false;
    }
    if (!info.isFile() || info.size() <= 0 || info.size() > kMaxFileBytes) {
        if (error) {
            *error = !info.exists()
                ? QObject::tr("CopyQ export not found: %1.").arg(path)
                : QObject::tr("The CopyQ file %1 is not a regular file or is too large.").arg(path);
        }
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QObject::tr("Cannot read %1: %2.").arg(path, file.errorString());
        return false;
    }
    QDataStream in(&file);
    in.setVersion(QDataStream::Qt_4_7);
    QByteArray header;
    if (!readBoundedBytes(&in, 1024, &header) || in.status() != QDataStream::Ok) {
        if (error)
            *error = QObject::tr("%1 is not a CopyQ export (cannot read its header).").arg(path);
        return false;
    }
    if (header.startsWith("CopyQ v5")) {
        if (error)
            *error = QObject::tr("This CopyQ export is encrypted (CopyQ v5, password-protected); "
                                 "export it from CopyQ without a password and import the "
                                 "unencrypted file.");
        return false;
    }
    int total = 0;
    int tabCount = 0;
    if (header.startsWith("CopyQ v4")) {
        QVariantMap settings;
        if (!readBoundedVariantMap(&in, &settings, error)) {
            if (error && error->isEmpty())
                *error = QObject::tr("Corrupt CopyQ export: cannot read its settings.");
            return false;
        }
        settings.clear();
        while (!in.atEnd()) {
            QVariantMap tabMap;
            if (!readBoundedVariantMap(&in, &tabMap, error)) {
                if (error && error->isEmpty())
                    *error = QObject::tr("Corrupt CopyQ export: cannot read a tab.");
                return false;
            }
            const QString name = tabMap.value(QStringLiteral("name")).toString();
            if (name.isEmpty()) {
                if (error)
                    *error = QObject::tr("Corrupt CopyQ export: a tab has no name.");
                return false;
            }
            if (tabCount++ >= kMaxTabs) {
                if (error)
                    *error = QObject::tr("The CopyQ export holds too many tabs.");
                return false;
            }
            const QByteArray tabBytes = tabMap.value(QStringLiteral("data")).toByteArray();
            QDataStream tabIn(tabBytes);
            tabIn.setVersion(QDataStream::Qt_4_7);
            if (!streamTabBody(&tabIn, name.left(256), collectPayloads, onTabStart, onItem,
                               &total, error))
                return false;
        }
        return in.status() == QDataStream::Ok;
    }
    if (header.startsWith("CopyQ v3")) {
        QVariantMap settings;
        if (!readBoundedVariantMap(&in, &settings, error)) {
            if (error && error->isEmpty())
                *error = QObject::tr("Corrupt CopyQ export: cannot read its settings.");
            return false;
        }
        const QVariantList tabList = settings.value(QStringLiteral("tabs")).toList();
        if (tabList.size() > kMaxTabs) {
            if (error)
                *error = QObject::tr("The CopyQ export holds too many tabs.");
            return false;
        }
        for (const QVariant &entry : tabList) {
            const QVariantMap tabMap = entry.toMap();
            const QString name = tabMap.value(QStringLiteral("name")).toString();
            if (name.isEmpty()) {
                if (error)
                    *error = QObject::tr("Corrupt CopyQ export: a tab has no name.");
                return false;
            }
            const QByteArray tabBytes = tabMap.value(QStringLiteral("data")).toByteArray();
            QDataStream tabIn(tabBytes);
            tabIn.setVersion(QDataStream::Qt_4_7);
            if (!streamTabBody(&tabIn, name.left(256), collectPayloads, onTabStart, onItem,
                               &total, error))
                return false;
        }
        return in.status() == QDataStream::Ok;
    }
    if (header.startsWith("CopyQ v2") || header.startsWith("CopyQ v1")) {
        QString tabName;
        if (!readBoundedString(&in, 4096, &tabName) || in.status() != QDataStream::Ok
            || tabName.isEmpty()) {
            if (error)
                *error = QObject::tr("Corrupt CopyQ export: cannot read its tab.");
            return false;
        }
        // The rest of the stream is the model body: row count + items.
        const QByteArray rest = file.readAll();
        QDataStream tabIn(rest);
        tabIn.setVersion(QDataStream::Qt_4_7);
        if (!streamTabBody(&tabIn, tabName.left(256), collectPayloads, onTabStart, onItem,
                           &total, error))
            return false;
        return tabIn.status() == QDataStream::Ok;
    }
    if (error) {
        const QString head = QString::fromLatin1(header.left(32));
        *error = QObject::tr("%1 is not a supported CopyQ export (header %2; expected "
                             "CopyQ v1..v4 unencrypted, v5 is password-encrypted).")
                     .arg(path, head.isEmpty() ? QObject::tr("unknown") : head);
    }
    return false;
}

QByteArray hashFor(ContentType type, const QByteArray &payload)
{
    const QByteArray seed = QByteArray(contentTypeTag(type)) + '\0';
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(seed);
    hash.addData(payload);
    return hash.result().toHex();
}

bool toRecord(const QVariantMap &data, ClipboardRecord *record, QString *skipReason)
{
    const auto utf8Text = [](const QVariant &value) {
        return QString::fromUtf8(value.toByteArray());
    };
    QString text;
    if (data.contains(QStringLiteral("text/plain;charset=utf-8")))
        text = utf8Text(data.value(QStringLiteral("text/plain;charset=utf-8")));
    else if (data.contains(QStringLiteral("text/plain")))
        text = utf8Text(data.value(QStringLiteral("text/plain")));
    if (!text.trimmed().isEmpty()) {
        text = text.left(kMaxTextChars);
        record->type = ContentType::Text;
        record->textData = text;
        record->preview = singleLinePreview(text);
        const QByteArray textUtf8 = text.toUtf8();
        record->sizeBytes = textUtf8.size();
        record->hash = hashFor(ContentType::Text, textUtf8);
        return true;
    }
    if (data.contains(QStringLiteral("text/html"))) {
        QString html = utf8Text(data.value(QStringLiteral("text/html")));
        if (!html.trimmed().isEmpty()) {
            html = html.left(kMaxTextChars);
            record->type = ContentType::RichText;
            record->textData = html;
            record->preview = singleLinePreview(html);
            const QByteArray htmlUtf8 = html.toUtf8();
            record->sizeBytes = htmlUtf8.size();
            record->hash = hashFor(ContentType::RichText, htmlUtf8);
            return true;
        }
    }
    if (data.contains(QStringLiteral("text/uri-list"))) {
        const QString raw = utf8Text(data.value(QStringLiteral("text/uri-list")));
        QStringList paths;
        for (const QString &line : raw.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            const QString trimmed = line.trimmed();
            if (trimmed.isEmpty() || trimmed.startsWith(QLatin1Char('#')))
                continue;
            const QUrl url(trimmed);
            const QString local = url.isLocalFile() ? url.toLocalFile() : trimmed;
            if (!local.isEmpty())
                paths.append(local);
            if (paths.size() >= 64)
                break;
        }
        if (!paths.isEmpty()) {
            QJsonArray array;
            for (const QString &p : paths)
                array.append(p);
            const QString json =
                QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
            record->type = ContentType::Files;
            record->textData = json;
            QString names;
            for (const QString &p : paths) {
                if (!names.isEmpty())
                    names += QStringLiteral(", ");
                names += QFileInfo(p).fileName();
            }
            record->preview = QObject::tr("%1 %2: %3")
                                  .arg(paths.size())
                                  .arg(paths.size() == 1 ? QObject::tr("file")
                                                         : QObject::tr("files"))
                                  .arg(singleLinePreview(names));
            const QByteArray jsonUtf8 = json.toUtf8();
            record->sizeBytes = jsonUtf8.size();
            record->hash = hashFor(ContentType::Files, jsonUtf8);
            return true;
        }
        if (!raw.trimmed().isEmpty()) {
            const QString fallback = raw.left(kMaxTextChars);
            record->type = ContentType::Text;
            record->textData = fallback;
            record->preview = singleLinePreview(fallback);
            const QByteArray fallbackUtf8 = fallback.toUtf8();
            record->sizeBytes = fallbackUtf8.size();
            record->hash = hashFor(ContentType::Text, fallbackUtf8);
            return true;
        }
    }
    for (auto it = data.cbegin(); it != data.cend(); ++it) {
        if (it.key().startsWith(QLatin1String("image/"))) {
            const QByteArray blob = it.value().toByteArray();
            if (blob.isEmpty())
                continue;
            if (blob.size() > kMaxBlobBytes) {
                if (skipReason)
                    *skipReason = QObject::tr("image exceeds the size limit");
                return false;
            }
            record->type = ContentType::Image;
            record->blobData = blob;
            record->hasBlob = true;
            record->preview = QStringLiteral("image");
            record->sizeBytes = blob.size();
            record->hash = hashFor(ContentType::Image, blob);
            return true;
        }
    }
    if (skipReason)
        *skipReason = QObject::tr("no usable text, file, or image payload");
    return false;
}

} // namespace CopyQImport

ExportImportManager::ExportImportManager(StorageManager *storage, BookmarkManager *bookmarks,
                                         SnippetManager *snippets, QObject *parent)
    : QObject(parent)
    , m_storage(storage)
    , m_bookmarks(bookmarks)
    , m_snippets(snippets)
{
}

QString ExportImportManager::formatId(ExportFormat format)
{
    switch (format) {
    case ExportFormat::Json:
        return QStringLiteral("json");
    case ExportFormat::Markdown:
        return QStringLiteral("markdown");
    case ExportFormat::Csv:
        return QStringLiteral("csv");
    case ExportFormat::Html:
        return QStringLiteral("html");
    }
    return QStringLiteral("json");
}

bool ExportImportManager::exportToFile(const ExportRequest &request, QString *error,
                                       std::atomic<bool> *cancel, IoProgress progress,
                                       int *skippedSensitive)
{
    const auto isCanceled = [&] { return cancel && cancel->load(std::memory_order_relaxed); };
    if (isCanceled()) {
        if (error)
            *error = tr("Export canceled before it started.");
        return false;
    }
    const QVector<BookmarkGroup> allGroups = m_bookmarks->groups();
    QSet<qint64> exportedGroupIds;
    for (const BookmarkGroup &group : allGroups)
        exportedGroupIds.insert(group.id);

    // --- gather entries, paged + cancelable ----------------------------------
    // Everything/PinnedOnly stream bounded keyset pages (never fetchAllFull);
    // GroupSubtree batches its id list through the same IN-query helper.
    FilterSpec filter;
    QVector<ClipboardRecord> entries;
    int estimatedTotal = 0;
    if (request.scope == Scope::Everything || request.scope == Scope::PinnedOnly) {
        if (request.scope == Scope::PinnedOnly)
            filter.pinnedOnly = true;
        estimatedTotal = int(request.scope == Scope::PinnedOnly
                                 ? m_storage->stats().pinnedCount
                                 : m_storage->stats().entryCount);
        PageCursor cursor;
        while (true) {
            if (isCanceled()) {
                if (error)
                    *error = tr("Export canceled after %1 of %2 entries — no file was written.")
                                 .arg(entries.size())
                                 .arg(qMax(estimatedTotal, entries.size()));
                return false;
            }
            bool hasMore = false;
            const QVector<ClipboardRecord> page =
                m_storage->fetchPage(filter, cursor, kImageExportPageSize, &hasMore);
            if (page.isEmpty())
                break;
            QList<qint64> ids;
            ids.reserve(page.size());
            for (const ClipboardRecord &summary : page)
                ids.append(summary.id);
            QVector<ClipboardRecord> payloads;
            QString batchError;
            if (!fetchPayloadBatch(ids, &payloads, &batchError)) {
                if (error)
                    *error = batchError.isEmpty() ? tr("Database read failed.") : batchError;
                return false;
            }
            entries.append(payloads);
            if (progress)
                progress(entries.size(), qMax(estimatedTotal, entries.size()));
            if (!hasMore)
                break;
            // Same cursor discipline as fetchAllFull: every key the active
            // sort compares must travel, or paging silently truncates.
            cursor = PageCursor{true, page.last().timestamp, page.last().id,
                                page.last().useCount};
        }
    } else {
        exportedGroupIds =
            descendantGroupIds(allGroups, request.groupId);
        const QList<qint64> listedIds = m_bookmarks->entryIdsForGroups(exportedGroupIds);
        estimatedTotal = listedIds.size();
        for (int offset = 0; offset < listedIds.size();) {
            if (isCanceled()) {
                if (error)
                    *error = tr("Export canceled after %1 of %2 entries — no file was written.")
                                 .arg(entries.size())
                                 .arg(qMax(estimatedTotal, entries.size()));
                return false;
            }
            const int chunk = qMin(kImageExportPageSize, listedIds.size() - offset);
            QVector<ClipboardRecord> payloads;
            QString batchError;
            if (!fetchPayloadBatch(listedIds.mid(offset, chunk), &payloads, &batchError)) {
                if (error)
                    *error = batchError.isEmpty() ? tr("Database read failed.") : batchError;
                return false;
            }
            offset += chunk;
            entries.append(payloads);
            if (progress)
                progress(entries.size(), qMax(estimatedTotal, entries.size()));
        }
    }
    // Sensitive policy: user exports leave secrets out unless explicitly
    // opted in (mirrors the image-export gate). Backups always opt in.
    // Filtering here keeps memberships consistent too (built from `entries`).
    int skipped = 0;
    if (!request.includeSensitive) {
        QVector<ClipboardRecord> kept;
        kept.reserve(entries.size());
        for (const ClipboardRecord &record : entries) {
            if (record.sensitive)
                ++skipped;
            else
                kept.append(record);
        }
        entries = kept;
    }
    if (skippedSensitive)
        *skippedSensitive = skipped;
    // Serialize phase counts on top of the gather phase so progress stays
    // monotonic even when the history changed mid-run.
    const int serializeBase = qMax(estimatedTotal, entries.size());
    const int grandTotal = serializeBase + entries.size();
    int serialized = 0;
    const auto reportSerialize = [&] {
        if (progress)
            progress(serializeBase + serialized, grandTotal);
    };

    QList<qint64> tagEntryIds;
    tagEntryIds.reserve(entries.size());
    for (const ClipboardRecord &record : entries)
        tagEntryIds.append(record.id);
    QHash<qint64, QStringList> tagsByEntry;
    if (!fetchTagsBatch(tagEntryIds, &tagsByEntry, error, cancel))
        return false;

    // --- reading formats stop here (entries only, no re-import) ---------------
    if (request.format == ExportFormat::Csv)
        return writeCsvExport(request, entries, tagsByEntry, error, cancel, progress,
                              serializeBase, grandTotal);
    if (request.format == ExportFormat::Markdown)
        return writeMarkdownExport(request, entries, tagsByEntry, error, cancel, progress,
                                   serializeBase, grandTotal);
    if (request.format == ExportFormat::Html)
        return writeHtmlExport(request, entries, tagsByEntry, error, cancel, progress,
                               serializeBase, grandTotal);

    // --- memberships --------------------------------------------------------
    QJsonArray memberships;
    QList<qint64> membershipEntryIds;
    membershipEntryIds.reserve(entries.size());
    for (const ClipboardRecord &record : entries)
        membershipEntryIds.append(record.id);
    QHash<qint64, QList<qint64>> groupsByEntry;
    if (!m_bookmarks->groupIdsForEntries(membershipEntryIds, &groupsByEntry)) {
        if (error)
            *error = tr("Database read failed while loading group memberships.");
        return false;
    }
    if (request.scope != Scope::PinnedOnly) {
        for (const ClipboardRecord &record : entries) {
            if (isCanceled()) {
                if (error)
                    *error = tr("Export canceled after %1 of %2 entries — no file was written.")
                                 .arg(serializeBase + serialized)
                                 .arg(grandTotal);
                return false;
            }
            for (const qint64 gid : groupsByEntry.value(record.id)) {
                if (!exportedGroupIds.contains(gid))
                    continue;
                QJsonObject membership;
                membership.insert(QStringLiteral("entryHash"), QString::fromLatin1(record.hash));
                membership.insert(QStringLiteral("groupId"), double(gid));
                memberships.append(membership);
            }
        }
    } else {
        for (const ClipboardRecord &record : entries) {
            if (isCanceled()) {
                if (error)
                    *error = tr("Export canceled after %1 of %2 entries — no file was written.")
                                 .arg(serializeBase + serialized)
                                 .arg(grandTotal);
                return false;
            }
            for (const qint64 gid : groupsByEntry.value(record.id)) {
                QJsonObject membership;
                membership.insert(QStringLiteral("entryHash"), QString::fromLatin1(record.hash));
                membership.insert(QStringLiteral("groupId"), double(gid));
                memberships.append(membership);
            }
        }
    }

    // --- entries ------------------------------------------------------------
    QJsonArray entryArray;
    for (const ClipboardRecord &record : entries) {
        if (isCanceled()) {
            if (error)
                *error = tr("Export canceled after %1 of %2 entries — no file was written.")
                             .arg(serializeBase + serialized)
                             .arg(grandTotal);
            return false;
        }
        QJsonObject object;
        object.insert(QStringLiteral("hash"), QString::fromLatin1(record.hash));
        object.insert(QStringLiteral("timestamp"), double(record.timestamp));
        object.insert(QStringLiteral("type"), QLatin1String(contentTypeTag(record.type)));
        object.insert(QStringLiteral("text"), record.textData);
        if (record.hasBlob)
            object.insert(QStringLiteral("blob"),
                          QString::fromLatin1(record.blobData.toBase64()));
        object.insert(QStringLiteral("preview"), record.preview);
        object.insert(QStringLiteral("sizeBytes"), double(record.sizeBytes));
        object.insert(QStringLiteral("pinned"), record.pinned);
        object.insert(QStringLiteral("sensitive"), record.sensitive);
        object.insert(QStringLiteral("useCount"), record.useCount);
        object.insert(QStringLiteral("sourceApp"), record.sourceApp);
        object.insert(QStringLiteral("sourceWindow"), record.sourceWindow);
        if (!record.ocrText.isEmpty())
            object.insert(QStringLiteral("ocrText"), record.ocrText);
        const QStringList tags = tagsByEntry.value(record.id);
        if (!tags.isEmpty()) {
            QJsonArray tagArray;
            for (const QString &tag : tags)
                tagArray.append(tag);
            object.insert(QStringLiteral("tags"), tagArray);
        }
        entryArray.append(object);
        if (++serialized % 64 == 0)
            reportSerialize();
    }
    reportSerialize();

    // --- groups -------------------------------------------------------------
    QJsonArray groupArray;
    for (const BookmarkGroup &group : allGroups) {
        if (!exportedGroupIds.contains(group.id))
            continue;
        QJsonObject object;
        object.insert(QStringLiteral("id"), double(group.id));
        object.insert(QStringLiteral("parentId"), double(group.parentId));
        object.insert(QStringLiteral("name"), group.name);
        object.insert(QStringLiteral("color"), group.color);
        object.insert(QStringLiteral("icon"), group.icon);
        groupArray.append(object);
    }

    // --- snippet library ----------------------------------------------------
    QJsonArray snippetArray;
    if (m_snippets) {
        const QVector<Snippet> snippets = m_snippets->snippets();
        for (const Snippet &snippet : snippets) {
            QJsonObject object;
            object.insert(QStringLiteral("name"), snippet.name);
            object.insert(QStringLiteral("template"), snippet.templateText);
            object.insert(QStringLiteral("shortcut"), snippet.shortcut);
            object.insert(QStringLiteral("createdMs"), double(snippet.createdMs));
            snippetArray.append(object);
        }
    }

    // --- saved searches -----------------------------------------------------
    QJsonArray searchArray;
    const QList<SavedSearch> searches = m_storage->savedSearches();
    for (const SavedSearch &search : searches) {
        QJsonObject object;
        object.insert(QStringLiteral("name"), search.name);
        object.insert(QStringLiteral("filter"), search.filter.toJson());
        searchArray.append(object);
    }

    QJsonObject root;
    root.insert(QStringLiteral("format"), exportFormatTag());
    root.insert(QStringLiteral("version"), exportFormatVersion());
    root.insert(QStringLiteral("exportedAt"),
                QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    root.insert(QStringLiteral("entries"), entryArray);
    root.insert(QStringLiteral("groups"), groupArray);
    root.insert(QStringLiteral("memberships"), memberships);
    root.insert(QStringLiteral("snippets"), snippetArray);
    root.insert(QStringLiteral("savedSearches"), searchArray);

    // Atomic replace: a failed/interrupted export must not truncate the
    // previous good export (it could be imported later as Overwrite).
    QSaveFile file(request.path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error)
            *error = QObject::tr("Cannot write %1: %2")
                         .arg(request.path, file.errorString());
        return false;
    }
    // Full history (incl. secrets) as plaintext: 0600 on the temp handle
    // before the first byte, never only after the rename.
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    const QByteArray payload = QJsonDocument(root).toJson(QJsonDocument::Indented);
    if (file.write(payload) != payload.size()) {
        file.cancelWriting();
        if (error)
            *error = QObject::tr("Write to %1 failed: %2").arg(request.path, file.errorString());
        return false;
    }
    if (!file.commit()) {
        if (error)
            *error = QObject::tr("Cannot write %1: %2")
                         .arg(request.path, file.errorString());
        return false;
    }
    return true;
}

bool ExportImportManager::fetchPayloadBatch(const QList<qint64> &ids, QVector<ClipboardRecord> *out,
                                            QString *error)
{
    if (ids.isEmpty())
        return true;
    QStringList placeholders;
    placeholders.reserve(ids.size());
    for (int i = 0; i < ids.size(); ++i)
        placeholders << QStringLiteral("?");
    QSqlQuery query(m_storage->database());
    query.prepare(QStringLiteral(
        "SELECT id, timestamp_ms, content_type, content_hash, text_data, blob_data, preview,"
        " size_bytes, pinned, sensitive, use_count, source_app, source_window, ocr_text"
        " FROM entries WHERE id IN (%1)").arg(placeholders.join(QLatin1Char(','))));
    for (int i = 0; i < ids.size(); ++i)
        query.bindValue(i, ids.at(i));
    if (!query.exec()) {
        if (error)
            *error = tr("Database read failed: %1").arg(query.lastError().text());
        return false;
    }
    QHash<qint64, ClipboardRecord> byId;
    byId.reserve(ids.size());
    while (query.next()) {
        ClipboardRecord record;
        record.id = query.value(0).toLongLong();
        record.timestamp = query.value(1).toLongLong();
        record.type = static_cast<ContentType>(query.value(2).toInt());
        record.hash = query.value(3).toByteArray();
        record.textData = query.value(4).toString();
        record.blobData = query.value(5).toByteArray();
        record.hasBlob = !record.blobData.isEmpty();
        record.preview = query.value(6).toString();
        record.sizeBytes = query.value(7).toLongLong();
        record.pinned = query.value(8).toInt() != 0;
        record.sensitive = query.value(9).toInt() != 0;
        record.useCount = query.value(10).toInt();
        record.sourceApp = query.value(11).toString();
        record.sourceWindow = query.value(12).toString();
        record.ocrText = query.value(13).toString();
        byId.insert(record.id, record);
    }
    out->reserve(out->size() + ids.size());
    for (const qint64 id : ids) {
        const auto it = byId.constFind(id);
        if (it != byId.constEnd())
            out->append(*it);
    }
    return true;
}

bool ExportImportManager::fetchTagsBatch(const QList<qint64> &ids,
                                         QHash<qint64, QStringList> *tagsByEntry,
                                         QString *error, std::atomic<bool> *cancel) const
{
    if (!tagsByEntry)
        return false;
    tagsByEntry->clear();
    static constexpr int kTagQueryBatchSize = 500;
    for (int offset = 0; offset < ids.size(); offset += kTagQueryBatchSize) {
        if (cancel && cancel->load(std::memory_order_relaxed)) {
            if (error)
                *error = tr("Export canceled while reading tags — no file was written.");
            return false;
        }
        const int count = qMin(kTagQueryBatchSize, ids.size() - offset);
        QStringList placeholders;
        placeholders.reserve(count);
        for (int i = 0; i < count; ++i)
            placeholders.append(QStringLiteral("?"));
        QSqlQuery query(m_storage->database());
        query.prepare(QStringLiteral(
            "SELECT et.entry_id, t.name FROM entry_tags et"
            " JOIN tags t ON t.id = et.tag_id"
            " WHERE et.entry_id IN (%1) ORDER BY et.entry_id, t.name COLLATE NOCASE")
                          .arg(placeholders.join(QLatin1Char(','))));
        for (int i = 0; i < count; ++i)
            query.bindValue(i, ids.at(offset + i));
        if (!query.exec()) {
            if (error)
                *error = tr("Database read failed: %1").arg(query.lastError().text());
            return false;
        }
        while (query.next())
            (*tagsByEntry)[query.value(0).toLongLong()].append(query.value(1).toString());
    }
    return true;
}

ExportImportManager::ImageExportResult
ExportImportManager::exportImages(const ImageExportRequest &request,
                                  std::atomic<bool> *cancel,
                                  ImageExportProgress progress,
                                  ImageEncoder encode)
{
    ImageExportResult result;
    const auto isCanceled = [&] { return cancel && cancel->load(std::memory_order_relaxed); };
    const auto reportProgress = [&] {
        if (progress)
            progress(result.exported,
                     result.skippedNoBlob + result.skippedNonImage + result.skippedSensitive,
                     result.bytesWritten);
    };
    if (isCanceled()) {
        result.canceled = true;
        result.error = tr("Image export canceled before it started.");
        return result;
    }
    if (request.fileFormat == ImageExportRequest::ImageFileFormat::Jpeg && !encode) {
        result.error = tr("JPEG conversion is unavailable: no image encoder was provided.");
        return result;
    }
    if (request.dir.trimmed().isEmpty()) {
        result.error = tr("No target folder selected.");
        return result;
    }
    QDir dir(request.dir);
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        result.error = tr("Cannot create the folder %1.").arg(request.dir);
        return result;
    }
    // Manifest carries OCR text, window titles and tags (plus optional full
    // text): keep the folder owner-only like writeBackup does.
    QFile::setPermissions(request.dir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    const QString absDir = dir.absolutePath();

    // --- resolve candidates ---------------------------------------------------
    // Selection/group scopes enumerate bounded id lists; filter scopes stream
    // keyset pages so memory stays flat no matter how large the history is.
    QList<qint64> listedIds;
    if (request.scope == ImageExportRequest::Scope::Selection) {
        QSet<qint64> seen;
        listedIds.reserve(request.entryIds.size());
        for (const qint64 id : request.entryIds) {
            if (id != 0 && !seen.contains(id)) {
                seen.insert(id);
                listedIds.append(id);
            }
        }
    } else if (request.scope == ImageExportRequest::Scope::GroupSubtree) {
        const QSet<qint64> groupIds = descendantGroupIds(m_bookmarks->groups(), request.groupId);
        listedIds = m_bookmarks->entryIdsForGroups(groupIds);
    }
    FilterSpec filter;
    if (request.scope == ImageExportRequest::Scope::CurrentFilter)
        filter = request.filter;
    else if (request.scope == ImageExportRequest::Scope::PinnedOnly)
        filter.pinnedOnly = true;
    const bool streamed = request.scope == ImageExportRequest::Scope::Everything
        || request.scope == ImageExportRequest::Scope::CurrentFilter
        || request.scope == ImageExportRequest::Scope::PinnedOnly;

    QJsonArray manifestFiles;
    QString batchError;
    bool readFailed = false;

    // Writes one image record; false only on cancel or an I/O failure.
    const auto writeRecord = [&](const ClipboardRecord &record, const QStringList &tags) {
        if (isCanceled())
            return false;
        if (record.type != ContentType::Image) {
            ++result.skippedNonImage;
            return true;
        }
        if (record.sensitive && !request.includeSensitive) {
            ++result.skippedSensitive;
            return true;
        }
        if (record.blobData.isEmpty()) {
            ++result.skippedNoBlob;
            return true;
        }
        // Pixel encoding: verbatim PNG by default, caller-provided conversion
        // (e.g. JPEG via QImage in the app layer) when an encoder is set.
        QByteArray payload = record.blobData;
        QString extension = QStringLiteral("png");
        if (encode) {
            QString encodeError;
            QString encodedExtension;
            payload = encode(record.blobData, record.id, &encodedExtension, &encodeError);
            if (payload.isEmpty()) {
                result.error = encodeError.isEmpty()
                    ? tr("Cannot convert the image of entry %1.").arg(record.id)
                    : encodeError;
                return false;
            }
            if (!encodedExtension.trimmed().isEmpty())
                extension = encodedExtension;
        }
        extension = safeExtension(extension);
        const QString stem = imageFileBaseName(record);
        QString name = stem + QLatin1Char('.') + extension;
        QString path;
        QFile file;
        bool opened = false;
        for (int attempt = 0; attempt < kImageExportNameAttempts; ++attempt) {
            if (attempt > 0)
                name = QStringLiteral("%1-%2.%3").arg(stem).arg(attempt + 1).arg(extension);
            path = absDir + QLatin1Char('/') + name;
            file.setFileName(path);
            // NewOnly: an existing file — ours or the user's — is never
            // overwritten; the next suffix is tried instead.
            if (file.open(QIODevice::WriteOnly | QIODevice::NewOnly))
                opened = true;
            if (opened || file.error() != QFile::FileError::OpenError)
                break;
        }
        if (!opened) {
            result.error = tr("Cannot write %1: %2").arg(path, file.errorString());
            return false;
        }
        // Tighten permissions on the open handle before writing any pixels,
        // so umask never leaves a world-readable window and chmod never races
        // a path swap.
        file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
        if (file.write(payload) != payload.size() || !file.flush()) {
            const QString writeError = file.errorString();
            file.close();
            file.remove(); // no truncated image is left behind
            result.error = tr("Write to %1 failed: %2").arg(path, writeError);
            return false;
        }
        file.close();
        ++result.exported;
        result.bytesWritten += payload.size();
        result.files.append(path);

        QJsonObject entry;
        entry.insert(QStringLiteral("file"), name);
        entry.insert(QStringLiteral("id"), double(record.id));
        entry.insert(QStringLiteral("timestamp"),
                     QDateTime::fromMSecsSinceEpoch(record.timestamp).toString(Qt::ISODateWithMs));
        entry.insert(QStringLiteral("sourceApp"), record.sourceApp);
        entry.insert(QStringLiteral("sourceWindow"), record.sourceWindow);
        entry.insert(QStringLiteral("pinned"), record.pinned);
        entry.insert(QStringLiteral("sensitive"), record.sensitive);
        if (!tags.isEmpty()) {
            QJsonArray tagArray;
            for (const QString &tag : tags)
                tagArray.append(tag);
            entry.insert(QStringLiteral("tags"), tagArray);
        }
        if (!record.ocrText.isEmpty())
            entry.insert(QStringLiteral("ocrText"), record.ocrText);
        // Payload text stays out of the manifest unless explicitly requested.
        if (request.includeText && !record.textData.isEmpty())
            entry.insert(QStringLiteral("text"), record.textData);
        manifestFiles.append(entry);
        return true;
    };
    const auto fetchImageTags = [&](const QVector<ClipboardRecord> &records,
                                    QHash<qint64, QStringList> *tagsByEntry) {
        QList<qint64> ids;
        ids.reserve(records.size());
        for (const ClipboardRecord &record : records) {
            if (record.type == ContentType::Image
                && (request.includeSensitive || !record.sensitive)
                && !record.blobData.isEmpty())
                ids.append(record.id);
        }
        return fetchTagsBatch(ids, tagsByEntry, &batchError, cancel);
    };

    if (streamed) {
        PageCursor cursor;
        while (true) {
            if (isCanceled())
                break;
            bool hasMore = false;
            const QVector<ClipboardRecord> page =
                m_storage->fetchPage(filter, cursor, kImageExportPageSize, &hasMore);
            if (page.isEmpty())
                break;
            QVector<qint64> ids;
            ids.reserve(page.size());
            for (const ClipboardRecord &summary : page)
                ids.append(summary.id);
            QVector<ClipboardRecord> payloads;
            if (!fetchPayloadBatch(ids, &payloads, &batchError)) {
                readFailed = true;
                break;
            }
            QHash<qint64, QStringList> tagsByEntry;
            if (!fetchImageTags(payloads, &tagsByEntry)) {
                readFailed = true;
                break;
            }
            bool stopped = false;
            for (const ClipboardRecord &record : payloads) {
                if (!writeRecord(record, tagsByEntry.value(record.id))) {
                    stopped = true;
                    break;
                }
            }
            reportProgress();
            if (stopped)
                break;
            if (!hasMore)
                break;
            // Same cursor discipline as fetchAllFull: every key the active
            // sort compares must travel, or paging silently truncates.
            cursor = PageCursor{true, page.last().timestamp, page.last().id,
                                page.last().useCount};
        }
    } else {
        for (int offset = 0; offset < listedIds.size();) {
            if (isCanceled())
                break;
            const int chunk = qMin(kImageExportPageSize, listedIds.size() - offset);
            QVector<qint64> ids;
            ids.reserve(chunk);
            for (int i = 0; i < chunk; ++i)
                ids.append(listedIds.at(offset + i));
            offset += chunk;
            QVector<ClipboardRecord> payloads;
            if (!fetchPayloadBatch(ids, &payloads, &batchError)) {
                readFailed = true;
                break;
            }
            QHash<qint64, QStringList> tagsByEntry;
            if (!fetchImageTags(payloads, &tagsByEntry)) {
                readFailed = true;
                break;
            }
            bool stopped = false;
            for (const ClipboardRecord &record : payloads) {
                if (!writeRecord(record, tagsByEntry.value(record.id))) {
                    stopped = true;
                    break;
                }
            }
            reportProgress();
            if (stopped)
                break;
        }
    }
    reportProgress();

    if (isCanceled()) {
        result.canceled = true;
        result.error = tr("Image export canceled after %n file(s) were written. "
                          "No manifest was written.", nullptr, result.exported);
        return result;
    }
    if (readFailed) {
        result.error = batchError.isEmpty() ? tr("Database read failed.") : batchError;
        return result;
    }
    if (!result.error.isEmpty()) // writeRecord reported an I/O failure above
        return result;

    // --- manifest (only on a completed run) ----------------------------------
    QJsonObject counts;
    counts.insert(QStringLiteral("exported"), result.exported);
    counts.insert(QStringLiteral("skippedNoBlob"), result.skippedNoBlob);
    counts.insert(QStringLiteral("skippedNonImage"), result.skippedNonImage);
    counts.insert(QStringLiteral("skippedSensitive"), result.skippedSensitive);
    counts.insert(QStringLiteral("bytesWritten"), double(result.bytesWritten));
    QJsonObject root;
    root.insert(QStringLiteral("format"), imageExportFormatTag());
    root.insert(QStringLiteral("version"), imageExportFormatVersion());
    root.insert(QStringLiteral("exportedAt"),
                QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    root.insert(QStringLiteral("scope"), imageScopeName(request.scope));
    root.insert(QStringLiteral("fileFormat"),
                ImageExportRequest::imageFileFormatName(request.fileFormat));
    if (request.fileFormat == ImageExportRequest::ImageFileFormat::Jpeg)
        root.insert(QStringLiteral("jpegQuality"), qBound(1, request.jpegQuality, 100));
    root.insert(QStringLiteral("includeSensitive"), request.includeSensitive);
    root.insert(QStringLiteral("includeText"), request.includeText);
    root.insert(QStringLiteral("counts"), counts);
    root.insert(QStringLiteral("files"), manifestFiles);

    QString manifestPath;
    QFile manifest;
    bool manifestOpened = false;
    for (int attempt = 0; attempt < kImageExportNameAttempts; ++attempt) {
        manifestPath = absDir
            + (attempt == 0 ? QStringLiteral("/manifest.json")
                            : QStringLiteral("/manifest-%1.json").arg(attempt + 1));
        manifest.setFileName(manifestPath);
        if (manifest.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            manifestOpened = true;
            break;
        }
        if (manifest.error() != QFile::FileError::OpenError)
            break;
    }
    if (!manifestOpened) {
        result.error = tr("Images were written, but the manifest could not be created "
                          "in %1: %2. The image files are on disk; export them again "
                          "into an empty folder to get a manifest.")
                           .arg(absDir, manifest.errorString());
        return result;
    }
    manifest.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    const QByteArray manifestPayload = QJsonDocument(root).toJson(QJsonDocument::Indented);
    const auto manifestWriteFailed = [&]() {
        const QString writeError = manifest.errorString();
        manifest.close();
        manifest.remove();
        result.error = tr("Images were written, but writing the manifest failed: %1. "
                          "The image files are on disk; export them again into an empty "
                          "folder to get a manifest.").arg(writeError);
        return result;
    };
    if (manifest.write(manifestPayload) != manifestPayload.size() || !manifest.flush()) {
        manifestWriteFailed();
        return result;
    }
    // Close explicitly before reporting success so deferred close-time write
    // errors surface instead of setting result.ok on a still-open handle.
    manifest.close();
    if (manifest.error() != QFile::NoError) {
        manifestWriteFailed();
        return result;
    }
    result.manifestPath = manifestPath;
    result.ok = true;
    return result;
}

ExportImportManager::ImportResult
ExportImportManager::importFromFile(const QString &path, ImportMode mode,
                                    std::atomic<bool> *cancel, IoProgress progress)
{
    ImportResult result;
    const auto isCanceled = [&] { return cancel && cancel->load(std::memory_order_relaxed); };
    QFile file(path);
    // Bound the deserialization: a crafted multi-GB file must not OOM the GUI.
    constexpr qint64 kMaxImportBytes = 100 * 1024 * 1024;
    constexpr int kMaxImportEntries = 500000;
    // Match the capture ceilings (SettingsManager clamps maxImageBytes to 64 MiB
    // and maxItemBytes to 32 MiB) so entries produced by our own exporter are
    // never silently dropped or truncated on restore.
    constexpr qint64 kMaxBlobBytes = 64 * 1024 * 1024;
    constexpr qint64 kMaxBlobBase64Chars = ((kMaxBlobBytes + 2) / 3) * 4;
    constexpr int kMaxImportTextChars = 8 * 1024 * 1024;
    constexpr int kMaxImportGroups = 50000;
    constexpr int kMaxGroupImportDepth = 64;
    // Clamp timestamps and byte sizes in double space before the qint64 cast:
    // JSON can carry 1e308, and converting an out-of-range double to an
    // integer is undefined behaviour. A negative size would also corrupt the
    // disk-cap accounting (SUM(size_bytes) goes negative).
    constexpr double kMaxImportTimestampMs = 9.0e15;
    constexpr double kMaxImportSizeBytes = 1.0e15;
    if (file.size() > kMaxImportBytes) {
        result.error = tr("%1 is too large to import (%2 bytes)").arg(path).arg(file.size());
        return result;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        result.error = tr("Cannot read %1: %2").arg(path, file.errorString());
        return result;
    }
    const QByteArray raw = file.read(kMaxImportBytes + 1);
    if (raw.size() > kMaxImportBytes) {
        result.error = tr("%1 is too large to import").arg(path);
        return result;
    }

    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(raw, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        result.error = tr("%1 is not a valid Egoboard export file").arg(path);
        return result;
    }
    const QJsonObject root = document.object();
    if (root.value(QStringLiteral("format")).toString() != exportFormatTag()) {
        result.error = tr("%1 is not a valid Egoboard export file").arg(path);
        return result;
    }
    if (root.value(QStringLiteral("version")).toInt() > exportFormatVersion()) {
        result.error = tr("Export file format version %1 is newer than supported")
                           .arg(root.value(QStringLiteral("version")).toInt());
        return result;
    }

    QSqlDatabase db = m_storage->database();
    if (!db.isOpen()) {
        result.error = tr("Database connection is not open");
        return result;
    }
    if (isCanceled()) {
        result.error = tr("Import canceled before it started — nothing was imported.");
        return result;
    }

    const QJsonArray groupArray = root.value(QStringLiteral("groups")).toArray();
    const QJsonArray entryArray = root.value(QStringLiteral("entries")).toArray();
    if (groupArray.size() > kMaxImportGroups) {
        result.error = tr("%1 holds too many groups (%2)").arg(path).arg(groupArray.size());
        return result;
    }
    if (entryArray.size() > kMaxImportEntries) {
        result.error = tr("%1 holds too many entries (%2)").arg(path).arg(entryArray.size());
        return result;
    }

    // One transaction and no per-row signals for the whole import: the single
    // storageReset() at the end tells every view to reload.
    const bool bulk = m_storage->beginBulk();
    if (!bulk) {
        // Continuing without the transaction would let Overwrite wipe data
        // with no rollback if a later step fails or is canceled.
        result.error = tr("Cannot start the import transaction — nothing was imported.");
        return result;
    }
    const auto abortImport = [this](const QString &error) {
        m_storage->endBulk(false); // roll back: a canceled/failed import imports nothing
        ImportResult failed; // zero counts: nothing was imported or merged
        failed.error = error;
        return failed;
    };

    if (mode == ImportMode::Overwrite) {
        // A self-contained backup replaces every piece of user data it carries.
        m_storage->clearHistory(true);
        QSqlQuery wipe(db);
        if (m_storage->bulkAborted()
            || !wipe.exec(QStringLiteral("DELETE FROM groups")) // cascades memberships
            || !wipe.exec(QStringLiteral("DELETE FROM tags")) // entry links already cascaded
            || !wipe.exec(QStringLiteral("DELETE FROM snippets"))
            || !wipe.exec(QStringLiteral("DELETE FROM saved_searches"))) {
            return abortImport(tr("Import failed while clearing existing data — nothing was imported."));
        }
        // Replace-everything must not leave the previous trash behind: a
        // restored entry id must not come back from the old trash, and secrets
        // deleted before the restore must not stay recoverable in it.
        // purgeTrash joins the import transaction (SQLite does not nest), so a
        // failure or cancel rolls the trash purge back with the rest.
        m_storage->purgeTrash(QDateTime::currentMSecsSinceEpoch());
        if (m_storage->bulkAborted())
            return abortImport(tr("Import failed while clearing trash — nothing was imported."));
    }

    // --- groups: match by (local parent id, case-folded name) directly -------
    // Structured keys avoid building O(N^2) root-to-node path strings and do
    // not conflate a group named "a/b" with "b" nested under "a".
    QVector<BookmarkGroup> importedGroups;
    importedGroups.reserve(groupArray.size());
    for (const auto &value : groupArray) {
        const QJsonObject object = value.toObject();
        BookmarkGroup group;
        group.id = clampedJsonInt64(object.value(QStringLiteral("id")));
        group.parentId = clampedJsonInt64(object.value(QStringLiteral("parentId")));
        group.name = object.value(QStringLiteral("name")).toString().left(256);
        group.color = object.value(QStringLiteral("color")).toString().left(64);
        group.icon = object.value(QStringLiteral("icon")).toString().left(128);
        if (group.id != 0 && !group.name.trimmed().isEmpty())
            importedGroups.append(group);
    }

    QHash<qint64, qint64> groupIdMap; // imported id -> local id
    const QVector<BookmarkGroup> existing = m_bookmarks->groups();
    QHash<qint64, QHash<QString, qint64>> existingByParentAndName;
    existingByParentAndName.reserve(existing.size());
    for (const BookmarkGroup &candidate : existing) {
        const qint64 parentKey = candidate.parentId > 0 ? candidate.parentId : 0;
        const QString nameKey = candidate.name.trimmed().toCaseFolded();
        QHash<QString, qint64> &siblings = existingByParentAndName[parentKey];
        if (!siblings.contains(nameKey)) // preserve first-match behavior
            siblings.insert(nameKey, candidate.id);
    }
    // Imported chain level per imported group id (0 = top level). Levels past
    // kMaxGroupImportDepth flatten to root, independent of array order (a
    // ready-queue pass can walk arbitrarily many in-order levels at once).
    QHash<qint64, int> levelByImportedId;
    levelByImportedId.reserve(importedGroups.size());
    const auto importGroup = [&](const BookmarkGroup &imported, qint64 parentId, int level) {
        const qint64 localParent =
            (parentId > 0 && level <= kMaxGroupImportDepth) ? parentId : 0;
        const int effLevel = localParent == 0 ? 0 : level;
        const QString nameKey = imported.name.trimmed().toCaseFolded();
        qint64 localId = 0;
        const auto parentIt = existingByParentAndName.constFind(localParent);
        if (parentIt != existingByParentAndName.cend()) {
            const auto nameIt = parentIt.value().constFind(nameKey);
            if (nameIt != parentIt.value().cend())
                localId = nameIt.value();
        }
        if (localId == 0) {
            localId = m_bookmarks->createGroup(imported.name, localParent, imported.color,
                                               imported.icon);
            if (localId != 0) {
                ++result.groupsImported;
                existingByParentAndName[localParent].insert(nameKey, localId);
            }
        }
        if (localId != 0)
            groupIdMap.insert(imported.id, localId);
        levelByImportedId.insert(imported.id, effLevel);
    };

    // The JSON array is name-ordered, so a child may appear before its
    // parent. Walk a stable, index-ordered ready queue to preserve the old
    // pass ordering without rescanning every pending group for each level.
    QSet<qint64> pendingGroupIds;
    QHash<qint64, int> firstIndexById;
    firstIndexById.reserve(importedGroups.size());
    for (int i = 0; i < importedGroups.size(); ++i) {
        const BookmarkGroup &group = importedGroups.at(i);
        pendingGroupIds.insert(group.id);
        if (!firstIndexById.contains(group.id))
            firstIndexById.insert(group.id, i);
    }
    QHash<qint64, QVector<int>> childrenByParent;
    childrenByParent.reserve(importedGroups.size());
    std::priority_queue<int, std::vector<int>, std::greater<int>> readyGroups;
    for (int i = 0; i < importedGroups.size(); ++i) {
        const BookmarkGroup &group = importedGroups.at(i);
        if (firstIndexById.value(group.id) != i)
            continue; // duplicate IDs were skipped after the first record
        childrenByParent[group.parentId].append(i);
        if (group.parentId == 0 || !pendingGroupIds.contains(group.parentId))
            readyGroups.push(i); // roots and references to missing parents
    }

    QVector<int> nextPass;
    nextPass.reserve(importedGroups.size());
    while (!readyGroups.empty()) {
        nextPass.clear();
        while (!readyGroups.empty()) {
            const int index = readyGroups.top();
            readyGroups.pop();
            const BookmarkGroup &imported = importedGroups.at(index);
            if (!pendingGroupIds.contains(imported.id))
                continue;
            const int level = imported.parentId != 0
                ? levelByImportedId.value(imported.parentId, -1) + 1
                : 0;
            importGroup(imported, groupIdMap.value(imported.parentId, 0), qMax(0, level));
            pendingGroupIds.remove(imported.id);

            const auto children = childrenByParent.constFind(imported.id);
            if (children == childrenByParent.cend())
                continue;
            for (const int childIndex : children.value()) {
                const BookmarkGroup &child = importedGroups.at(childIndex);
                if (!pendingGroupIds.contains(child.id))
                    continue;
                if (childIndex > index)
                    readyGroups.push(childIndex); // later in this scan pass
                else
                    nextPass.append(childIndex); // already passed this index
            }
        }
        for (const int index : nextPass)
            readyGroups.push(index);
    }

    // Malformed files (missing parents or cycles) stay importable as
    // top-level entries instead of being dropped.
    for (const BookmarkGroup &imported : importedGroups) {
        if (pendingGroupIds.contains(imported.id)) {
            importGroup(imported, 0, 0);
            pendingGroupIds.remove(imported.id); // duplicate array ids map once
        }
    }

    // --- entries -------------------------------------------------------------
    const auto applyImportedTags = [this, &result](qint64 entryId, const QStringList &tags) {
        for (const QString &tag : tags) {
            if (!m_storage->addTag(entryId, tag))
                return false;
            ++result.tagsImported;
        }
        return true;
    };

    QHash<QByteArray, qint64> entryIdByHash; // imported hash -> local id
    const int entryTotal = entryArray.size();
    int entryDone = 0;
    // Statements hoisted from the loop: one prepare, N executions (the loop
    // runs once per imported entry, up to the whole history).
    QSqlQuery findDuplicate(db);
    findDuplicate.prepare(QStringLiteral("SELECT id FROM entries WHERE content_hash = :h LIMIT 1"));
    QSqlQuery mergeUpdate(db);
    mergeUpdate.prepare(QStringLiteral(
        "UPDATE entries SET timestamp_ms = :ts, pinned = MAX(pinned, :p),"
        " use_count = MAX(use_count, :uc), sensitive = MAX(sensitive, :s)"
        " WHERE id = :id"));
    QSqlQuery fixUseCount(db);
    fixUseCount.prepare(QStringLiteral("UPDATE entries SET use_count = :uc WHERE id = :id"));
    const auto existingIdFor = [&findDuplicate](const QByteArray &hash, bool *ok) -> std::optional<qint64> {
        *ok = false;
        findDuplicate.bindValue(QStringLiteral(":h"), QString::fromLatin1(hash));
        if (!findDuplicate.exec())
            return std::nullopt;
        std::optional<qint64> found;
        if (findDuplicate.next())
            found = findDuplicate.value(0).toLongLong();
        *ok = true;
        return found;
    };
    for (const auto &value : entryArray) {
        if (isCanceled())
            return abortImport(tr("Import canceled after %1 of %2 entries — nothing was imported.")
                                   .arg(entryDone)
                                   .arg(entryTotal));
        ++entryDone;
        if (entryDone % 64 == 0 && progress)
            progress(entryDone, entryTotal);
        const QJsonObject object = value.toObject();
        ClipboardRecord record;
        record.hash = object.value(QStringLiteral("hash")).toString().toLatin1();
        // Hash is the dedup key (bound, never interpolated): accept the
        // historical non-hex test vectors too, but bound length so a crafted
        // file cannot bloat memory. An Overwrite replaces the whole history, so
        // an entry without a usable hash must abort the import instead of
        // being skipped after the wipe: that would report success with a
        // damaged or empty restore.
        if (record.hash.isEmpty() || record.hash.size() > 256) {
            if (mode == ImportMode::Overwrite)
                return abortImport(tr("Import aborted: entry %1 has a missing or invalid "
                                     "content hash — nothing was imported.")
                                       .arg(entryDone));
            ++result.entriesSkipped;
            continue;
        }
        const double timestampValue =
            object.value(QStringLiteral("timestamp")).toDouble();
        record.timestamp = timestampValue > 0.0
            ? qint64(qMin(timestampValue, kMaxImportTimestampMs))
            : 1;
        record.type = typeFromTag(object.value(QStringLiteral("type")).toString());
        record.textData = object.value(QStringLiteral("text")).toString().left(kMaxImportTextChars);
        const QString blobText = object.value(QStringLiteral("blob")).toString();
        bool blobTooLarge = blobText.size() > kMaxBlobBase64Chars;
        if (!blobTooLarge) {
            record.blobData = QByteArray::fromBase64(blobText.toLatin1());
            blobTooLarge = record.blobData.size() > kMaxBlobBytes;
        }
        if (blobTooLarge) {
            if (mode == ImportMode::Overwrite)
                return abortImport(tr("Import aborted: entry %1 payload exceeds the size limit "
                                      "— nothing was imported.").arg(entryDone));
            ++result.entriesSkipped;
            continue;
        }
        record.hasBlob = !record.blobData.isEmpty();
        record.preview = object.value(QStringLiteral("preview")).toString().left(4096);
        const double sizeValue = object.value(QStringLiteral("sizeBytes")).toDouble();
        record.sizeBytes = sizeValue > 0.0
            ? qint64(qMin(sizeValue, kMaxImportSizeBytes))
            : 0;
        // Charge the payload that is actually stored, not the exporter's
        // declaration (it can be stale or hand-edited): stats and the disk
        // cap must see the real row cost.
        record.sizeBytes = record.hasBlob && !record.blobData.isEmpty()
            ? qint64(record.blobData.size())
            : record.textData.toUtf8().size();
        record.pinned = object.value(QStringLiteral("pinned")).toBool(false);
        // Local-trust re-flag like the Klipper/CopyQ importers: a secret
        // un-flagged in a hand-edited (or detector-less) export must not
        // become eligible for non-sensitive exports here. Imported flags are
        // kept (OR), never cleared.
        record.sensitive = object.value(QStringLiteral("sensitive")).toBool(false)
            || SensitiveDataDetector::isSensitive(record.textData);
        record.useCount = qBound(0, object.value(QStringLiteral("useCount")).toInt(), 1000000000);
        record.sourceApp = object.value(QStringLiteral("sourceApp")).toString().left(256);
        record.sourceWindow = object.value(QStringLiteral("sourceWindow")).toString().left(512);
        record.ocrText = object.value(QStringLiteral("ocrText")).toString().left(1024 * 1024);
        QStringList tagNames;
        const QJsonArray tagArray = object.value(QStringLiteral("tags")).toArray();
        for (const QJsonValue &tagValue : tagArray) {
            if (tagNames.size() >= 20)
                break;
            const QString tag = tagValue.toString().trimmed().left(64);
            if (!tag.isEmpty())
                tagNames.append(tag);
        }

        bool lookupOk = false;
        const auto existingId = existingIdFor(record.hash, &lookupOk);
        if (!lookupOk)
            return abortImport(tr("Import failed while checking duplicates — nothing was imported."));
        if (existingId.has_value()) {
            entryIdByHash.insert(record.hash, *existingId);
            if (mode == ImportMode::SkipDuplicates) {
                ++result.entriesSkipped;
                continue;
            }
            if (mode == ImportMode::Merge) {
                ClipboardRecord existingRow;
                if (!m_storage->fetchFull(*existingId, &existingRow)) {
                    qWarning("egoboard: import could not read existing entry %llu",
                             static_cast<unsigned long long>(*existingId));
                    return abortImport(tr("Import failed while reading an existing entry."));
                }
                mergeUpdate.bindValue(
                        QStringLiteral(":ts"),
                        qMax(existingRow.timestamp, record.timestamp));
                mergeUpdate.bindValue(QStringLiteral(":p"), record.pinned ? 1 : 0);
                mergeUpdate.bindValue(QStringLiteral(":uc"), record.useCount);
                mergeUpdate.bindValue(QStringLiteral(":s"), record.sensitive ? 1 : 0);
                mergeUpdate.bindValue(QStringLiteral(":id"), *existingId);
                if (!mergeUpdate.exec()) {
                    // A failed metadata merge must not be reported as a
                    // successful merge (or leave a partial row behind):
                    // roll the whole import back and say so.
                    qWarning("egoboard: import merge failed: %s",
                             qPrintable(mergeUpdate.lastError().text()));
                    return abortImport(tr("Import failed while merging an existing entry: %1")
                                           .arg(mergeUpdate.lastError().text()));
                }
                if (!record.ocrText.isEmpty() && existingRow.ocrText.isEmpty()
                    && !m_storage->setOcrText(*existingId, record.ocrText))
                    return abortImport(tr("Import failed while restoring OCR text — nothing was imported."));
                if (!applyImportedTags(*existingId, tagNames))
                    return abortImport(tr("Import failed while restoring tags — nothing was imported."));
                ++result.entriesMerged;
                continue;
            }
            // Overwrite already wiped local history; a hash hit can only be a
            // duplicate inside this file, so keep its first occurrence.
            ++result.entriesSkipped;
            continue;
        }

        record.id = 0;
        const qint64 insertedId = m_storage->insertOrUpdate(record);
        if (insertedId == 0)
            return abortImport(tr("Import failed while inserting an entry — nothing was imported."));
        entryIdByHash.insert(record.hash, insertedId);
        ++result.entriesImported;
        // insertOrUpdate resets use_count; restore imported value.
        fixUseCount.bindValue(QStringLiteral(":uc"), record.useCount);
        fixUseCount.bindValue(QStringLiteral(":id"), insertedId);
        if (!fixUseCount.exec()) {
            qWarning("egoboard: import use-count restore failed: %s",
                     qPrintable(fixUseCount.lastError().text()));
            return abortImport(tr("Import failed while restoring an imported entry: %1")
                                   .arg(fixUseCount.lastError().text()));
        }
        if (!record.ocrText.isEmpty() && !m_storage->setOcrText(insertedId, record.ocrText))
            return abortImport(tr("Import failed while restoring OCR text — nothing was imported."));
        if (!applyImportedTags(insertedId, tagNames))
            return abortImport(tr("Import failed while restoring tags — nothing was imported."));
    }
    if (progress)
        progress(entryDone, entryTotal);

    // --- memberships ----------------------------------------------------------
    const QJsonArray membershipArray = root.value(QStringLiteral("memberships")).toArray();
    for (const auto &value : membershipArray) {
        const QJsonObject object = value.toObject();
        const QByteArray hash = object.value(QStringLiteral("entryHash")).toString().toLatin1();
        const qint64 importedGroupId =
            clampedJsonInt64(object.value(QStringLiteral("groupId")));
        const qint64 localGroupId = groupIdMap.value(importedGroupId, 0);
        const qint64 localEntryId = entryIdByHash.value(hash, 0);
        if (localGroupId != 0 && localEntryId != 0
            && !m_bookmarks->assignEntry(localEntryId, localGroupId))
            return abortImport(tr("Import failed while assigning groups — nothing was imported."));
    }

    // --- snippet library ------------------------------------------------------
    // Snippets have no stable identity across machines, so the name is the key:
    // an existing snippet with the same name is left untouched (Overwrite mode
    // started from an empty table and re-creates everything).
    const QJsonArray snippetArray = root.value(QStringLiteral("snippets")).toArray();
    QSet<QString> importedSnippetNames;
    for (const auto &value : snippetArray) {
        if (importedSnippetNames.size() >= 1000)
            break; // snippet library cap
        const QJsonObject object = value.toObject();
        const QString name = object.value(QStringLiteral("name")).toString().trimmed().left(128);
        const QString plainTemplate =
            object.value(QStringLiteral("template")).toString().left(64 * 1024);
        if (name.isEmpty() || plainTemplate.isEmpty())
            continue;
        const QString key = name.toCaseFolded();
        if (importedSnippetNames.contains(key))
            continue;

        QSqlQuery probe(db);
        probe.prepare(QStringLiteral("SELECT id FROM snippets WHERE name = :name LIMIT 1"));
        probe.bindValue(QStringLiteral(":name"), name);
        if (!probe.exec())
            return abortImport(tr("Import failed while reading snippets — nothing was imported."));
        if (probe.next()) {
            importedSnippetNames.insert(key);
            continue;
        }

        QSqlQuery insert(db);
        insert.prepare(QStringLiteral(
            "INSERT INTO snippets (name, template, shortcut, created_ms)"
            " VALUES (:name, :template, :shortcut, :created)"));
        insert.bindValue(QStringLiteral(":name"), name);
        insert.bindValue(QStringLiteral(":template"), plainTemplate);
        insert.bindValue(QStringLiteral(":shortcut"),
                         object.value(QStringLiteral("shortcut")).toString().left(128));
        insert.bindValue(QStringLiteral(":created"),
                         qMax<qint64>(0, clampedJsonInt64(
                                               object.value(QStringLiteral("createdMs")))));
        if (!insert.exec()) {
            qWarning("egoboard: snippet import failed: %s",
                     qPrintable(insert.lastError().text()));
            return abortImport(tr("Import failed while importing snippets — nothing was imported."));
        }
        importedSnippetNames.insert(key);
        ++result.snippetsImported;
    }

    // --- saved searches -------------------------------------------------------
    const QJsonArray searchArray = root.value(QStringLiteral("savedSearches")).toArray();
    for (const auto &value : searchArray) {
        const QJsonObject object = value.toObject();
        const QString name = object.value(QStringLiteral("name")).toString().trimmed().left(128);
        if (name.isEmpty())
            continue;
        FilterSpec filter =
            FilterSpec::fromJson(object.value(QStringLiteral("filter")).toObject());
        // Regex search bounds subject/time at scan time; still refuse invalid
        // or overlong patterns here.
        if (!filter.regexText.isEmpty()) {
            if (filter.regexText.size() > 200)
                continue;
            const QRegularExpression re(filter.regexText);
            if (!re.isValid())
                continue;
        }
        if (m_storage->addSavedSearch(name, filter) == 0)
            return abortImport(tr("Import failed while importing saved searches — nothing was imported."));
        ++result.savedSearchesImported;
    }

    if (isCanceled() || m_storage->bulkAborted())
        return abortImport(tr("Import canceled or failed before it finished — nothing was imported."));

    if (!m_storage->endBulk(true)) {
        m_storage->notifyStorageReset(); // reload state after the failed commit's rollback
        ImportResult failed;
        failed.error = tr("Import failed to commit — nothing was imported.");
        return failed;
    }

    m_storage->notifyStorageReset(); // one reload for the whole import
    result.ok = true;
    return result;
}

bool ExportImportManager::writeCsvExport(const ExportRequest &request,
                                         const QVector<ClipboardRecord> &entries,
                                         const QHash<qint64, QStringList> &tagsByEntry,
                                         QString *error,
                                         std::atomic<bool> *cancel, IoProgress progress,
                                         int progressBase, int progressTotal) const
{
    const auto isCanceled = [&] { return cancel && cancel->load(std::memory_order_relaxed); };
    QString out;
    out.reserve(entries.size() * 160);
    out += QStringLiteral(
        "timestamp,type,source_app,source_window,pinned,sensitive,use_count,tags,text\n");
    int done = 0;
    for (const ClipboardRecord &record : entries) {
        if (isCanceled()) {
            if (error)
                *error = tr("Export canceled after %1 of %2 entries — no file was written.")
                             .arg(progressBase + done)
                             .arg(progressTotal);
            return false;
        }
        const QString text = record.textData.isEmpty() ? record.preview : record.textData;
        const QString tags = tagsByEntry.value(record.id).join(QStringLiteral("; "));
        out += csvField(QDateTime::fromMSecsSinceEpoch(record.timestamp).toString(Qt::ISODateWithMs));
        out += QLatin1Char(',');
        out += csvField(QString::fromLatin1(contentTypeTag(record.type)));
        out += QLatin1Char(',');
        out += csvSafeQuotedField(record.sourceApp);
        out += QLatin1Char(',');
        out += csvSafeQuotedField(record.sourceWindow);
        out += QLatin1Char(',');
        out += record.pinned ? QLatin1Char('1') : QLatin1Char('0');
        out += QLatin1Char(',');
        out += record.sensitive ? QLatin1Char('1') : QLatin1Char('0');
        out += QLatin1Char(',');
        out += QString::number(record.useCount);
        out += QLatin1Char(',');
        out += csvSafeQuotedField(tags);
        out += QLatin1Char(',');
        out += csvSafeQuotedField(text);
        out += QLatin1Char('\n');
        if (++done % 64 == 0 && progress)
            progress(progressBase + done, progressTotal);
    }
    if (progress)
        progress(progressBase + done, progressTotal);
    return writeTextFile(request.path, out, error);
}

bool ExportImportManager::writeMarkdownExport(const ExportRequest &request,
                                              const QVector<ClipboardRecord> &entries,
                                              const QHash<qint64, QStringList> &tagsByEntry,
                                              QString *error, std::atomic<bool> *cancel,
                                              IoProgress progress, int progressBase,
                                              int progressTotal) const
{
    const auto isCanceled = [&] { return cancel && cancel->load(std::memory_order_relaxed); };
    QString out;
    out += QStringLiteral("# Egoboard history\n\n");
    out += tr("Exported %1 — %n entry/entries.", nullptr, entries.size())
               .arg(QDateTime::currentDateTime().toString(Qt::ISODate));
    out += QStringLiteral("\n");
    int done = 0;
    for (const ClipboardRecord &record : entries) {
        if (isCanceled()) {
            if (error)
                *error = tr("Export canceled after %1 of %2 entries — no file was written.")
                             .arg(progressBase + done)
                             .arg(progressTotal);
            return false;
        }
        out += QStringLiteral("\n## %1 · %2")
                   .arg(QDateTime::fromMSecsSinceEpoch(record.timestamp)
                            .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")),
                        QString::fromLatin1(contentTypeTag(record.type)));
        if (!record.sourceApp.isEmpty())
            out += QStringLiteral(" · ") + markdownSafeMetadata(record.sourceApp);
        if (record.pinned)
            out += QStringLiteral(" · pinned");
        if (record.sensitive)
            out += QStringLiteral(" · sensitive");
        out += QStringLiteral("\n");
        const QStringList tags = tagsByEntry.value(record.id);
        if (!tags.isEmpty()) {
            QStringList safeTags;
            safeTags.reserve(tags.size());
            for (const QString &tag : tags)
                safeTags.append(markdownSafeMetadata(tag));
            out += tr("Tags: %1\n").arg(safeTags.join(QStringLiteral(", ")));
        }
        if (record.sourceWindow.isEmpty() == false)
            out += tr("Window: %1\n").arg(markdownSafeMetadata(record.sourceWindow));
        const QString text = record.textData.isEmpty() ? record.preview : record.textData;
        const QString fence = markdownFence(text);
        out += QStringLiteral("\n") + fence + QStringLiteral("\n") + text + QStringLiteral("\n")
               + fence + QStringLiteral("\n");
        if (++done % 64 == 0 && progress)
            progress(progressBase + done, progressTotal);
    }
    if (progress)
        progress(progressBase + done, progressTotal);
    return writeTextFile(request.path, out, error);
}

bool ExportImportManager::writeHtmlExport(const ExportRequest &request,
                                          const QVector<ClipboardRecord> &entries,
                                          const QHash<qint64, QStringList> &tagsByEntry,
                                          QString *error,
                                          std::atomic<bool> *cancel, IoProgress progress,
                                          int progressBase, int progressTotal) const
{
    const auto isCanceled = [&] { return cancel && cancel->load(std::memory_order_relaxed); };
    QString out;
    out += QStringLiteral(
        "<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\">\n"
        "<title>Egoboard history</title>\n"
        "<style>body{font-family:sans-serif;margin:2rem;}"
        "table{border-collapse:collapse;width:100%;}"
        "th,td{border:1px solid #bbb;padding:4px 8px;vertical-align:top;text-align:left;}"
        "td.text{white-space:pre-wrap;max-width:60ch;}"
        "tr:nth-child(even){background:#f6f6f6;}</style></head>\n<body>\n");
    out += QStringLiteral("<h1>Egoboard history</h1>\n<p>")
           + htmlEscaped(tr("Exported %1 — %n entry/entries.", nullptr, entries.size())
                             .arg(QDateTime::currentDateTime().toString(Qt::ISODate)))
           + QStringLiteral("</p>\n<table>\n<thead><tr>");
    const QStringList headers{tr("Time"), tr("Type"), tr("Source"), tr("Tags"), tr("Text")};
    for (const QString &header : headers)
        out += QStringLiteral("<th>") + htmlEscaped(header) + QStringLiteral("</th>");
    out += QStringLiteral("</tr></thead>\n<tbody>\n");
    int done = 0;
    for (const ClipboardRecord &record : entries) {
        if (isCanceled()) {
            if (error)
                *error = tr("Export canceled after %1 of %2 entries — no file was written.")
                             .arg(progressBase + done)
                             .arg(progressTotal);
            return false;
        }
        const QString text = record.textData.isEmpty() ? record.preview : record.textData;
        QString source = record.sourceApp;
        if (!record.sourceWindow.isEmpty()) {
            source += source.isEmpty() ? record.sourceWindow
                                       : QStringLiteral(" — ") + record.sourceWindow;
        }
        QStringList flags;
        if (record.pinned)
            flags << tr("pinned");
        if (record.sensitive)
            flags << tr("sensitive");
        if (!flags.isEmpty())
            source += QStringLiteral(" (") + flags.join(QStringLiteral(", ")) + QLatin1Char(')');

        out += QStringLiteral("<tr><td>")
               + htmlEscaped(QDateTime::fromMSecsSinceEpoch(record.timestamp)
                                 .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")))
               + QStringLiteral("</td><td>")
               + htmlEscaped(QString::fromLatin1(contentTypeTag(record.type)))
               + QStringLiteral("</td><td>") + htmlEscaped(source) + QStringLiteral("</td><td>")
               + htmlEscaped(tagsByEntry.value(record.id).join(QStringLiteral(", ")))
               + QStringLiteral("</td><td class=\"text\">") + htmlEscaped(text)
               + QStringLiteral("</td></tr>\n");
        if (++done % 64 == 0 && progress)
            progress(progressBase + done, progressTotal);
    }
    if (progress)
        progress(progressBase + done, progressTotal);
    out += QStringLiteral("</tbody></table>\n</body></html>\n");
    return writeTextFile(request.path, out, error);
}

QString ExportImportManager::defaultKlipperPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
        + QStringLiteral("/klipper/history3.sqlite");
}

ExportImportManager::ImportResult
ExportImportManager::importKlipperHistory(const QString &databasePath, std::atomic<bool> *cancel,
                                          IoProgress progress)
{
    ImportResult result;
    const auto isCanceled = [&] { return cancel && cancel->load(std::memory_order_relaxed); };
    if (!QFile::exists(databasePath)) {
        result.error = tr("Klipper history not found: %1").arg(databasePath);
        return result;
    }

    // Read-only: Klipper may be running and holding its own connection.
    static std::atomic_int connectionCounter{0};
    const QString connectionName =
        QStringLiteral("egoboard-klipper-%1").arg(connectionCounter.fetch_add(1));
    // Size cap like the CopyQ/JSON importers: every row is materialized into
    // a QString before the insert loop, so a multi-gigabyte file would
    // allocate a multiple of its size on the GUI thread before the first
    // progress callback fires.
    constexpr qint64 kMaxKlipperFileBytes = 512LL * 1024 * 1024;
    if (QFileInfo(databasePath).size() > kMaxKlipperFileBytes) {
        result.error = tr("%1 is too large to import (max %2).")
                           .arg(databasePath, QLocale().formattedDataSize(kMaxKlipperFileBytes));
        return result;
    }
    QVector<ClipboardRecord> records;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
        db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
        db.setDatabaseName(databasePath);
        if (!db.open()) {
            result.error = tr("Cannot open %1: %2").arg(databasePath, db.lastError().text());
        } else {
            // The KF6 Klipper schema: main(uuid, added_time, last_used_time,
            // mimetypes, text, starred). Anything else is not a Klipper file.
            QSqlQuery query(db);
            if (!query.exec(QStringLiteral(
                    "SELECT text, added_time, last_used_time, starred FROM main"))) {
                result.error = tr("%1 is not a Klipper history database (%2)")
                                   .arg(databasePath, query.lastError().text());
            } else {
                constexpr int kMaxKlipperRows = 500000;
                constexpr int kMaxKlipperTextChars = 1024 * 1024;
                int readRows = 0;
                bool tooManyRows = false;
                while (query.next()) {
                    if (++readRows % 256 == 0 && isCanceled())
                        break; // the isCanceled() check below aborts before any import
                    if (records.size() >= kMaxKlipperRows) {
                        tooManyRows = true;
                        break;
                    }
                    const QString text =
                        query.value(0).toString().left(kMaxKlipperTextChars);
                    if (text.trimmed().isEmpty()) {
                        ++result.entriesSkipped; // image items carry no text
                        continue;
                    }
                    double added = query.value(1).toDouble();
                    const double used = query.value(2).toDouble();
                    if (!std::isfinite(added) || added <= 0)
                        added = used;
                    qint64 timestampMs = 1;
                    if (std::isfinite(added) && added > 0.0)
                        timestampMs = qint64(qMin(added * 1000.0, 9.0e15));

                    ClipboardRecord record;
                    record.type = ContentType::Text;
                    record.textData = text;
                    record.preview = singleLinePreview(text);
                    const QByteArray textUtf8 = text.toUtf8();
                    record.sizeBytes = textUtf8.size();
                    record.timestamp = timestampMs;
                    record.sourceApp = QStringLiteral("klipper");
                    record.pinned = query.value(3).toBool();
                    // Local-trust re-flag like CopyQ: imported secrets must be
                    // marked sensitive so non-sensitive exports skip them.
                    record.sensitive = SensitiveDataDetector::isSensitive(text);
                    QCryptographicHash entryHash(QCryptographicHash::Sha256);
                    entryHash.addData(QByteArray(contentTypeTag(record.type)) + '\0');
                    entryHash.addData(textUtf8);
                    record.hash = entryHash.result().toHex();
                    records.append(record);
                }
                if (tooManyRows) {
                    result.error = tr("%1 holds too many entries to import (max %2).")
                                       .arg(databasePath)
                                       .arg(kMaxKlipperRows);
                }
            }
            db.close();
        }
        db = QSqlDatabase(); // release the handle before removing the connection
    }
    QSqlDatabase::removeDatabase(connectionName);
    if (!result.error.isEmpty())
        return result;
    if (isCanceled()) {
        result.error = tr("Import canceled before it started — nothing was imported.");
        return result;
    }

    // One transaction and one refresh for the whole import.
    const bool bulk = m_storage->beginBulk();
    if (!bulk) {
        result.error = tr("Cannot start the import transaction — nothing was imported.");
        return result;
    }
    const int klipperTotal = records.size();
    int klipperDone = 0;
    const auto abortImport = [this](const QString &error) {
        m_storage->endBulk(false);
        ImportResult failed;
        failed.error = error;
        return failed;
    };
    for (const ClipboardRecord &record : records) {
        if (isCanceled()) {
            return abortImport(tr("Import canceled after %1 of %2 entries — nothing was imported.")
                                   .arg(klipperDone)
                                   .arg(klipperTotal));
        }
        ++klipperDone;
        if (klipperDone % 64 == 0 && progress)
            progress(klipperDone, klipperTotal);
        bool updatedExisting = false;
        // insertOrUpdate returns 0 only on failure (duplicates return the
        // existing id with updatedExisting=true): never miscount it as a skip.
        if (m_storage->insertOrUpdate(record, &updatedExisting) == 0)
            return abortImport(tr("Import failed while importing an entry — nothing was imported."));
        if (updatedExisting)
            ++result.entriesMerged;
        else
            ++result.entriesImported;
    }
    if (progress)
        progress(klipperDone, klipperTotal);
    if (isCanceled() || m_storage->bulkAborted())
        return abortImport(tr("Import canceled before it finished — nothing was imported."));
    if (!m_storage->endBulk(true)) {
        m_storage->notifyStorageReset();
        ImportResult failed;
        failed.error = tr("Import failed to commit — nothing was imported.");
        return failed;
    }

    m_storage->notifyStorageReset();
    result.ok = true;
    return result;
}

bool ExportImportManager::previewCopyQFile(const QString &path, CopyQPreview *preview,
                                           QString *error)
{
    if (!preview) {
        if (error)
            *error = tr("No CopyQ preview destination was provided.");
        return false;
    }
    preview->tabs.clear();
    preview->itemsPerTab.clear();
    preview->totalItems = 0;
    QString currentTab;
    const CopyQImport::TabStartVisitor onTabStart =
        [preview, &currentTab](const QString &tabName, int) {
            currentTab = tabName;
            preview->tabs.append(tabName);
            preview->itemsPerTab.insert(tabName, 0);
        };
    const CopyQImport::ItemVisitor onItem = [preview, &currentTab](const QVariantMap &) {
        ++preview->totalItems;
        ++preview->itemsPerTab[currentTab];
        return true;
    };
    // collectPayloads=false: count rows without decompressing a single item,
    // so previewing on the GUI thread stays cheap and memory-flat.
    QString parseError;
    if (!CopyQImport::streamCopyQItems(path, false, onTabStart, onItem, &parseError)) {
        if (error)
            *error = parseError.isEmpty() ? tr("Could not read the CopyQ file.") : parseError;
        return false;
    }
    return true;
}

ExportImportManager::ImportResult ExportImportManager::importCopyQFile(
    const QString &path, ImportMode mode, std::atomic<bool> *cancel, IoProgress progress)
{
    ImportResult result;
    const auto isCanceled = [&] { return cancel && cancel->load(std::memory_order_relaxed); };
    if (isCanceled()) {
        result.error = tr("Import canceled before it started — nothing was imported.");
        return result;
    }

    // CopyQ carries history only (tabs are flattened, groups have no mapping):
    // Overwrite replaces the history and keeps the user's groups/tags. Items
    // are streamed one at a time inside the transaction, so cancel or a parse
    // error rolls back even an Overwrite wipe and memory stays flat.
    const bool bulk = m_storage->beginBulk();
    if (!bulk) {
        // Without the transaction, Overwrite's clearHistory would commit on
        // its own and a later cancel/failure could leave partial data.
        result.error = tr("Cannot start the import transaction — nothing was imported.");
        return result;
    }
    const auto failImport = [this](const QString &error) {
        m_storage->endBulk(false); // roll back: a canceled/failed import imports nothing
        ImportResult failed;
        failed.error = error;
        return failed;
    };
    if (mode == ImportMode::Overwrite) {
        m_storage->clearHistory(true);
        if (m_storage->bulkAborted())
            return failImport(tr("Import failed while clearing history — nothing was imported."));
    }

    QSqlDatabase db = m_storage->database();
    QSqlQuery duplicateProbe(db);
    duplicateProbe.prepare(QStringLiteral("SELECT id FROM entries WHERE content_hash = :h LIMIT 1"));
    const auto existsFor = [&duplicateProbe](const QByteArray &hash) -> std::optional<qint64> {
        duplicateProbe.bindValue(QStringLiteral(":h"), QString::fromLatin1(hash));
        if (duplicateProbe.exec() && duplicateProbe.next())
            return duplicateProbe.value(0).toLongLong();
        return std::nullopt;
    };

    const qint64 baseMs = QDateTime::currentMSecsSinceEpoch();
    QString currentTab;
    int totalRowsSeen = 0;
    int done = 0;
    QString abortReason;
    const CopyQImport::TabStartVisitor onTabStart =
        [&currentTab, &totalRowsSeen](const QString &tabName, int rowCount) {
            currentTab = tabName;
            totalRowsSeen += rowCount;
        };
    const CopyQImport::ItemVisitor onItem = [&](const QVariantMap &data) -> bool {
        if (isCanceled()) {
            abortReason = tr("Import canceled after %1 entries — nothing was imported.").arg(done);
            return false;
        }
        ++done;
        ClipboardRecord record;
        // First row keeps the newest timestamp so file order survives.
        record.timestamp = qMax<qint64>(1, baseMs - (done - 1));
        record.sourceApp = QStringLiteral("copyq");
        record.sourceWindow = currentTab.left(512);
        QString skipReason;
        const bool convertible = CopyQImport::toRecord(data, &record, &skipReason);
        const bool skipDuplicate = convertible && mode == ImportMode::SkipDuplicates
            && existsFor(record.hash).has_value();
        if (!convertible || skipDuplicate) {
            ++result.entriesSkipped;
        } else {
            // Local-trust re-flag: sensitive-looking imports are marked even
            // though the payload itself is kept verbatim.
            if ((record.type == ContentType::Text || record.type == ContentType::RichText
                 || record.type == ContentType::Files)
                && SensitiveDataDetector::isSensitive(record.textData))
                record.sensitive = true;
            bool updatedExisting = false;
            if (m_storage->insertOrUpdate(record, &updatedExisting) == 0) {
                abortReason = tr("Import failed while inserting an entry — nothing was imported.");
                return false;
            }
            if (updatedExisting)
                ++result.entriesMerged;
            else
                ++result.entriesImported;
        }
        if (done % 64 == 0 && progress)
            progress(done, qMax(done, totalRowsSeen));
        return true;
    };

    QString parseError;
    const bool streamed = CopyQImport::streamCopyQItems(path, true, onTabStart, onItem, &parseError);
    if (progress)
        progress(done, qMax(done, totalRowsSeen));
    if (!streamed || isCanceled() || m_storage->bulkAborted()) {
        if (abortReason.isEmpty())
            abortReason = isCanceled()
                ? tr("Import canceled before it finished — nothing was imported.")
                : (!parseError.isEmpty() ? parseError
                                         : tr("Import failed while reading the CopyQ file — nothing was imported."));
        return failImport(abortReason);
    }
    if (!m_storage->endBulk(true)) {
        m_storage->notifyStorageReset();
        ImportResult failed;
        failed.error = tr("Import failed to commit — nothing was imported.");
        return failed;
    }

    m_storage->notifyStorageReset(); // one reload for the whole import
    result.ok = true;
    return result;
}

QStringList ExportImportManager::listBackups(const QString &folder)
{
    QStringList newestFirst = backupFiles(folder);
    std::reverse(newestFirst.begin(), newestFirst.end());
    return newestFirst;
}

int ExportImportManager::pruneBackups(const QString &folder, int keep)
{
    if (keep <= 0)
        return 0; // 0 = keep everything
    const QStringList files = backupFiles(folder); // oldest first
    if (files.size() <= keep)
        return 0;
    int removed = 0;
    for (int i = 0; i < files.size() - keep; ++i) {
        const QFileInfo info(files.at(i));
        const bool deleted = info.isDir() ? QDir(files.at(i)).removeRecursively()
                                          : QFile::remove(files.at(i));
        if (deleted)
            ++removed;
    }
    return removed;
}

ExportImportManager::BackupResult ExportImportManager::writeBackup(const QString &folder, int keep,
                                                                   std::atomic<bool> *cancel,
                                                                   IoProgress progress)
{
    BackupResult result;
    if (folder.trimmed().isEmpty()) {
        result.error = tr("No backup folder is configured.");
        return result;
    }
    QDir dir(folder);
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        result.error = tr("Cannot create the backup folder %1.").arg(folder);
        return result;
    }
    // Backups hold secrets: the folder must not be world-readable.
    QFile::setPermissions(folder, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    if (cancel && cancel->load(std::memory_order_relaxed)) {
        result.error = tr("Backup canceled before it started — no file was written.");
        return result;
    }

    // Millisecond precision plus a zero-padded sequence keeps name order
    // chronological even when several backups land in the same millisecond.
    // NewOnly through the write (no exists-then-truncate window): a predicted
    // symlink must not clobber an arbitrary user file.
    const QString stamp = QDateTime::currentDateTime().toString(
        QStringLiteral("yyyyMMdd-HHmmss-zzz"));
    QString path;
    QFile probe;
    bool reserved = false;
    for (int sequence = 1; sequence < 10000; ++sequence) {
        path = dir.filePath(QString::fromLatin1(kBackupPrefix) + stamp
                            + QStringLiteral("-%1.json").arg(sequence, 3, 10, QLatin1Char('0')));
        probe.setFileName(path);
        if (probe.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            reserved = true;
            break;
        }
        if (probe.error() != QFile::FileError::OpenError)
            break;
    }
    if (!reserved) {
        result.error = tr("Cannot create a backup file in %1: %2").arg(folder, probe.errorString());
        return result;
    }
    probe.close();
    // The NewOnly reservation above proved this path is our own inode (not a
    // planted symlink); exportToFile truncates that same file below.
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);

    ExportRequest request;
    request.scope = Scope::Everything;
    request.path = path;
    request.includeSensitive = true; // backups restore faithfully; 0600 + owned dir
    QString error;
    if (!exportToFile(request, &error, cancel, progress)) {
        result.error = error;
        QFile::remove(path); // cancel/failure writes no file
        return result;
    }
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);

    result.ok = true;
    result.path = path;
    result.pruned = pruneBackups(folder, keep);
    return result;
}
