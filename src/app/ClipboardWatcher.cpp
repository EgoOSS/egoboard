#include "ClipboardWatcher.h"

#include "ActiveWindowTracker.h"
#include "CaptureGate.h"
#include "ClipboardText.h"
#include "SettingsManager.h"
#include "SensitiveDataDetector.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDebug>
#include <QDateTime>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMimeData>
#include <QRegularExpression>
#include <QTextDocument>

#include <climits>

namespace {

constexpr int kMaxPathCount = 64; // beyond this, treat as plain text
// Bounded by the shared CaptureGate window (kGraceMs) instead of a per-path
// token: the gate matches by payload hash, so an interleaved genuine copy is
// never swallowed.

// Preview-only head cap: singleLine() collapses whitespace over the whole
// string otherwise, which would spend O(n) on a 180-character label for an
// uncapped huge payload.
constexpr int kPreviewChars = 8192;
// Custom sensitive regex budgets (shared with WlrDataControlHelper through
// SensitiveDataDetector): all custom patterns share one wall-clock budget so
// a set of pathological imported patterns cannot stack into a GUI stall.
constexpr int kCustomPatternScanChars = 20000;
constexpr qint64 kCustomMatchBudgetMs = 100;
constexpr qint64 kCustomRedactBudgetMs = 150;

// Single hash definition lives on ClipboardRecord::hashPayload (shared with
// WlrDataControlHelper and the self-write capture gate).
QByteArray hashPayload(ContentType type, const QByteArray &payload)
{
    return ClipboardRecord::hashPayload(type, payload);
}

QString singleLine(const QString &text, int maxLength = 180)
{
    QString head = text.left(kPreviewChars);
    // Never split a surrogate pair at the preview boundary.
    if (!head.isEmpty() && head.back().isHighSurrogate())
        head.chop(1);
    QString line = head.simplified();
    if (line.size() > maxLength)
        line = line.left(maxLength - 1) + QChar(0x2026);
    return line;
}

QString humanSize(qint64 bytes)
{
    if (bytes < 1024)
        return QStringLiteral("%1 B").arg(bytes);
    if (bytes < 1024 * 1024)
        return QStringLiteral("%1 kB").arg(bytes / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
}

// Clip text to a UTF-8 byte budget without splitting a multi-byte sequence.
// The previous implementation decremented by one QChar and re-encoded the
// whole prefix each step: O(n^2) and a GUI-thread freeze on oversized
// clipboards. A binary search over character counts is O(n log n) worst case
// and only runs when the payload actually exceeds the cap.
struct ClippedText {
    QString text;
    qint64 sizeBytes = 0;
    bool truncated = false;
};

ClippedText clipUtf8(const QString &text, qint64 maxBytes)
{
    if (maxBytes <= 0) { // 0 = unlimited, matching the capture paths
        const QByteArray utf8 = text.toUtf8();
        return {text, utf8.size(), false};
    }
    const QByteArray full = text.toUtf8();
    if (full.size() <= maxBytes)
        return {text, full.size(), false};
    // A surrogate pair is 2 UTF-16 units / 4 UTF-8 bytes, so the fitting
    // prefix is never below maxBytes/4; start there to shorten the search.
    int lo = qMin<int>(text.size(), int(maxBytes / 4));
    int hi = text.size();
    while (lo < hi) {
        const int mid = lo + (hi - lo + 1) / 2;
        if (text.left(mid).toUtf8().size() <= maxBytes)
            lo = mid;
        else
            hi = mid - 1;
    }
    const QString clipped = text.left(lo);
    return {clipped, clipped.toUtf8().size(), true};
}

// True when every non-empty line is an absolute path to an existing local file.
bool isFilePathList(const QString &text, QStringList *pathsOut)
{
    const QStringList lines = text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    if (lines.isEmpty() || lines.size() > kMaxPathCount)
        return false;
    QStringList paths;
    for (const QString &line : lines) {
        const QString trimmed = line.trimmed();
        if (!trimmed.startsWith(QLatin1Char('/')))
            return false;
        if (!QFileInfo::exists(trimmed))
            return false;
        paths.append(trimmed);
    }
    if (pathsOut)
        *pathsOut = paths;
    return true;
}

// Capture-type filter: false when the user opted out of recording this type.
bool captureTypeEnabled(const SettingsManager *settings, ContentType type)
{
    return !settings || settings->captureTypeEnabled(type);
}

bool isSensitiveWithCustom(const QString &text, SettingsManager *settings)
{
    if (SensitiveDataDetector::isSensitive(text))
        return true;
    if (!settings)
        return false;
    return SensitiveDataDetector::isCustomSensitive(
        text, settings->compiledCustomSensitivePatterns(), kCustomPatternScanChars,
        kCustomMatchBudgetMs);
}

QStringList customKinds(const QString &text, SettingsManager *settings)
{
    QStringList out = SensitiveDataDetector::kinds(text);
    if (!settings)
        return out;
    const QStringList custom = SensitiveDataDetector::customSensitiveKinds(
        text, settings->compiledCustomSensitivePatterns(), kCustomPatternScanChars,
        kCustomMatchBudgetMs);
    for (const QString &kind : custom) {
        if (!out.contains(kind))
            out.append(kind);
    }
    return out;
}

// Replaces custom pattern matches on a private candidate and commits to *text
// ONLY when every pattern finished within the shared time budget. Returns
// false on timeout leaving *text untouched so callers never persist partial
// or unredacted secrets.
bool redactCustomPatterns(QString *text, SettingsManager *settings, QStringList *kindsOut)
{
    if (!settings || !text || text->isEmpty())
        return true;
    QString candidate = *text;
    QStringList kinds;
    const bool ok = SensitiveDataDetector::redactCustom(
        &candidate, settings->compiledCustomSensitivePatterns(), &kinds, kCustomRedactBudgetMs);
    if (!ok)
        return false;
    *text = candidate;
    if (kindsOut)
        kindsOut->append(kinds);
    return true;
}

// Redact mode: replaces detected secrets in a Text/RichText record payload
// with "••••", re-hashing from the redacted content so dedup and FTS stay
// consistent. Returns the kinds actually redacted (empty when nothing was).
// Sets *completed=false when custom redaction timed out; caller must drop the
// record then instead of persisting unredacted or half-redacted text.
QStringList applyRedaction(ClipboardRecord *record, const QString &plainSource,
                           SettingsManager *settings, bool *completed)
{
    if (completed)
        *completed = true;
    if (!record || (record->type != ContentType::Text && record->type != ContentType::RichText))
        return {};
    const QStringList enabledKinds = settings ? settings->redactKinds() : QStringList();
    QStringList redactedKinds;

    if (record->type == ContentType::Text) {
        SensitiveDataDetector::RedactionResult result =
            SensitiveDataDetector::redact(record->textData, enabledKinds);
        QStringList custom;
        if (!redactCustomPatterns(&result.text, settings, &custom)) {
            if (completed)
                *completed = false;
            return {};
        }
        if (result.redactedCount == 0 && custom.isEmpty())
            return {};
        const bool truncated = record->preview.endsWith(QChar(0x2026));
        record->textData = result.text;
        // One UTF-8 payload: size and hash come from the same bytes.
        const QByteArray utf8 = result.text.toUtf8();
        record->sizeBytes = utf8.size();
        record->preview = singleLine(result.text);
        if (truncated)
            record->preview += QStringLiteral(" …");
        record->hash = hashPayload(ContentType::Text, utf8);
        record->sensitive = true;
        redactedKinds = result.redactedKinds;
        for (const QString &kind : custom)
            if (!redactedKinds.contains(kind))
                redactedKinds.append(kind);
        return redactedKinds;
    }

    // RichText: the HTML payload is the source of truth (what gets stored).
    SensitiveDataDetector::RedactionResult html =
        SensitiveDataDetector::redact(record->textData, enabledKinds);
    QStringList htmlCustom;
    if (!redactCustomPatterns(&html.text, settings, &htmlCustom)) {
        if (completed)
            *completed = false;
        return {};
    }
    if (html.redactedCount == 0 && htmlCustom.isEmpty()) {
        // The raw HTML did not match (for example an entity-encoded secret),
        // but the visible text did. Never persist the unredacted payload in
        // Redact mode: fall back to a redacted plain-text record.
        SensitiveDataDetector::RedactionResult plain =
            SensitiveDataDetector::redact(plainSource.left(1024 * 1024), enabledKinds);
        QStringList plainCustom;
        if (!redactCustomPatterns(&plain.text, settings, &plainCustom)) {
            if (completed)
                *completed = false;
            return {};
        }
        if (plain.redactedCount == 0 && plainCustom.isEmpty())
            return {};
        const bool truncated = record->preview.endsWith(QChar(0x2026));
        record->type = ContentType::Text;
        record->textData = plain.text;
        const QByteArray plainUtf8 = plain.text.toUtf8();
        record->sizeBytes = plainUtf8.size();
        record->preview = singleLine(plain.text);
        if (truncated)
            record->preview += QStringLiteral(" …");
        record->hash = hashPayload(ContentType::Text, plainUtf8);
        record->sensitive = true;
        redactedKinds = plain.redactedKinds;
        for (const QString &kind : plainCustom)
            if (!redactedKinds.contains(kind))
                redactedKinds.append(kind);
        return redactedKinds;
    }
    // The plain text is used only for the preview (capped at 180 chars by
    // singleLine); redacting the whole source would repeat the HTML pass on
    // an unbounded string for a display label.
    constexpr int kPreviewPlainChars = 4096;
    const QString plainPreview = plainSource.left(kPreviewPlainChars);
    SensitiveDataDetector::RedactionResult plain =
        SensitiveDataDetector::redact(plainPreview, enabledKinds);
    QStringList ignoredCustom;
    if (!redactCustomPatterns(&plain.text, settings, &ignoredCustom)) {
        if (completed)
            *completed = false;
        return {};
    }
    const bool truncated = record->preview.endsWith(QChar(0x2026));
    record->textData = html.text;
    // One UTF-8 payload: size and hash come from the same bytes.
    const QByteArray htmlUtf8 = html.text.toUtf8();
    record->sizeBytes = htmlUtf8.size();
    record->preview = singleLine(plain.text);
    if (truncated)
        record->preview += QStringLiteral(" …");
    record->hash = hashPayload(ContentType::RichText, htmlUtf8);
    record->sensitive = true;
    redactedKinds = html.redactedKinds;
    for (const QString &kind : htmlCustom)
        if (!redactedKinds.contains(kind))
            redactedKinds.append(kind);
    return redactedKinds;
}

} // namespace

ClipboardWatcher::ClipboardWatcher(QClipboard *clipboard, SettingsManager *settings,
                                   IActiveWindowTracker *activeWindow, QObject *parent)
    : QObject(parent)
    , m_clipboard(clipboard)
    , m_settings(settings)
    , m_activeWindow(activeWindow)
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(settings ? settings->debounceMs() : 250);
    connect(&m_debounce, &QTimer::timeout, this, &ClipboardWatcher::processPending);
    // The primary-selection connection follows the live setting (P4-11):
    // toggling "Monitor primary selection" connects/disconnects without a
    // restart. The first sync runs after start() arms the dataChanged
    // connection; this hook keeps it current afterwards.
    if (m_settings)
        connect(m_settings, &SettingsManager::changed, this,
                &ClipboardWatcher::syncPrimarySelection);
}

void ClipboardWatcher::start()
{
    if (m_started)
        return;
    m_started = true;
    connect(m_clipboard, &QClipboard::dataChanged, this,
            [this] { onClipboardChanged(QClipboard::Clipboard); });
    syncPrimarySelection();
    // Capture whatever is on the clipboard right now so a fresh install has
    // a sensible first entry (data-control also sends initial selection on
    // device bind, so only run when data-control does not already own capture).
    QTimer::singleShot(500, this, [this] {
        // Skip when data-control owns capture or a real clipboard change is
        // already debouncing (its own processPending has the right snapshot).
        if (m_dataControlActive || m_debounce.isActive())
            return;
        m_pendingMode = QClipboard::Clipboard;
        m_hasPendingSource = false;
        processPending();
    });
}

void ClipboardWatcher::syncPrimarySelection()
{
    if (!m_started || !m_clipboard)
        return;
    const bool want = m_settings && m_settings->monitorPrimarySelection();
    if (want == m_primaryConnected)
        return;
    if (want) {
        connect(m_clipboard, &QClipboard::selectionChanged, this,
                [this] { onClipboardChanged(QClipboard::Selection); });
    } else {
        disconnect(m_clipboard, &QClipboard::selectionChanged, this, nullptr);
    }
    m_primaryConnected = want;
}

void ClipboardWatcher::setDataControlActive(bool active)
{
    if (m_dataControlActive == active)
        return;
    m_dataControlActive = active;
    if (active) {
        // Cancel any QClipboard debounce that has not fired yet: ownership of
        // Wayland capture moved to the data-control device.
        m_debounce.stop();
        m_hasPendingSource = false;
    }
}

void ClipboardWatcher::onClipboardChanged(QClipboard::Mode mode)
{
    // Kept as a guard even though syncPrimarySelection() only connects the
    // signal while enabled: a signal already queued when the setting flips
    // must not capture while disabled.
    if (mode == QClipboard::Selection
        && !(m_settings && m_settings->monitorPrimarySelection()))
        return;
    if (m_dataControlActive)
        return; // WlrDataControlHelper observes this selection focus-free
    m_pendingMode = mode;
    // Snapshot attribution NOW, at the change event — before the debounce
    // window in which the user can switch to another window.
    m_pendingSource = m_activeWindow ? m_activeWindow->activeWindow() : ActiveWindowInfo{};
    m_hasPendingSource = true;
    m_debounce.start();
}

void ClipboardWatcher::processPending()
{
    if (m_dataControlActive)
        return; // external data-control path handles capture
    if (m_paused) {
        // The debounce coalesced this change; dropping it silently made
        // "why wasn't my copy saved?" undebuggable. Log once per dropped
        // (coalesced) capture without leaking the clipboard content.
        qInfo("egoboard: dropping clipboard capture while paused (mode=%d)",
              int(m_pendingMode));
        return; // capture paused (manual or session locked)
    }

    const QMimeData *mimeData = m_clipboard->mimeData(m_pendingMode);
    if (!mimeData)
        return;

    ClipboardRecord record = buildRecord(mimeData);
    if (record.hash.isEmpty())
        return; // nothing we care about (e.g. unknown formats)

    // Shared self-write gate (one for both capture paths): egoboard's own
    // clipboard writes registered the hash they produce, so the echo of a
    // paste-back is dropped here instead of being recorded as a new entry.
    if (m_gate && m_gate->suppressIfOwn(record.hash)) {
        emit suppressedOwnChange();
        return;
    }

    if (!captureTypeEnabled(m_settings, record.type))
        return; // capture-type filter: this content type is not recorded

    record.timestamp = QDateTime::currentMSecsSinceEpoch();
    // Use the source snapshotted at the change event when one was armed;
    // direct processPending() callers without a change event fall back to
    // querying now and consume no snapshot.
    const ActiveWindowInfo source =
        m_hasPendingSource
            ? m_pendingSource
            : (m_activeWindow ? m_activeWindow->activeWindow() : ActiveWindowInfo{});
    m_hasPendingSource = false;
    record.sourceApp = source.appIdentifier;
    record.sourceWindow = source.windowTitle;
    if (m_settings && !record.sourceApp.isEmpty() && m_settings->isSourceIgnored(record.sourceApp))
        return; // per-app ignore rule (runs before any sensitive-data policy)

    // Sensitive-data policy applies to anything that carries text. An
    // HTML-only copy has no text/plain flavor; derive its visible text from
    // the (already size-capped) stored HTML so omitting the plain flavor
    // cannot bypass Exclude/Mark/Redact.
    QString text = ClipboardText::plainText(mimeData);
    if (text.isEmpty() && record.type == ContentType::RichText && !record.textData.isEmpty()) {
        QTextDocument document;
        document.setHtml(record.textData);
        text = document.toPlainText();
    }
    if (!text.isEmpty()) {
        const auto mode = m_settings ? m_settings->sensitiveMode()
                                     : SettingsManager::SensitiveMode::Off;
        if (mode == SettingsManager::SensitiveMode::Exclude
            && isSensitiveWithCustom(text, m_settings)) {
            emit excludedSensitive(customKinds(text, m_settings).join(QStringLiteral(", ")));
            return;
        }
        if (mode == SettingsManager::SensitiveMode::Mark)
            record.sensitive = isSensitiveWithCustom(text, m_settings);
        if (mode == SettingsManager::SensitiveMode::Redact) {
            bool redactComplete = true;
            const QStringList kinds =
                applyRedaction(&record, text, m_settings, &redactComplete);
            if (!redactComplete) {
                // Custom redaction timed out: never persist unredacted or
                // half-redacted secrets — drop and notify like Exclude.
                emit excludedSensitive(customKinds(text, m_settings).join(QStringLiteral(", ")));
                return;
            }
            if (!kinds.isEmpty())
                emit redactedSensitive(kinds.join(QStringLiteral(", ")));
        }
    }
    emit captured(record);
}

ClipboardRecord ClipboardWatcher::buildRecord(const QMimeData *mimeData) const
{
    // On Wayland, touching formats() first makes Qt fetch the offer details
    // before any typed accessors are queried.
    mimeData->formats();

    const qint64 maxBytes = m_settings ? m_settings->maxItemBytes() : 5 * 1024 * 1024;
    const qint64 maxImageBytes = m_settings ? m_settings->maxImageBytes() : maxBytes;
    ClipboardRecord record;

    if (mimeData->hasImage()) {
        const QImage image = qvariant_cast<QImage>(mimeData->imageData());
        if (image.isNull())
            return record;
        // Bound decompression: a malicious clipboard can advertise a huge
        // image whose bitmap dwarfs the byte cap.
        constexpr qint64 kMaxPixels = 16 * 1024 * 1024;
        const qint64 pixels = qint64(image.width()) * qint64(image.height());
        if (pixels <= 0 || pixels > kMaxPixels) {
            record.type = ContentType::Image;
            record.preview = QStringLiteral("Image %1×%2 · not stored (too large)")
                                 .arg(image.width())
                                 .arg(image.height());
            record.hash = hashPayload(ContentType::Image, QByteArray::number(pixels));
            return record;
        }
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "PNG");
        record.type = ContentType::Image;
        record.sizeBytes = png.size();
        const qint64 imgCap = maxImageBytes > 0 ? maxImageBytes : maxBytes;
        if (imgCap <= 0 || png.size() <= imgCap) {
            record.blobData = png;
            record.hasBlob = true;
            record.preview = QStringLiteral("Image %1×%2 · %3")
                                 .arg(image.width())
                                 .arg(image.height())
                                 .arg(humanSize(png.size()));
        } else {
            record.preview = QStringLiteral("Image %1×%2 · not stored (exceeds %3)")
                                 .arg(image.width())
                                 .arg(image.height())
                                 .arg(humanSize(imgCap));
        }
        record.hash = hashPayload(ContentType::Image, png);
        return record;
    }

    if (mimeData->hasUrls()) {
        const QList<QUrl> urls = mimeData->urls();
        QStringList paths;
        bool allLocal = !urls.isEmpty();
        for (const QUrl &url : urls) {
            if (!url.isLocalFile()) {
                allLocal = false;
                break;
            }
            paths.append(url.toLocalFile());
        }
        if (allLocal) {
            QJsonArray array;
            for (const QString &path : paths)
                array.append(path);
            // One UTF-8 payload: text, size and hash come from the same bytes
            // (re-encoding record.textData would redo the full conversion).
            const QByteArray json = QJsonDocument(array).toJson(QJsonDocument::Compact);
            if (maxBytes <= 0 || json.size() <= maxBytes) {
                record.type = ContentType::Files;
                record.textData = QString::fromUtf8(json);
                record.sizeBytes = json.size();
                QString names;
                for (const QString &path : paths) {
                    if (!names.isEmpty())
                        names += QStringLiteral(", ");
                    names += QFileInfo(path).fileName();
                }
                record.preview = QStringLiteral("%1 %2: %3")
                                     .arg(paths.size())
                                     .arg(paths.size() == 1 ? QStringLiteral("file")
                                                            : QStringLiteral("files"))
                                     .arg(singleLine(names));
                record.hash = hashPayload(ContentType::Files, json);
                return record;
            }
            // The path list itself exceeds the cap: keep a bounded text copy
            // of the paths rather than a truncated (invalid) JSON document.
            const ClippedText clipped = clipUtf8(paths.join(QLatin1Char('\n')), maxBytes);
            record.type = ContentType::Text;
            record.textData = clipped.text;
            record.sizeBytes = clipped.sizeBytes;
            record.preview = QStringLiteral("%1 %2: list truncated to fit")
                                 .arg(paths.size())
                                 .arg(paths.size() == 1 ? QStringLiteral("file")
                                                        : QStringLiteral("files"));
            if (clipped.truncated)
                record.preview += QStringLiteral(" …");
            record.hash = hashPayload(ContentType::Text, clipped.text.toUtf8());
            return record;
        }
        // non-local URLs fall through to text handling below
    }

    if (mimeData->hasHtml()) {
        record.type = ContentType::RichText;
        const ClippedText html = clipUtf8(mimeData->html(), maxBytes);
        record.textData = html.text;
        // One UTF-8 payload: size and hash come from the same bytes.
        record.sizeBytes = html.sizeBytes;
        const QString plain = ClipboardText::plainText(mimeData);
        record.preview = singleLine(plain);
        if (html.truncated)
            record.preview += QStringLiteral(" …");
        record.hash = hashPayload(ContentType::RichText, html.text.toUtf8());
        return record;
    }

    if (mimeData->hasText()) {
        QString text = mimeData->text();
        if (text.isEmpty())
            return record;

        QStringList paths;
        if (isFilePathList(text, &paths)) {
            QJsonArray array;
            for (const QString &path : paths)
                array.append(path);
            // One UTF-8 payload: text, size and hash come from the same bytes.
            const QByteArray json = QJsonDocument(array).toJson(QJsonDocument::Compact);
            if (maxBytes <= 0 || json.size() <= maxBytes) {
                record.type = ContentType::Files;
                record.textData = QString::fromUtf8(json);
                record.sizeBytes = json.size();
                QString names;
                for (const QString &path : paths) {
                    if (!names.isEmpty())
                        names += QStringLiteral(", ");
                    names += QFileInfo(path).fileName();
                }
                record.preview = QStringLiteral("%1 %2: %3")
                                     .arg(paths.size())
                                     .arg(paths.size() == 1 ? QStringLiteral("file")
                                                            : QStringLiteral("files"))
                                     .arg(singleLine(names));
                record.hash = hashPayload(ContentType::Files, json);
                return record;
            }
            // Same cap as URL lists: a path list too large for the item budget
            // stays text, bounded and honest about the truncation.
            const ClippedText clipped = clipUtf8(text, maxBytes);
            record.type = ContentType::Text;
            record.textData = clipped.text;
            record.sizeBytes = clipped.sizeBytes;
            record.preview = QStringLiteral("%1 %2: list truncated to fit")
                                 .arg(paths.size())
                                 .arg(paths.size() == 1 ? QStringLiteral("file")
                                                        : QStringLiteral("files"));
            if (clipped.truncated)
                record.preview += QStringLiteral(" …");
            record.hash = hashPayload(ContentType::Text, clipped.text.toUtf8());
            return record;
        }

        const ClippedText clipped = clipUtf8(text, maxBytes);
        record.type = ContentType::Text;
        record.textData = clipped.text;
        // One UTF-8 payload: size and hash come from the same bytes.
        record.sizeBytes = clipped.sizeBytes;
        record.preview = singleLine(clipped.text);
        if (clipped.truncated)
            record.preview += QStringLiteral(" …");
        record.hash = hashPayload(ContentType::Text, clipped.text.toUtf8());
        return record;
    }

    return record;
}