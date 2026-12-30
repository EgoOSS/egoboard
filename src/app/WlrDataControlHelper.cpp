#include "WlrDataControlHelper.h"
#include "ActiveWindowTracker.h"
#include "CaptureGate.h"
#include "ClipboardText.h"
#include "SettingsManager.h"
#include "SensitiveDataDetector.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDebug>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMimeData>
#include <QPointer>
#include <QTextDocument>
#include <QUrl>

#include <QtConcurrent>

#include <QtWaylandClient/QWaylandClientExtension>
#include <qwayland-wlr-data-control-unstable-v1.h>
#include <qwayland-ext-data-control-v1.h>
#include <wayland-client.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <cerrno>

namespace {

constexpr qint64 kMaxOfferBytes = 5 * 1024 * 1024;
constexpr qint64 kReadBudgetMs = 1200; // concurrent poll budget for one selection's pipes
constexpr qint64 kMaxImagePixels = 16 * 1024 * 1024;
// Custom sensitive regex budgets (identical to ClipboardWatcher): one shared
// wall-clock budget across all patterns, fail-closed subject head.
constexpr int kCustomPatternScanChars = 20000;
constexpr qint64 kCustomMatchBudgetMs = 100;
constexpr qint64 kCustomRedactBudgetMs = 150;
// A clipboard source can advertise an unbounded list of MIME types. Keep only
// a bounded, sane set per offer so the capture path cannot be flooded.
constexpr int kMaxOfferMimes = 256;
constexpr int kMaxMimeChars = 256;
// wl_seat may not exist yet when the manager becomes active (the seat
// registry entry races us); retry on a timer, but bounded — a compositor
// that never publishes a seat must not keep the helper polling forever.
constexpr int kSeatRetryIntervalMs = 500;
constexpr int kSeatRetryLimit = 24; // ≈12 s of retries before giving up

// Decompression guard: pipe bytes are capped, but the decoded bitmap can be
// orders of magnitude larger (decompression bomb). Drop oversized images
// before they reach QMimeData/storage.
bool imageWithinBudget(const QImage &img)
{
    if (img.isNull())
        return false;
    return qint64(img.width()) * qint64(img.height()) <= kMaxImagePixels;
}

QImage decodeImageWithinBudget(const QByteArray &bytes, const QByteArray &format)
{
    QBuffer buffer;
    buffer.setData(bytes);
    if (!buffer.open(QIODevice::ReadOnly))
        return {};
    QImageReader reader(&buffer, format);
    const QSize size = reader.size();
    if (!size.isValid() || qint64(size.width()) * qint64(size.height()) > kMaxImagePixels)
        return {};
    QImage image = reader.read();
    return imageWithinBudget(image) ? image : QImage();
}

// Ordered mime candidates for one selection, mirroring the old priority:
// uri-list, then images, then plain-text variants (first hit wins), then
// HTML last so a slow/large HTML payload never starves the policy input.
// Unknown advertisements (empty list) try everything gated by type flags.
QStringList orderedMimeCandidates(bool wantFiles, bool wantImage, bool wantText,
                                  bool wantRich, const QStringList &advertised)
{
    const auto advertises = [&advertised](const QString &mime) {
        if (advertised.isEmpty())
            return true;
        for (const QString &m : advertised) {
            if (m == mime || m.startsWith(mime))
                return true;
        }
        return false;
    };
    QStringList out;
    if (wantFiles && advertises(QStringLiteral("text/uri-list")))
        out << QStringLiteral("text/uri-list");
    if (wantImage) {
        if (advertises(QStringLiteral("image/png")))
            out << QStringLiteral("image/png");
        if (advertises(QStringLiteral("image/jpeg")))
            out << QStringLiteral("image/jpeg");
    }
    if (wantText) {
        static const QStringList textMimes{
            QStringLiteral("text/plain;charset=utf-8"),
            QStringLiteral("text/plain"),
            QStringLiteral("UTF8_STRING"),
            QStringLiteral("TEXT"),
            QStringLiteral("STRING"),
        };
        for (const QString &mime : textMimes) {
            if (advertises(mime))
                out << mime;
        }
    }
    if (wantRich && advertises(QStringLiteral("text/html")))
        out << QStringLiteral("text/html");
    return out;
}

// Worker-thread concurrent pipe reader: pure POSIX poll/read over ALL offer
// flavor fds in ONE poll set, no Wayland calls. Servicing flavors sequentially
// let one high-priority flavor that never writes or closes its fd consume the
// whole budget and starve every later flavor. With a shared poll set every
// ready flavor is drained non-blockingly in each round, and each fd is closed
// before returning (including at budget expiry). Monotonic clock for budget.
QHash<QString, QByteArray> readOfferPipesImpl(
    const QVector<QPair<QString, int>> &jobs, qint64 cap, qint64 budgetMs)
{
    QHash<QString, QByteArray> out;
    if (cap <= 0)
        cap = kMaxOfferBytes;
    QVector<struct pollfd> pfds(jobs.size());
    QVector<QByteArray> buffers(jobs.size());
    int openCount = 0;
    for (int i = 0; i < jobs.size(); ++i) {
        const int fd = jobs.at(i).second;
        pfds[i].fd = fd;
        pfds[i].events = POLLIN;
        pfds[i].revents = 0;
        if (fd < 0)
            continue;
        fcntl(fd, F_SETFL, O_NONBLOCK); // read() below never blocks
        buffers[i].reserve(4096);
        ++openCount;
    }

    const auto closeJob = [&](int i) {
        if (pfds[i].fd < 0)
            return;
        ::close(pfds[i].fd);
        pfds[i].fd = -1;
        pfds[i].revents = 0;
        if (!buffers[i].isEmpty() && !out.contains(jobs.at(i).first))
            out.insert(jobs.at(i).first, buffers[i]);
        --openCount;
    };

    QElapsedTimer budget;
    budget.start();
    while (openCount > 0 && budget.elapsed() < budgetMs) {
        const int waitMs = int(qMin<qint64>(80, budgetMs - budget.elapsed()));
        const int ret = ::poll(pfds.data(), nfds_t(pfds.size()), qMax(0, waitMs));
        if (ret < 0) {
            if (errno == EINTR)
                continue;
            break; // poll error: close remaining descriptors below
        }
        if (ret == 0)
            continue;
        for (int i = 0; i < pfds.size() && openCount > 0; ++i) {
            // fd < 0 entries are ignored by poll(); revents != 0 also covers
            // POLLHUP so trailing buffered bytes before EOF are drained too.
            if (pfds[i].fd < 0 || pfds[i].revents == 0)
                continue;
            QByteArray &data = buffers[i];
            for (;;) {
                if (data.size() >= cap) {
                    closeJob(i);
                    break;
                }
                char chunk[8192];
                const ssize_t n = ::read(pfds[i].fd, chunk, sizeof(chunk));
                if (n > 0) {
                    const qint64 rem = cap - data.size();
                    data.append(chunk, n > rem ? rem : n);
                    if (data.size() >= cap) {
                        closeJob(i);
                        break;
                    }
                    continue;
                }
                if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                    if (pfds[i].revents & (POLLHUP | POLLERR | POLLNVAL))
                        closeJob(i); // writer closed and pipe drained to EAGAIN
                    break;
                }
                closeJob(i); // EOF (n == 0) or hard read error
                break;
            }
        }
    }
    for (int i = 0; i < pfds.size(); ++i)
        closeJob(i); // close every fd still open when budget runs out
    return out;
}

QString singleLineLocal(const QString &s) {
    QString line = s.simplified();
    if (line.size() > 180) line = line.left(179) + QChar(0x2026);
    return line;
}

bool isFilePathListLocal(const QString &text, QStringList *out) {
    const QStringList lines = text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    if (lines.isEmpty() || lines.size() > 64) return false;
    QStringList paths;
    for (const QString &l : lines) {
        const QString t = l.trimmed();
        if (!t.startsWith(QLatin1Char('/'))) return false;
        if (!QFileInfo::exists(t)) return false;
        paths.append(t);
    }
    if (out) *out = paths;
    return true;
}

// Single hash definition lives on ClipboardRecord::hashPayload (shared with
// ClipboardWatcher and the self-write capture gate).
QByteArray hashPayloadLocal(ContentType t, const QByteArray &p) {
    return ClipboardRecord::hashPayload(t, p);
}

// Clip to UTF-8 byte budget by binary search (never O(n^2) one-char re-encode).
QString clipUtf8Local(const QString &text, qint64 maxBytes, bool *truncatedOut)
{
    if (truncatedOut)
        *truncatedOut = false;
    if (maxBytes <= 0 || text.isEmpty())
        return text;
    const QByteArray full = text.toUtf8();
    if (full.size() <= maxBytes)
        return text;
    int lo = qMin<int>(text.size(), int(maxBytes / 4));
    int hi = text.size();
    while (lo < hi) {
        const int mid = lo + (hi - lo + 1) / 2;
        if (qint64(text.left(mid).toUtf8().size()) <= maxBytes)
            lo = mid;
        else
            hi = mid - 1;
    }
    if (truncatedOut)
        *truncatedOut = true;
    return text.left(lo);
}

// Sensitive detection incl. user-defined patterns — must match ClipboardWatcher
// so the data-control paths enforce the same privacy rules on Wayland.
bool isSensitiveWithCustom(const QString &text, SettingsManager *settings) {
    if (SensitiveDataDetector::isSensitive(text)) return true;
    if (!settings) return false;
    return SensitiveDataDetector::isCustomSensitive(
        text, settings->compiledCustomSensitivePatterns(), kCustomPatternScanChars,
        kCustomMatchBudgetMs);
}

QStringList customKinds(const QString &text, SettingsManager *settings) {
    QStringList out = SensitiveDataDetector::kinds(text);
    if (!settings) return out;
    const QStringList custom = SensitiveDataDetector::customSensitiveKinds(
        text, settings->compiledCustomSensitivePatterns(), kCustomPatternScanChars,
        kCustomMatchBudgetMs);
    for (const QString &kind : custom)
        if (!out.contains(kind)) out.append(kind);
    return out;
}

// Commits custom redaction to *text only when all patterns finish within the
// shared budget; returns false on timeout leaving *text untouched.
bool redactCustomPatterns(QString *text, SettingsManager *settings, QStringList *kindsOut) {
    if (!settings || !text || text->isEmpty()) return true;
    QString candidate = *text;
    QStringList kinds;
    const bool ok = SensitiveDataDetector::redactCustom(
        &candidate, settings->compiledCustomSensitivePatterns(), &kinds, kCustomRedactBudgetMs);
    if (!ok) return false;
    *text = candidate;
    if (kindsOut) kindsOut->append(kinds);
    return true;
}

// Mirrors ClipboardWatcher::applyRedaction so the data-control capture
// paths enforce Redact mode identically on Wayland. Sets *completed=false on
// custom redaction timeout (caller must drop rather than store unredacted).
QStringList applyRedactionLocal(ClipboardRecord *record, const QString &plainSource,
                                SettingsManager *settings, bool *completed) {
    if (completed) *completed = true;
    if (!record || (record->type != ContentType::Text && record->type != ContentType::RichText))
        return {};
    const QStringList enabledKinds = settings ? settings->redactKinds() : QStringList();
    QStringList redactedKinds;

    if (record->type == ContentType::Text) {
        SensitiveDataDetector::RedactionResult result =
            SensitiveDataDetector::redact(record->textData, enabledKinds);
        QStringList custom;
        if (!redactCustomPatterns(&result.text, settings, &custom)) {
            if (completed) *completed = false;
            return {};
        }
        if (result.redactedCount == 0 && custom.isEmpty()) return {};
        const bool truncated = record->preview.endsWith(QChar(0x2026));
        record->textData = result.text;
        const QByteArray textUtf8 = result.text.toUtf8();
        record->sizeBytes = textUtf8.size();
        record->preview = singleLineLocal(result.text);
        if (truncated) record->preview += QStringLiteral(" …");
        record->hash = hashPayloadLocal(ContentType::Text, textUtf8);
        record->sensitive = true;
        redactedKinds = result.redactedKinds;
        for (const QString &kind : custom)
            if (!redactedKinds.contains(kind)) redactedKinds.append(kind);
        return redactedKinds;
    }

    SensitiveDataDetector::RedactionResult html =
        SensitiveDataDetector::redact(record->textData, enabledKinds);
    QStringList htmlCustom;
    if (!redactCustomPatterns(&html.text, settings, &htmlCustom)) {
        if (completed) *completed = false;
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
            if (completed) *completed = false;
            return {};
        }
        if (plain.redactedCount == 0 && plainCustom.isEmpty()) return {};
        const bool truncated = record->preview.endsWith(QChar(0x2026));
        record->type = ContentType::Text;
        record->textData = plain.text;
        const QByteArray plainUtf8 = plain.text.toUtf8();
        record->sizeBytes = plainUtf8.size();
        record->preview = singleLineLocal(plain.text);
        if (truncated) record->preview += QStringLiteral(" …");
        record->hash = hashPayloadLocal(ContentType::Text, plainUtf8);
        record->sensitive = true;
        redactedKinds = plain.redactedKinds;
        for (const QString &kind : plainCustom)
            if (!redactedKinds.contains(kind)) redactedKinds.append(kind);
        return redactedKinds;
    }
    // Preview-only plain text: bounded head like ClipboardWatcher (not the
    // whole multi-MiB plain string just to build a 180-char preview).
    constexpr int kPreviewPlainChars = 4096;
    SensitiveDataDetector::RedactionResult plain =
        SensitiveDataDetector::redact(plainSource.left(kPreviewPlainChars), enabledKinds);
    QStringList ignoredCustom;
    if (!redactCustomPatterns(&plain.text, settings, &ignoredCustom)) {
        if (completed) *completed = false;
        return {};
    }
    const bool truncated = record->preview.endsWith(QChar(0x2026));
    record->textData = html.text;
    const QByteArray htmlUtf8 = html.text.toUtf8();
    record->sizeBytes = htmlUtf8.size();
    record->preview = singleLineLocal(plain.text);
    if (truncated) record->preview += QStringLiteral(" …");
    record->hash = hashPayloadLocal(ContentType::RichText, htmlUtf8);
    record->sensitive = true;
    redactedKinds = html.redactedKinds;
    for (const QString &kind : htmlCustom)
        if (!redactedKinds.contains(kind)) redactedKinds.append(kind);
    return redactedKinds;
}

} // namespace

// wlr Manager
class WlrDataControlHelper::Manager : public QWaylandClientExtensionTemplate<Manager>, public QtWayland::zwlr_data_control_manager_v1 {
    Q_OBJECT
public:
    explicit Manager() : QWaylandClientExtensionTemplate<Manager>(2) {}
};

// wlr Offer — collects mimes for one data_offer
class WlrDataControlHelper::Offer : public QtWayland::zwlr_data_control_offer_v1 {
public:
    Offer(WlrDataControlHelper *h, struct ::zwlr_data_control_offer_v1 *obj)
        : QtWayland::zwlr_data_control_offer_v1(obj), m_helper(h) {}
    ~Offer() override { if (isInitialized()) destroy(); }
protected:
    void zwlr_data_control_offer_v1_offer(const QString &mime) override {
        // The wrapper outlives the helper by design (deferred deletion, see
        // destroyDevice()): a Wayland event still queued for this proxy on
        // the next event-loop turn must not dereference a freed helper.
        if (m_helper.isNull())
            return;
        m_helper->onOfferMime(object(), mime);
    }
private:
    QPointer<WlrDataControlHelper> m_helper;
};

// wlr Device — forwards selection events to helper
class WlrDataControlHelper::Device : public QtWayland::zwlr_data_control_device_v1 {
public:
    Device(WlrDataControlHelper *h, struct ::zwlr_data_control_device_v1 *dev)
        : QtWayland::zwlr_data_control_device_v1(dev), m_helper(h) {}
    ~Device() override { if (isInitialized()) destroy(); }
protected:
    void zwlr_data_control_device_v1_data_offer(struct ::zwlr_data_control_offer_v1 *id) override {
        if (m_helper.isNull())
            return;
        if (m_helper->m_offers.contains(id)) return;
        OfferState st; st.id = id;
        m_helper->m_offers.insert(id, st);
        auto *offerWrap = new Offer(m_helper, id);
        m_helper->m_offerObjects.insert(id, offerWrap);
    }
    void zwlr_data_control_device_v1_selection(struct ::zwlr_data_control_offer_v1 *id) override {
        if (m_helper.isNull())
            return;
        m_helper->onDeviceSelection(id, false);
    }
    void zwlr_data_control_device_v1_finished() override {}
    void zwlr_data_control_device_v1_primary_selection(struct ::zwlr_data_control_offer_v1 *id) override {
        if (m_helper.isNull())
            return;
        m_helper->onDeviceSelection(id, true);
    }
private:
    QPointer<WlrDataControlHelper> m_helper;
};

// ext Manager (standardized successor; what current KWin exposes)
class WlrDataControlHelper::ExtManager : public QWaylandClientExtensionTemplate<ExtManager>, public QtWayland::ext_data_control_manager_v1 {
    Q_OBJECT
public:
    explicit ExtManager() : QWaylandClientExtensionTemplate<ExtManager>(1) {}
};

// ext Offer
class WlrDataControlHelper::ExtOffer : public QtWayland::ext_data_control_offer_v1 {
public:
    ExtOffer(WlrDataControlHelper *h, struct ::ext_data_control_offer_v1 *obj)
        : QtWayland::ext_data_control_offer_v1(obj), m_helper(h) {}
    ~ExtOffer() override { if (isInitialized()) destroy(); }
protected:
    void ext_data_control_offer_v1_offer(const QString &mime) override {
        if (m_helper.isNull())
            return;
        m_helper->onExtOfferMime(object(), mime);
    }
private:
    QPointer<WlrDataControlHelper> m_helper;
};

// ext Device
class WlrDataControlHelper::ExtDevice : public QtWayland::ext_data_control_device_v1 {
public:
    ExtDevice(WlrDataControlHelper *h, struct ::ext_data_control_device_v1 *dev)
        : QtWayland::ext_data_control_device_v1(dev), m_helper(h) {}
    ~ExtDevice() override { if (isInitialized()) destroy(); }
protected:
    void ext_data_control_device_v1_data_offer(struct ::ext_data_control_offer_v1 *id) override {
        if (m_helper.isNull())
            return;
        if (m_helper->m_extOffers.contains(id)) return;
        OfferState st; st.id = id;
        m_helper->m_extOffers.insert(id, st);
        auto *offerWrap = new ExtOffer(m_helper, id);
        m_helper->m_extOfferObjects.insert(id, offerWrap);
    }
    void ext_data_control_device_v1_selection(struct ::ext_data_control_offer_v1 *id) override {
        if (m_helper.isNull())
            return;
        m_helper->onExtDeviceSelection(id, false);
    }
    void ext_data_control_device_v1_finished() override {}
    void ext_data_control_device_v1_primary_selection(struct ::ext_data_control_offer_v1 *id) override {
        if (m_helper.isNull())
            return;
        m_helper->onExtDeviceSelection(id, true);
    }
private:
    QPointer<WlrDataControlHelper> m_helper;
};

WlrDataControlHelper::WlrDataControlHelper(SettingsManager *settings, IActiveWindowTracker *tracker, QObject *parent)
    : QObject(parent), m_settings(settings), m_tracker(tracker)
{
    m_readDebounce.setSingleShot(true);
    m_readDebounce.setInterval(120);
    connect(&m_readDebounce, &QTimer::timeout, this, [this]{
        void *offer = m_pendingOffer;
        bool primary = m_pendingPrimary;
        const ActiveWindowInfo source = m_pendingSource;
        m_pendingOffer = nullptr;
        handleSelection(offer, primary, source);
    });
    m_extReadDebounce.setSingleShot(true);
    m_extReadDebounce.setInterval(120);
    connect(&m_extReadDebounce, &QTimer::timeout, this, [this]{
        void *offer = m_extPendingOffer;
        bool primary = m_extPendingPrimary;
        const ActiveWindowInfo source = m_extPendingSource;
        m_extPendingOffer = nullptr;
        handleExtSelection(offer, primary, source);
    });
}

WlrDataControlHelper::~WlrDataControlHelper() { stop(); }

bool WlrDataControlHelper::isWayland() { return QGuiApplication::platformName() == QLatin1String("wayland"); }
QString WlrDataControlHelper::platformName() { return QGuiApplication::platformName(); }
bool WlrDataControlHelper::isSupported() { return isWayland(); }
int WlrDataControlHelper::seatRetryLimit() { return kSeatRetryLimit; }

bool WlrDataControlHelper::isActive() const
{
    const bool wlrActive = m_manager && m_manager->isActive() && m_device;
    const bool extActive = m_extManager && m_extManager->isActive() && m_extDevice;
    return wlrActive || extActive;
}

int WlrDataControlHelper::protocolVersion() const
{
    if (m_extManager && m_extManager->isActive() && m_extDevice)
        return static_cast<int>(m_extManager->QWaylandClientExtension::version());
    if (m_manager)
        return static_cast<int>(m_manager->QWaylandClientExtension::version());
    return 0;
}

QString WlrDataControlHelper::diagnostics() const {
    StatusInputs in;
    in.wayland = isWayland();
    in.platform = platformName();
    in.registrySettled = m_registrySettled;
    in.wlrManager = m_manager && m_manager->isActive();
    in.wlrDevice = m_device != nullptr;
    in.wlrVersion = m_manager ? static_cast<int>(m_manager->QWaylandClientExtension::version()) : 0;
    in.extManager = m_extManager && m_extManager->isActive();
    in.extDevice = m_extDevice != nullptr;
    in.extVersion = m_extManager ? static_cast<int>(m_extManager->QWaylandClientExtension::version()) : 0;
    return describeStatus(in);
}

QString WlrDataControlHelper::describeStatus(const StatusInputs &in)
{
    const QString plat = in.platform.toHtmlEscaped();
    if (!in.wayland)
        return QStringLiteral("data-control: <b>n/a</b> (Wayland-only, platform <b>%1</b>) · fallback <b>QClipboard</b>.").arg(plat);
    const bool wlrActive = in.wlrManager && in.wlrDevice;
    const bool extActive = in.extManager && in.extDevice;
    if (wlrActive || extActive) {
        QStringList backends;
        if (extActive)
            backends << QStringLiteral("ext-data-control <b>active ✓</b> (v%1)").arg(in.extVersion);
        if (wlrActive)
            backends << QStringLiteral("wlr-data-control <b>active ✓</b> (v%1)").arg(in.wlrVersion);
        return QStringLiteral("data-control: %1 on <b>%2</b> · observes clipboard without focus.")
            .arg(backends.join(QStringLiteral(" + ")), plat);
    }
    if (!in.registrySettled)
        return QStringLiteral("data-control: <b>inactive</b> — waiting for Wayland registry on <b>%1</b>.").arg(plat);
    if (!in.wlrManager && !in.extManager)
        return QStringLiteral("data-control: <b>inactive</b> — compositor exposes neither <code>ext_data_control_manager_v1</code> nor <code>zwlr_data_control_manager_v1</code> (platform <b>%1</b>). Using <b>QClipboard</b> fallback (focused-window only).").arg(plat);
    return QStringLiteral("data-control: <b>inactive</b> (no seat/device yet) on <b>%1</b> · waiting for a seat.").arg(plat);
}

void WlrDataControlHelper::start() {
    if (m_started) return;
    m_started = true;
    if (!isSupported()) { qDebug() << "WlrDataControlHelper: not Wayland, inactive"; return; }
    m_manager = new Manager();
    m_manager->setParent(this);
    connect(m_manager, &QWaylandClientExtension::activeChanged, this, &WlrDataControlHelper::onManagerActiveChanged);
    m_extManager = new ExtManager();
    m_extManager->setParent(this);
    connect(m_extManager, &QWaylandClientExtension::activeChanged, this, &WlrDataControlHelper::onExtManagerActiveChanged);
    QTimer::singleShot(500, this, &WlrDataControlHelper::onManagerActiveChanged);
    QTimer::singleShot(500, this, &WlrDataControlHelper::onExtManagerActiveChanged);
    QTimer::singleShot(500, this, [this] { m_registrySettled = true; });
}

void WlrDataControlHelper::stop() {
    ++m_readGeneration; // drop any in-flight async read on completion
    destroyDevice();
    destroyExtDevice();
    if (m_manager) { m_manager->deleteLater(); m_manager = nullptr; }
    if (m_extManager) { m_extManager->deleteLater(); m_extManager = nullptr; }
    m_started = false;
}

void WlrDataControlHelper::onManagerActiveChanged() {
    if (!m_manager || !m_manager->isActive()) { destroyDevice(); emit activeChanged(isActive()); return; }
    m_wlrSeatAttempts = 0; // a fresh registry gets a fresh retry budget
    tryCreateDevice();
    emit activeChanged(isActive());
}

void WlrDataControlHelper::onExtManagerActiveChanged() {
    if (!m_extManager || !m_extManager->isActive()) { destroyExtDevice(); emit activeChanged(isActive()); return; }
    m_extSeatAttempts = 0;
    tryCreateExtDevice();
    emit activeChanged(isActive());
}

static struct wl_seat *waylandSeat()
{
    auto *native = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    struct wl_seat *seat = nullptr;
    if (native) { seat = native->seat(); if (!seat) seat = native->lastInputSeat(); }
    return seat;
}

void WlrDataControlHelper::tryCreateDevice() {
    if (m_device) return;
    if (!m_manager || !m_manager->isActive()) return;
    struct wl_seat *seat = waylandSeat();
    if (!seat) {
        if (++m_wlrSeatAttempts >= kSeatRetryLimit) {
            qWarning() << "WlrDataControlHelper: no wl_seat after" << kSeatRetryLimit
                       << "tries, giving up (wlr; diagnostics will say inactive)";
            return;
        }
        qDebug() << "WlrDataControlHelper: no wl_seat yet, retry";
        QTimer::singleShot(kSeatRetryIntervalMs, this, &WlrDataControlHelper::tryCreateDevice);
        return;
    }
    struct ::zwlr_data_control_device_v1 *devRaw = m_manager->get_data_device(seat);
    if (!devRaw) { qWarning() << "WlrDataControlHelper: wlr get_data_device failed"; return; }
    m_device = new Device(this, devRaw);
    qDebug() << "WlrDataControlHelper: wlr data device created";
}

void WlrDataControlHelper::tryCreateExtDevice() {
    if (m_extDevice) return;
    if (!m_extManager || !m_extManager->isActive()) return;
    struct wl_seat *seat = waylandSeat();
    if (!seat) {
        if (++m_extSeatAttempts >= kSeatRetryLimit) {
            qWarning() << "WlrDataControlHelper: no wl_seat after" << kSeatRetryLimit
                       << "tries, giving up (ext; diagnostics will say inactive)";
            return;
        }
        qDebug() << "WlrDataControlHelper: no wl_seat yet, retry (ext)";
        QTimer::singleShot(kSeatRetryIntervalMs, this, &WlrDataControlHelper::tryCreateExtDevice);
        return;
    }
    struct ::ext_data_control_device_v1 *devRaw = m_extManager->get_data_device(seat);
    if (!devRaw) { qWarning() << "WlrDataControlHelper: ext get_data_device failed"; return; }
    m_extDevice = new ExtDevice(this, devRaw);
    qDebug() << "WlrDataControlHelper: ext data device created";
}

void WlrDataControlHelper::destroyDevice() {
    // Never delete protocol objects synchronously inside a Wayland dispatch:
    // defer to the next event-loop turn so in-flight offer/finished events
    // cannot hit a freed wrapper.
    if (m_device) {
        auto *dead = m_device;
        m_device = nullptr;
        QTimer::singleShot(0, [dead] { delete dead; });
    }
    for (auto *offer : std::as_const(m_offerObjects))
        QTimer::singleShot(0, [offer] { delete offer; });
    m_offerObjects.clear();
    m_offers.clear();
    m_pendingOffer = nullptr;
}

void WlrDataControlHelper::destroyExtDevice() {
    if (m_extDevice) {
        auto *dead = m_extDevice;
        m_extDevice = nullptr;
        QTimer::singleShot(0, [dead] { delete dead; });
    }
    for (auto *offer : std::as_const(m_extOfferObjects))
        QTimer::singleShot(0, [offer] { delete offer; });
    m_extOfferObjects.clear();
    m_extOffers.clear();
    m_extPendingOffer = nullptr;
}

void WlrDataControlHelper::onDeviceSelection(void *offerId, bool primary) {
    if (primary && !(m_settings && m_settings->monitorPrimarySelection())) return;

    // A new selection invalidates every earlier offer; defer-destroy them
    // (never delete inside the protocol callback: the compositor may still
    // deliver events for them) and drop their wrappers from the maps.
    for (auto it = m_offerObjects.begin(); it != m_offerObjects.end();) {
        if (it.key() != offerId) {
            auto *dead = it.value();
            QTimer::singleShot(0, [dead] { delete dead; });
            m_offers.remove(it.key());
            if (m_pendingOffer == it.key())
                m_pendingOffer = nullptr;
            it = m_offerObjects.erase(it);
        } else {
            ++it;
        }
    }

    m_pendingOffer = offerId;
    m_pendingPrimary = primary;
    // Snapshot the source window at selection time, before debounce + async
    // pipe drain: otherwise switching from an ignored app to another window
    // mid-read attributes the secret to the new app and bypasses isSourceIgnored.
    m_pendingSource = m_tracker ? m_tracker->activeWindow() : ActiveWindowInfo{};
    m_readDebounce.start();
}

void WlrDataControlHelper::onExtDeviceSelection(void *offerId, bool primary) {
    if (primary && !(m_settings && m_settings->monitorPrimarySelection())) return;

    for (auto it = m_extOfferObjects.begin(); it != m_extOfferObjects.end();) {
        if (it.key() != offerId) {
            auto *dead = it.value();
            QTimer::singleShot(0, [dead] { delete dead; });
            m_extOffers.remove(it.key());
            if (m_extPendingOffer == it.key())
                m_extPendingOffer = nullptr;
            it = m_extOfferObjects.erase(it);
        } else {
            ++it;
        }
    }

    m_extPendingOffer = offerId;
    m_extPendingPrimary = primary;
    m_extPendingSource = m_tracker ? m_tracker->activeWindow() : ActiveWindowInfo{};
    m_extReadDebounce.start();
}

void WlrDataControlHelper::onOfferMime(void *offerId, const QString &mime) {
    if (mime.isEmpty() || mime.size() > kMaxMimeChars)
        return;
    auto it = m_offers.find(offerId);
    if (it == m_offers.end()) {
        OfferState st; st.id = offerId; st.mimes.append(mime); m_offers.insert(offerId, st);
        return;
    }
    if (it->mimes.size() < kMaxOfferMimes && !it->mimes.contains(mime))
        it->mimes.append(mime);
}

void WlrDataControlHelper::onExtOfferMime(void *offerId, const QString &mime) {
    if (mime.isEmpty() || mime.size() > kMaxMimeChars)
        return;
    auto it = m_extOffers.find(offerId);
    if (it == m_extOffers.end()) {
        OfferState st; st.id = offerId; st.mimes.append(mime); m_extOffers.insert(offerId, st);
        return;
    }
    if (it->mimes.size() < kMaxOfferMimes && !it->mimes.contains(mime))
        it->mimes.append(mime);
}

void WlrDataControlHelper::emitRecordFromMimeData(QMimeData *mimeData, const ActiveWindowInfo &source)
{
    // Privacy check + record build; the capture-type filter runs at the end.
    if (!mimeData) return;
    const QString plainText = ClipboardText::plainText(mimeData);
    ClipboardRecord record;
    const qint64 maxStore = m_settings ? m_settings->maxItemBytes() : kMaxOfferBytes;

    if (mimeData->hasImage()) {
        QImage img = qvariant_cast<QImage>(mimeData->imageData());
        if (!img.isNull()) {
            constexpr qint64 kMaxPixels = 16 * 1024 * 1024;
            const qint64 pixels = qint64(img.width()) * qint64(img.height());
            if (pixels <= 0 || pixels > kMaxPixels) {
                record.type = ContentType::Image;
                record.preview = QStringLiteral("Image %1×%2 · not stored").arg(img.width()).arg(img.height());
                record.hash = hashPayloadLocal(ContentType::Image, QByteArray::number(pixels));
            } else {
                QByteArray png; QBuffer buf(&png); buf.open(QIODevice::WriteOnly); img.save(&buf, "PNG");
                record.type = ContentType::Image;
                record.sizeBytes = png.size();
                if (maxStore <= 0 || png.size() <= maxStore) { record.blobData = png; record.hasBlob = true; record.preview = QStringLiteral("Image %1×%2 · %3").arg(img.width()).arg(img.height()).arg(png.size() < 1024 ? QStringLiteral("%1 B").arg(png.size()) : QStringLiteral("%1 kB").arg(png.size()/1024.0,0,'f',1)); }
                else record.preview = QStringLiteral("Image %1×%2 · not stored").arg(img.width()).arg(img.height());
                record.hash = hashPayloadLocal(ContentType::Image, png);
            }
        }
    } else if (mimeData->hasUrls()) {
        const auto urls = mimeData->urls();
        QStringList paths; bool allLocal = !urls.isEmpty();
        for (auto &u: urls) { if (!u.isLocalFile()) allLocal=false; else paths.append(u.toLocalFile()); }
        if (allLocal) {
            QJsonArray a; for (auto &p: paths) a.append(p);
            const QByteArray textUtf8 = QJsonDocument(a).toJson(QJsonDocument::Compact);
            if (maxStore <= 0 || textUtf8.size() <= maxStore) {
                record.type = ContentType::Files;
                record.textData = QString::fromUtf8(textUtf8);
                record.sizeBytes = textUtf8.size();
                QString names; for (auto &p: paths) { if (!names.isEmpty()) names+=QStringLiteral(", "); names+=QFileInfo(p).fileName(); }
                record.preview = QStringLiteral("%1 %2: %3").arg(paths.size()).arg(paths.size()==1?QStringLiteral("file"):QStringLiteral("files")).arg(singleLineLocal(names));
                record.hash = hashPayloadLocal(ContentType::Files, textUtf8);
            }
        }
    }
    if (record.hash.isEmpty() && mimeData->hasHtml()) {
        const qint64 safeStore = qBound<qint64>(0, maxStore, kMaxOfferBytes);
        bool truncatedHtml = false;
        const QString htmlStr = safeStore > 0
            ? clipUtf8Local(mimeData->html(), safeStore, &truncatedHtml)
            : mimeData->html();
        record.type = ContentType::RichText;
        record.textData = htmlStr;
        const QByteArray htmlUtf8 = htmlStr.toUtf8();
        record.sizeBytes = htmlUtf8.size();
        QString plainForPreview = plainText;
        if (plainForPreview.isEmpty()) {
            // Plain flavor missing (disabled or unreadable): derive the
            // preview from the HTML so the entry never shows up blank.
            QTextDocument document;
            document.setHtml(htmlStr);
            plainForPreview = document.toPlainText();
        }
        record.preview = singleLineLocal(plainForPreview);
        if (truncatedHtml && !record.preview.endsWith(QChar(0x2026)))
            record.preview += QStringLiteral(" …");
        record.hash = hashPayloadLocal(ContentType::RichText, htmlUtf8);
    }
    if (record.hash.isEmpty() && mimeData->hasText()) {
        const QString textRaw = mimeData->text();
        if (!textRaw.isEmpty()) {
            QStringList paths;
            if (isFilePathListLocal(textRaw, &paths)) {
                QJsonArray a; for (auto &p: paths) a.append(p);
                const QByteArray textUtf8 = QJsonDocument(a).toJson(QJsonDocument::Compact);
                if (maxStore <= 0 || textUtf8.size() <= maxStore) {
                    record.type = ContentType::Files;
                    record.textData = QString::fromUtf8(textUtf8);
                    record.sizeBytes = textUtf8.size();
                    QString names; for (auto &p: paths) { if (!names.isEmpty()) names+=QStringLiteral(", "); names+=QFileInfo(p).fileName(); }
                    record.preview = QStringLiteral("%1 %2: %3").arg(paths.size()).arg(paths.size()==1?QStringLiteral("file"):QStringLiteral("files")).arg(singleLineLocal(names));
                    record.hash = hashPayloadLocal(ContentType::Files, textUtf8);
                } else {
                    bool truncatedList = false;
                    const QString clipped = clipUtf8Local(textRaw, qBound<qint64>(0, maxStore, kMaxOfferBytes), &truncatedList);
                    record.type = ContentType::Text;
                    record.textData = clipped;
                    record.sizeBytes = clipped.toUtf8().size();
                    record.preview = singleLineLocal(clipped) + (truncatedList ? QStringLiteral(" …") : QString());
                    record.hash = hashPayloadLocal(ContentType::Text, clipped.toUtf8());
                }
            } else {
                record.type = ContentType::Text;
                const qint64 safeStore = qBound<qint64>(0, maxStore, kMaxOfferBytes);
                bool truncatedText = false;
                QString textLocal = safeStore > 0
                    ? clipUtf8Local(textRaw, safeStore, &truncatedText)
                    : textRaw;
                if (truncatedText)
                    record.preview = singleLineLocal(textLocal) + QStringLiteral(" …");
                else
                    record.preview = singleLineLocal(textLocal);
                record.textData = textLocal;
                const QByteArray textUtf8 = textLocal.toUtf8();
                record.sizeBytes = textUtf8.size();
                record.hash = hashPayloadLocal(ContentType::Text, textUtf8);
            }
        }
    }
    delete mimeData;
    if (record.hash.isEmpty()) return;
    // An HTML-only offer has no text/plain flavor. Derive its visible text
    // from the stored HTML so the sensitive-data policy still runs on it.
    QString text = plainText;
    if (text.isEmpty() && record.type == ContentType::RichText && !record.textData.isEmpty()) {
        QTextDocument document;
        document.setHtml(record.textData);
        text = document.toPlainText();
    }
    // Shared self-write gate: egoboard's own clipboard writes registered the
    // hash they produce (see AutoPaster::copyToClipboard); drop the echo here
    // on whichever capture path sees it.
    if (m_gate && m_gate->suppressIfOwn(record.hash)) return;
    // Same capture-type filter the QClipboard watcher applies.
    if (m_settings && !m_settings->captureTypeEnabled(record.type))
        return;
    if (!text.isEmpty() && m_settings) {
        switch (m_settings->sensitiveMode()) {
        case SettingsManager::SensitiveMode::Exclude:
            if (isSensitiveWithCustom(text, m_settings)) {
                emit excludedSensitive(customKinds(text, m_settings).join(QStringLiteral(", ")));
                return;
            }
            break;
        case SettingsManager::SensitiveMode::Mark:
            record.sensitive = isSensitiveWithCustom(text, m_settings);
            break;
        case SettingsManager::SensitiveMode::Redact: {
            bool redactComplete = true;
            const QStringList kinds = applyRedactionLocal(&record, text, m_settings, &redactComplete);
            if (!redactComplete) {
                // Custom redaction timed out: never store unredacted or
                // partially redacted secrets — drop and notify like Exclude.
                emit excludedSensitive(customKinds(text, m_settings).join(QStringLiteral(", ")));
                return;
            }
            if (!kinds.isEmpty())
                emit redactedSensitive(kinds.join(QStringLiteral(", ")));
            break;
        }
        case SettingsManager::SensitiveMode::Off:
            break;
        }
    }
    record.timestamp = QDateTime::currentMSecsSinceEpoch();
    // Attribution comes from the selection-time snapshot, not the window
    // focused now after debounce + pipe drain.
    record.sourceApp = source.appIdentifier; record.sourceWindow = source.windowTitle;
    if (m_settings && !record.sourceApp.isEmpty() && m_settings->isSourceIgnored(record.sourceApp)) return;
    emit captured(record);
}

QHash<QString, QByteArray> WlrDataControlHelper::readOfferPipes(
    const QVector<QPair<QString, int>> &jobs, qint64 cap, qint64 budgetMs)
{
    return readOfferPipesImpl(jobs, cap, budgetMs);
}

void WlrDataControlHelper::fetchMimesAsync(
    const QStringList &candidates, qint64 cap,
    bool wantFiles, bool wantImage, bool wantText, bool wantRich,
    const std::function<void(const QString &, int)> &receive,
    const ActiveWindowInfo &source)
{
    // Pipes + receive() stay on the GUI thread (Wayland objects are not
    // thread-safe); only the concurrent poll/read loop leaves it.
    QVector<QPair<QString, int>> jobs;
    jobs.reserve(candidates.size());
    for (const QString &mime : candidates) {
        int pipefd[2];
        if (pipe(pipefd) != 0)
            continue;
        // Do not leak the offer fds into a helper spawned while a read is in
        // flight (xdotool/OCR): a child holding the read end open delays EOF
        // for the clipboard source.
        fcntl(pipefd[0], F_SETFD, FD_CLOEXEC);
        fcntl(pipefd[1], F_SETFD, FD_CLOEXEC);
        fcntl(pipefd[0], F_SETFL, O_NONBLOCK);
        receive(mime, pipefd[1]);
        close(pipefd[1]);
        jobs.append({mime, pipefd[0]});
    }
    if (jobs.isEmpty())
        return;
    const int generation = ++m_readGeneration;
    QPointer<WlrDataControlHelper> guard(this);
    auto *watcher = new QFutureWatcher<QHash<QString, QByteArray>>(this);
    connect(watcher, &QFutureWatcher<QHash<QString, QByteArray>>::finished, this,
            [this, guard, watcher, wantFiles, wantImage,
             wantText, wantRich, generation, source]() {
                watcher->deleteLater();
                if (!guard || generation != m_readGeneration)
                    return; // superseded by a newer selection, or stopped
                if (m_paused)
                    return;
                buildMimeFromBlobs(watcher->result(), wantFiles, wantImage, wantText,
                                   wantRich, generation, source);
            });
    watcher->setFuture(QtConcurrent::run(&WlrDataControlHelper::readOfferPipes,
                                         std::move(jobs), cap, kReadBudgetMs));
}

void WlrDataControlHelper::buildMimeFromBlobs(const QHash<QString, QByteArray> &blobs,
                                              bool wantFiles, bool wantImage,
                                              bool wantText, bool wantRich,
                                              int generation,
                                              const ActiveWindowInfo &source)
{
    if (generation != m_readGeneration)
        return;
    auto *mimeData = new QMimeData;
    bool hasData = false;

    if (wantFiles) {
        const QByteArray uriData = blobs.value(QStringLiteral("text/uri-list"));
        if (!uriData.isEmpty()) {
            QList<QUrl> urls;
            const QString text = QString::fromUtf8(uriData);
            for (const QString &line : text.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
                const QString t = line.trimmed();
                if (t.startsWith(QLatin1Char('#')))
                    continue;
                QUrl u(t);
                if (u.isValid())
                    urls.append(u);
            }
            if (!urls.isEmpty()) {
                mimeData->setUrls(urls);
                hasData = true;
            }
        }
    }

    if (wantImage) {
        const QByteArray imgPng = blobs.value(QStringLiteral("image/png"));
        if (!imgPng.isEmpty()) {
            const QImage img = decodeImageWithinBudget(imgPng, QByteArrayLiteral("PNG"));
            if (!img.isNull()) {
                mimeData->setImageData(img);
                hasData = true;
            }
        }
        if (!hasData) {
            const QByteArray imgJpeg = blobs.value(QStringLiteral("image/jpeg"));
            if (!imgJpeg.isEmpty()) {
                const QImage img = decodeImageWithinBudget(imgJpeg, QByteArrayLiteral("JPEG"));
                if (!img.isNull()) {
                    mimeData->setImageData(img);
                    hasData = true;
                }
            }
        }
    }

    // Plain text before HTML: it feeds the preview and the sensitive-data
    // policy, so a slow/large HTML payload must never starve it.
    if (wantText) {
        static const QStringList textMimes{
            QStringLiteral("text/plain;charset=utf-8"),
            QStringLiteral("text/plain"),
            QStringLiteral("UTF8_STRING"),
            QStringLiteral("TEXT"),
            QStringLiteral("STRING"),
        };
        for (const QString &mime : textMimes) {
            const QByteArray raw = blobs.value(mime);
            if (!raw.isEmpty()) {
                mimeData->setText(QString::fromUtf8(raw));
                hasData = true;
                break;
            }
        }
    }

    if (wantRich) {
        const QByteArray html = blobs.value(QStringLiteral("text/html"));
        if (!html.isEmpty()) {
            mimeData->setHtml(QString::fromUtf8(html));
            hasData = true;
        }
    }

    if (!hasData) {
        delete mimeData;
        return;
    }
    emitRecordFromMimeData(mimeData, source);
}

void WlrDataControlHelper::handleSelection(void *offerId, bool primary, const ActiveWindowInfo &source) {
    Q_UNUSED(primary)
    if (!offerId) return;
    auto it = m_offers.find(offerId);
    const QStringList mimes = (it != m_offers.end()) ? it->mimes : QStringList{};
    auto offerIt = m_offerObjects.find(offerId);
    if (offerIt == m_offerObjects.end()) return;
    Offer *offerWrap = offerIt.value();
    if (!offerWrap) return;
    dispatchSelection(mimes, [offerWrap](const QString &mime, int writeFd) {
        offerWrap->receive(mime, writeFd);
    }, source);
}

void WlrDataControlHelper::handleExtSelection(void *offerId, bool primary, const ActiveWindowInfo &source) {
    Q_UNUSED(primary)
    if (!offerId) return;
    auto it = m_extOffers.find(offerId);
    const QStringList mimes = (it != m_extOffers.end()) ? it->mimes : QStringList{};
    auto offerIt = m_extOfferObjects.find(offerId);
    if (offerIt == m_extOfferObjects.end()) return;
    ExtOffer *offerWrap = offerIt.value();
    if (!offerWrap) return;
    dispatchSelection(mimes, [offerWrap](const QString &mime, int writeFd) {
        offerWrap->receive(mime, writeFd);
    }, source);
}

void WlrDataControlHelper::dispatchSelection(
    const QStringList &mimes,
    const std::function<void(const QString &, int)> &receive,
    const ActiveWindowInfo &source)
{
    if (m_paused) return; // capture paused (manual or session locked)

    auto *native = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    struct wl_display *display = native ? native->display() : nullptr;
    if (!display) return;

    const qint64 maxBytes = m_settings ? m_settings->maxItemBytes() : kMaxOfferBytes;
    const qint64 cap = (maxBytes > 0) ? qMin(maxBytes, kMaxOfferBytes) : kMaxOfferBytes;

    // Snapshot type flags on the GUI thread: SettingsManager is only ever
    // touched here, never on the reader worker.
    const bool wantFiles = !m_settings || m_settings->captureTypeEnabled(ContentType::Files);
    const bool wantImage = !m_settings || m_settings->captureTypeEnabled(ContentType::Image);
    const bool wantText = !m_settings || m_settings->captureTypeEnabled(ContentType::Text);
    const bool wantRich =
        !m_settings || m_settings->captureTypeEnabled(ContentType::RichText);
    // The record this selection would produce follows the same priority as
    // the build below; if the user disabled that type, stop before issuing
    // any receive() (the record would be dropped anyway).
    if (!mimes.isEmpty()) {
        ContentType primaryType = ContentType::Text;
        const auto advertises = [&mimes](const char *mime) {
            for (const QString &m : mimes)
                if (m == QLatin1String(mime))
                    return true;
            return false;
        };
        if (advertises("image/png") || advertises("image/jpeg"))
            primaryType = ContentType::Image;
        else if (advertises("text/uri-list"))
            primaryType = ContentType::Files;
        else if (advertises("text/html"))
            primaryType = ContentType::RichText;
        const bool primaryEnabled = !m_settings || m_settings->captureTypeEnabled(primaryType);
        if (!primaryEnabled)
            return;
    }

    const QStringList candidates =
        orderedMimeCandidates(wantFiles, wantImage, wantText, wantRich, mimes);
    if (candidates.isEmpty())
        return;
    // Pipes + receive() run here on the GUI thread; the blocking poll/read
    // loop runs on a worker thread, so a slow-loris source cannot freeze
    // the UI for the whole read budget.
    fetchMimesAsync(candidates, cap, wantFiles, wantImage, wantText, wantRich,
                    receive, source);
    wl_display_flush(display);
}

#include "WlrDataControlHelper.moc"
