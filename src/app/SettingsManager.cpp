#include "SettingsManager.h"

#include "ColorSchemeIndex.h"
#include "IconThemeIndex.h"
#include "SensitiveDataDetector.h"

#include <KConfig>
#include <KConfigGroup>

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

#include <cmath>

#include <unistd.h>
namespace {
const QString kGroupCapture = QStringLiteral("Capture");
const QString kGroupGeneral = QStringLiteral("General");
const QString kGroupHistory = QStringLiteral("History");
const QString kGroupPreview = QStringLiteral("Preview");
const QString kGroupOcr = QStringLiteral("Ocr");
const QString kGroupAutomation = QStringLiteral("Automation");
const QString kGroupUi = QStringLiteral("Ui");
const QString kGroupBackups = QStringLiteral("Backups");

constexpr int kDefaultQuickPasteCount = 9;
constexpr int kDefaultDebounceMs = 250;
// Automatic backups: keep a week of daily files by default.
constexpr int kDefaultBackupKeep = 7;
constexpr int kMaxBackupKeep = 100;
// Text size can be nudged up for readability, but not far enough to wreck the
// carefully sized list rows and toolbar.
constexpr int kMinFontPointDelta = -2;
constexpr int kMaxFontPointDelta = 6;
// Corner radius: 0 is square, 12 keeps even the largest card short of a pill.
constexpr int kMinCornerRadius = 0;
constexpr int kMaxCornerRadius = 12;
constexpr int kDefaultCornerRadius = 4;
// Window opacity floor: below 60 % text stops being readable on a busy
// desktop, so the slider cannot go there (100 % = fully opaque, the default).
constexpr int kMinWindowOpacityPercent = 60;
constexpr int kMaxWindowOpacityPercent = 100;
// History row layouts (SettingsManager::rowStyle). "double" is the classic
// preview + details row; anything unrecognized normalizes to it.
constexpr auto kRowStyleSingle = "single";
constexpr auto kRowStyleDouble = "double";
constexpr auto kRowStyleExtended = "extended";
constexpr qint64 kDefaultMaxItemBytes = 5 * 1024 * 1024; // 5 MiB
constexpr qint64 kDefaultMaxImageBytes = 8 * 1024 * 1024; // 8 MiB
constexpr qint64 kDefaultDiskCapBytes = 0; // unlimited
// Positive-value ceilings (security hardening): 0 still means "unlimited" by
// design, but a crafted/imported value like LLONG_MAX must not amplify one
// clipboard capture into gigabytes of stored text, a hash, or a DB bloat.
// The ceilings fit the largest legitimate single copy with headroom.
constexpr qint64 kMaxItemBytesCeiling = 32 * 1024 * 1024; // 32 MiB per entry
constexpr qint64 kMaxImageBytesCeiling = 64 * 1024 * 1024; // 64 MiB per entry
constexpr qint64 kMaxDiskCapCeiling = 1024LL * 1024 * 1024 * 1024; // 1 TiB
constexpr int kMaxEntriesCeiling = 5000000;
constexpr int kDefaultOcrMaxChars = 8192;
// Search box history: how many committed queries are kept.
constexpr int kMaxRecentSearches = 10;
// Bump when a migration step is added below; the file records this number.
constexpr int kCurrentConfigVersion = 1;

constexpr SettingsManager::SensitiveMode kDefaultSensitiveMode =
    SettingsManager::SensitiveMode::Exclude;

// Colors are stored as "#rrggbb". Anything unparsable reads back as "follow the
// color scheme", so a hand-edited config cannot blank out the UI text.
QString normalizedColor(const QString &value)
{
    const QColor color = QColor::fromString(value);
    return color.isValid() ? color.name(QColor::HexRgb) : QString();
}

// Paths written into a desktop entry must not carry control characters that
// could split the Exec= line or inject extra keys into the autostart file.
bool hasControlChars(const QString &path)
{
    for (const QChar c : path) {
        const ushort u = c.unicode();
        if (u < 0x20 || u == 0x7f)
            return true;
    }
    return false;
}

// An imported or restored autostart command becomes an Exec= line the session
// launches at the next login. The interactive file picker is an explicit local
// choice and is not routed here; a settings file or backup can arrive from
// elsewhere, so its command must already be a binary this account trusts: an
// existing executable owned by the current user or root and not group/other
// writable. This blocks a crafted file pointing the victim's session at another
// local account's planted executable (e.g. an attacker-owned /tmp binary).
bool isImportableAutostartCommand(const QString &path)
{
    if (path.isEmpty() || hasControlChars(path) || !QDir::isAbsolutePath(path))
        return false;
    const QFileInfo info(path);
    if (!info.exists() || !info.isFile() || !info.isExecutable())
        return false;
    const QString canonical = info.canonicalFilePath();
    if (canonical.isEmpty())
        return false;
    const QFileInfo canonicalInfo(canonical);
    const uint owner = canonicalInfo.ownerId();
    if (owner != uint(::getuid()) && owner != 0)
        return false;
    if (canonicalInfo.permissions() & (QFile::WriteGroup | QFile::WriteOther))
        return false;
    return true;
}

// OCR language codes are traineddata names, not paths: keep the same alphabet
// as OcrWorker::sanitizeLanguage so imported settings cannot store markup or
// traversal-shaped values.
QString sanitizedOcrLanguage(const QString &lang)
{
    const QString trimmed = lang.trimmed();
    const QString value = trimmed.isEmpty() ? QStringLiteral("eng") : trimmed;
    static const QRegularExpression allowed(
        QStringLiteral("^[A-Za-z_@-]{2,32}(\\+[A-Za-z_@-]{2,32})*$"));
    return allowed.match(value).hasMatch() ? value : QStringLiteral("eng");
}

// Desktop-entry argument quoting: Exec= is parsed without a shell, so quotes,
// backslashes and the like inside the path have to be escaped. Desktop field
// codes (%f, %u, ...) expand even inside double quotes, so literal '%' must be
// written as '%%'. The argument is always quoted, which the parser (and the
// systemd autostart generator) accepts.
QString desktopExecQuoted(const QString &path)
{
    QString escaped;
    escaped.reserve(path.size() + 2);
    escaped += QLatin1Char('"');
    for (const QChar character : path) {
        if (character == QLatin1Char('%')) {
            escaped += QStringLiteral("%%");
            continue;
        }
        if (character == QLatin1Char('"') || character == QLatin1Char('\\')
            || character == QLatin1Char('$') || character == QLatin1Char('`')) {
            escaped += QLatin1Char('\\');
        }
        escaped += character;
    }
    escaped += QLatin1Char('"');
    return escaped;
}

// The autostart entry must name the executable: a bare "egoboard" is resolved
// against the PATH of whoever reads the file, and the systemd xdg-autostart
// generator runs with a minimal environment - it then skips the entry with
// "executable specified in Exec= does not exist" and the app never starts.
// Returns empty when the path carries control characters (e.g. a newline in
// an APPIMAGE or binary filename) that could inject extra desktop keys.
QByteArray autostartEntryContents(const QString &executable)
{
    if (executable.isEmpty() || hasControlChars(executable))
        return {};
    QByteArray entry;
    entry += "[Desktop Entry]\n";
    entry += "Type=Application\n";
    entry += "Name=Egoboard\n";
    entry += "Comment=Clipboard history manager\n";
    entry += "Exec=" + desktopExecQuoted(executable).toUtf8() + "\n";
    entry += "Icon=egoboard\n";
    entry += "Terminal=false\n";
    entry += "X-KDE-autostart-phase=2\n";
    entry += "X-GNOME-Autostart-enabled=true\n";
    return entry;
}

// Atomic replace with owner-only permissions set on the temp handle before
// commit (never follow/truncate a symlinked target in place).
bool writeAutostartFile(const QString &path, const QByteArray &contents)
{
    if (contents.isEmpty())
        return false;
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        return false;
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    if (file.write(contents) != contents.size())
        return false;
    return file.commit();
}

// KConfig preserves a pre-existing file's mode across sync(), so a legacy
// 0644 egoboardrc stays world-readable despite storing recent search strings
// and custom sensitive patterns. Tighten the real on-disk path (name() alone
// is only the config name, not the absolute path).
void lockDownConfigFile(const KConfig *config)
{
    if (!config || config->name().isEmpty())
        return;
    const QString path = QStandardPaths::writableLocation(config->locationType())
        + QLatin1Char('/') + config->name();
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
}
} // namespace

SettingsManager::SettingsManager(QObject *parent)
    : QObject(parent)
    , m_config(new KConfig(QStringLiteral("egoboardrc"), KConfig::NoGlobals))
{
    migrateConfig();
    lockDownConfigFile(m_config); // also tighten a pre-existing 0644 file
}

int SettingsManager::currentConfigVersion()
{
    return kCurrentConfigVersion;
}

int SettingsManager::configVersion() const
{
    return m_config->group(kGroupGeneral).readEntry("ConfigVersion", 0);
}

void SettingsManager::migrateConfig()
{
    KConfigGroup general = m_config->group(kGroupGeneral);
    const int stored = general.readEntry("ConfigVersion", 0);
    if (stored >= kCurrentConfigVersion)
        return; // current, or written by a newer build (never downgrade)

    if (stored < 1) {
        // v0 -> v1: values written before the version existed were never
        // validated, so bring them into the ranges the UI accepts.
        KConfigGroup history = m_config->group(kGroupHistory);
        const int debounce = history.readEntry("DebounceMs", kDefaultDebounceMs);
        if (debounce < 50 || debounce > 5000)
            history.writeEntry("DebounceMs", qBound(50, debounce, 5000));
        const char *const byteCaps[] = {"MaxItemBytes", "MaxImageBytes", "DiskCapBytes", "MaxEntries"};
        for (const char *key : byteCaps) {
            const qint64 value = history.readEntry<qint64>(key, qint64(0));
            if (value < 0)
                history.writeEntry<qint64>(key, qint64(0));
        }
        const int quickPaste = general.readEntry("QuickPasteCount", kDefaultQuickPasteCount);
        if (quickPaste < 1 || quickPaste > 9)
            general.writeEntry("QuickPasteCount", qBound(1, quickPaste, 9));
        KConfigGroup ocr = m_config->group(kGroupOcr);
        const int maxChars = ocr.readEntry("MaxChars", kDefaultOcrMaxChars);
        if (maxChars < 512 || maxChars > 65536)
            ocr.writeEntry("MaxChars", qBound(512, maxChars, 65536));
    }

    general.writeEntry("ConfigVersion", kCurrentConfigVersion);
    m_config->sync();
    lockDownConfigFile(m_config);
}

SettingsManager::~SettingsManager()
{
    m_config->sync();
    lockDownConfigFile(m_config);
    delete m_config;
}

namespace {
// The four capture-type switches live in group Capture and default to true.
bool readCaptureType(const KConfig *config, const char *key)
{
    return config->group(kGroupCapture).readEntry(key, true);
}
} // namespace

bool SettingsManager::captureText() const
{
    return readCaptureType(m_config, "CaptureText");
}

void SettingsManager::setCaptureText(bool enabled)
{
    m_config->group(kGroupCapture).writeEntry("CaptureText", enabled);
    save();
}

bool SettingsManager::captureRichText() const
{
    return readCaptureType(m_config, "CaptureRichText");
}

void SettingsManager::setCaptureRichText(bool enabled)
{
    m_config->group(kGroupCapture).writeEntry("CaptureRichText", enabled);
    save();
}

bool SettingsManager::captureImages() const
{
    return readCaptureType(m_config, "CaptureImages");
}

void SettingsManager::setCaptureImages(bool enabled)
{
    m_config->group(kGroupCapture).writeEntry("CaptureImages", enabled);
    save();
}

bool SettingsManager::captureFiles() const
{
    return readCaptureType(m_config, "CaptureFiles");
}

void SettingsManager::setCaptureFiles(bool enabled)
{
    m_config->group(kGroupCapture).writeEntry("CaptureFiles", enabled);
    save();
}

namespace {
// Reads a TrayClick from the config, falling back to `fallback` for values that
// are out of range (a hand-edited or future config).
SettingsManager::TrayClick readTrayClick(const KConfigGroup &group, const char *key,
                                         SettingsManager::TrayClick fallback)
{
    const int value = group.readEntry(key, int(fallback));
    if (value < int(SettingsManager::TrayClick::ShowWindow)
        || value > int(SettingsManager::TrayClick::Nothing))
        return fallback;
    return static_cast<SettingsManager::TrayClick>(value);
}
} // namespace

bool SettingsManager::pauseOnLock() const
{
    return m_config->group(kGroupCapture).readEntry("PauseOnLock", true);
}

void SettingsManager::setPauseOnLock(bool pause)
{
    m_config->group(kGroupCapture).writeEntry("PauseOnLock", pause);
    save();
}

SettingsManager::TrayClick SettingsManager::trayPrimaryClick() const
{
    // A left click has always toggled the window: keep that as the default.
    return readTrayClick(m_config->group(kGroupUi), "TrayPrimaryClick", TrayClick::ShowWindow);
}

void SettingsManager::setTrayPrimaryClick(TrayClick action)
{
    m_config->group(kGroupUi).writeEntry("TrayPrimaryClick", int(action));
    save();
}

SettingsManager::TrayClick SettingsManager::traySecondaryClick() const
{
    // Middle click opened quick paste before this setting existed.
    return readTrayClick(m_config->group(kGroupUi), "TraySecondaryClick", TrayClick::QuickPaste);
}

void SettingsManager::setTraySecondaryClick(TrayClick action)
{
    m_config->group(kGroupUi).writeEntry("TraySecondaryClick", int(action));
    save();
}

bool SettingsManager::trayWheelCycles() const
{
    return m_config->group(kGroupUi).readEntry("TrayWheelCycles", true);
}

void SettingsManager::setTrayWheelCycles(bool enabled)
{
    m_config->group(kGroupUi).writeEntry("TrayWheelCycles", enabled);
    save();
}

bool SettingsManager::captureTypeEnabled(ContentType type) const
{
    switch (type) {
    case ContentType::Text: return captureText();
    case ContentType::RichText: return captureRichText();
    case ContentType::Image: return captureImages();
    case ContentType::Files: return captureFiles();
    }
    return true;
}

bool SettingsManager::startVisible() const
{
    return m_config->group(kGroupGeneral).readEntry("StartVisible", false);
}

void SettingsManager::setStartVisible(bool visible)
{
    m_config->group(kGroupGeneral).writeEntry("StartVisible", visible);
    save();
}

bool SettingsManager::hideOnFocusOut() const
{
    return m_config->group(kGroupGeneral).readEntry("HideOnFocusOut", false);
}

void SettingsManager::setHideOnFocusOut(bool hide)
{
    m_config->group(kGroupGeneral).writeEntry("HideOnFocusOut", hide);
    save();
}

bool SettingsManager::monitorPrimarySelection() const
{
    return m_config->group(kGroupGeneral).readEntry("MonitorPrimarySelection", false);
}

void SettingsManager::setMonitorPrimarySelection(bool monitor)
{
    m_config->group(kGroupGeneral).writeEntry("MonitorPrimarySelection", monitor);
    save();
}

int SettingsManager::quickPasteCount() const
{
    return qBound(1, m_config->group(kGroupGeneral).readEntry("QuickPasteCount",
                                                              kDefaultQuickPasteCount), 9);
}

void SettingsManager::setQuickPasteCount(int count)
{
    m_config->group(kGroupGeneral).writeEntry("QuickPasteCount", qBound(1, count, 9));
    save();
}

bool SettingsManager::quickPasteTwoLine() const
{
    return m_config->group(kGroupUi).readEntry("QuickPasteTwoLine", false);
}

void SettingsManager::setQuickPasteTwoLine(bool enabled)
{
    m_config->group(kGroupUi).writeEntry("QuickPasteTwoLine", enabled);
    save();
}

QPoint SettingsManager::quickPastePos(const QString &screen) const
{
    if (screen.isEmpty())
        return QPoint();
    const QStringList parts =
        m_config->group(kGroupUi).readEntry(QStringLiteral("QuickPastePos_") + screen,
                                            QStringList());
    if (parts.size() != 2)
        return QPoint();
    bool okX = false, okY = false;
    const int x = parts.at(0).toInt(&okX);
    const int y = parts.at(1).toInt(&okY);
    if (!okX || !okY)
        return QPoint(-1, -1); // sentinel: stored but unparsable, never (0,0)
    return QPoint(x, y);
}

void SettingsManager::setQuickPastePos(const QString &screen, const QPoint &pos)
{
    if (screen.isEmpty())
        return;
    m_config->group(kGroupUi).writeEntry(QStringLiteral("QuickPastePos_") + screen,
                                         QStringList{QString::number(pos.x()),
                                                     QString::number(pos.y())});
    save();
}

void SettingsManager::clearQuickPastePos(const QString &screen)
{
    if (screen.isEmpty())
        return;
    m_config->group(kGroupUi).deleteEntry(QStringLiteral("QuickPastePos_") + screen);
    save();
}

bool SettingsManager::autostartEnabled() const
{
    return m_config->group(kGroupGeneral).readEntry("Autostart", false);
}

QString SettingsManager::autostartExecutablePath()
{
    // An AppImage mounts at a path that changes on every launch, so the entry
    // has to point at the .AppImage file itself.
    const QByteArray appImage = qgetenv("APPIMAGE");
    if (!appImage.isEmpty())
        return QString::fromLocal8Bit(appImage);
    return QCoreApplication::applicationFilePath();
}

void SettingsManager::setAutostartEnabled(bool enabled)
{
    const QString path = autostartDesktopFilePath();
    if (enabled) {
        const QByteArray entry = autostartEntryContents(effectiveAutostartCommand());
        if (!writeAutostartFile(path, entry)) {
            // Unsafe (control chars in path) or unwritable target: fail
            // closed so neither config nor .desktop claims an unsafe entry.
            m_config->group(kGroupGeneral).writeEntry("Autostart", false);
            save();
            return;
        }
        m_config->group(kGroupGeneral).writeEntry("Autostart", true);
    } else {
        m_config->group(kGroupGeneral).writeEntry("Autostart", false);
        QFile::remove(path);
    }
    save();
}

void SettingsManager::ensureAutostartEntry()
{
    if (!autostartEnabled())
        return;

    const QString path = autostartDesktopFilePath();
    const QByteArray expected = autostartEntryContents(effectiveAutostartCommand());
    if (expected.isEmpty())
        return; // never write an entry with control characters in Exec=

    QFile file(path);
    if (file.exists() && file.open(QIODevice::ReadOnly)) {
        const bool upToDate = file.readAll() == expected;
        file.close();
        if (upToDate)
            return; // already points at the right executable (no rewrite loop)
    }

    writeAutostartFile(path, expected);
}

QString SettingsManager::autostartCommand() const
{
    const QString stored = m_config->group(kGroupGeneral).readEntry("AutostartCommand", QString());
    if (stored.isEmpty())
        return QString();
    const QString absolute = QFileInfo(stored).absoluteFilePath();
    return hasControlChars(absolute) ? QString() : absolute;
}

void SettingsManager::setAutostartCommand(const QString &path)
{
    QString normalized;
    if (!path.isEmpty()) {
        const QString absolute = QFileInfo(path).absoluteFilePath();
        normalized = hasControlChars(absolute) ? QString() : absolute;
    }
    m_config->group(kGroupGeneral).writeEntry("AutostartCommand", normalized);
    // Keep the entry in step with the choice right away, not just on next start.
    ensureAutostartEntry();
    save();
}

QString SettingsManager::effectiveAutostartCommand() const
{
    const QString chosen = autostartCommand();
    if (!chosen.isEmpty()) {
        const QFileInfo info(chosen);
        if (info.isFile() && info.isExecutable())
            return chosen;
        // The chosen file moved away: fall back to the running binary rather than
        // writing an entry the session would silently skip at login.
    }
    return autostartExecutablePath();
}

int SettingsManager::debounceMs() const
{
    return qBound(50, m_config->group(kGroupHistory).readEntry("DebounceMs",
                                                               kDefaultDebounceMs), 5000);
}

void SettingsManager::setDebounceMs(int ms)
{
    m_config->group(kGroupHistory).writeEntry("DebounceMs", qBound(50, ms, 5000));
    save();
}

SettingsManager::SensitiveMode SettingsManager::sensitiveMode() const
{
    const int value = m_config->group(kGroupHistory).readEntry(
        "SensitiveMode", static_cast<int>(kDefaultSensitiveMode));
    switch (value) {
    case static_cast<int>(SensitiveMode::Off):
        return SensitiveMode::Off;
    case static_cast<int>(SensitiveMode::Mark):
        return SensitiveMode::Mark;
    case static_cast<int>(SensitiveMode::Redact):
        return SensitiveMode::Redact;
    default:
        return SensitiveMode::Exclude;
    }
}

void SettingsManager::setSensitiveMode(SensitiveMode mode)
{
    m_config->group(kGroupHistory).writeEntry("SensitiveMode", static_cast<int>(mode));
    save();
}

QStringList SettingsManager::redactKinds() const
{
    const QStringList stored = m_config->group(kGroupHistory).readEntry("RedactKinds", QStringList());
    if (stored.isEmpty())
        return SensitiveDataDetector::allKinds(); // empty stored list = redact everything
    return stored;
}

void SettingsManager::setRedactKinds(const QStringList &kinds)
{
    constexpr int kMaxKinds = 64;
    constexpr int kMaxKindChars = 64;
    QStringList cleaned;
    cleaned.reserve(qMin(kinds.size(), kMaxKinds));
    for (QString kind : kinds) {
        kind = kind.trimmed();
        if (kind.isEmpty() || kind.size() > kMaxKindChars)
            continue;
        if (!cleaned.contains(kind))
            cleaned << kind;
        if (cleaned.size() >= kMaxKinds)
            break;
    }
    m_config->group(kGroupHistory).writeEntry("RedactKinds", cleaned);
    save();
}

QList<ExpireRule> SettingsManager::expireRules() const
{
    return decodeRules(m_config->group(kGroupHistory).readEntry("ExpireRules", QStringList()));
}

void SettingsManager::setExpireRules(const QList<ExpireRule> &rules)
{
    m_config->group(kGroupHistory).writeEntry("ExpireRules", encodeRules(rules));
    save();
}

qint64 SettingsManager::maxItemBytes() const
{
    // Upper-clamped on read so a hand-edited config cannot amplify captures
    // either; 0 (unlimited) and negative legacy values pass through as-is.
    return qMin(m_config->group(kGroupHistory).readEntry<qint64>("MaxItemBytes", kDefaultMaxItemBytes),
                kMaxItemBytesCeiling);
}

void SettingsManager::setMaxItemBytes(qint64 bytes)
{
    m_config->group(kGroupHistory).writeEntry<qint64>("MaxItemBytes",
                                                      qBound<qint64>(0, bytes, kMaxItemBytesCeiling));
    save();
}

qint64 SettingsManager::maxImageBytes() const
{
    // fallback to maxItemBytes for old configs
    if (!m_config->group(kGroupHistory).hasKey("MaxImageBytes"))
        return maxItemBytes();
    return qMin(m_config->group(kGroupHistory).readEntry<qint64>("MaxImageBytes", kDefaultMaxImageBytes),
                kMaxImageBytesCeiling);
}

void SettingsManager::setMaxImageBytes(qint64 bytes)
{
    m_config->group(kGroupHistory).writeEntry<qint64>("MaxImageBytes", qBound<qint64>(0, bytes, kMaxImageBytesCeiling));
    save();
}

qint64 SettingsManager::diskCapBytes() const
{
    return qMin(m_config->group(kGroupHistory).readEntry<qint64>("DiskCapBytes", kDefaultDiskCapBytes),
                kMaxDiskCapCeiling);
}

void SettingsManager::setDiskCapBytes(qint64 bytes)
{
    m_config->group(kGroupHistory).writeEntry<qint64>("DiskCapBytes", qBound<qint64>(0, bytes, kMaxDiskCapCeiling));
    save();
}

int SettingsManager::maxEntries() const
{
    return qBound(0, m_config->group(kGroupHistory).readEntry("MaxEntries", 0), kMaxEntriesCeiling);
}

void SettingsManager::setMaxEntries(int maxEntries)
{
    m_config->group(kGroupHistory).writeEntry("MaxEntries", qBound(0, maxEntries, kMaxEntriesCeiling));
    save();
}

QStringList SettingsManager::ignoredSourceApps() const
{
    const QStringList stored =
        m_config->group(kGroupHistory).readEntry("IgnoredApps", QStringList());
    constexpr int kMaxApps = 256;
    constexpr int kMaxAppChars = 256;
    if (stored.size() <= kMaxApps) {
        // Fast path: only sanity-trim oversized entries from a hand-edited file.
        bool clean = true;
        for (const QString &a : stored) {
            if (a.size() > kMaxAppChars) {
                clean = false;
                break;
            }
        }
        if (clean)
            return stored;
    }
    QStringList cleaned;
    cleaned.reserve(qMin(stored.size(), kMaxApps));
    for (const QString &raw : stored) {
        const QString a = raw.trimmed();
        if (a.isEmpty() || a.size() > kMaxAppChars || cleaned.contains(a))
            continue;
        cleaned << a;
        if (cleaned.size() >= kMaxApps)
            break;
    }
    return cleaned;
}

void SettingsManager::setIgnoredSourceApps(const QStringList &apps)
{
    constexpr int kMaxApps = 256;
    constexpr int kMaxAppChars = 256;
    QStringList cleaned;
    cleaned.reserve(qMin(apps.size(), kMaxApps));
    for (QString a : apps) {
        a = a.trimmed();
        if (a.isEmpty() || a.size() > kMaxAppChars)
            continue;
        if (!cleaned.contains(a))
            cleaned << a;
        if (cleaned.size() >= kMaxApps)
            break;
    }
    cleaned.removeDuplicates();
    m_config->group(kGroupHistory).writeEntry("IgnoredApps", cleaned);
    save();
}

bool SettingsManager::isSourceIgnored(const QString &app) const
{
    if (app.isEmpty()) return false;
    const QStringList ignored = ignoredSourceApps();
    // Rebuild the compiled cache only when the configured list changed
    // (P4-11: this runs per captured record, so per-call QRegularExpression
    // construction dominated clipboard bursts).
    if (ignored != m_cachedIgnoreApps) {
        m_cachedIgnoreApps = ignored;
        m_cachedIgnoreRegex.clear();
        m_cachedIgnoreExact.clear();
        for (const QString &pat : ignored) {
            if (pat.contains(QLatin1Char('*')) || pat.contains(QLatin1Char('?'))) {
                m_cachedIgnoreRegex.append(QRegularExpression(
                    QRegularExpression::wildcardToRegularExpression(pat),
                    QRegularExpression::CaseInsensitiveOption));
            } else {
                m_cachedIgnoreExact.append(pat);
            }
        }
    }
    for (const QString &pat : m_cachedIgnoreExact) {
        if (pat.compare(app, Qt::CaseInsensitive) == 0) return true;
    }
    for (const QRegularExpression &re : m_cachedIgnoreRegex) {
        if (re.match(app).hasMatch()) return true;
    }
    return false;
}

QList<QPair<QString, QRegularExpression>> SettingsManager::compiledCustomSensitivePatterns()
    const
{
    const QStringList pats = customSensitivePatterns();
    if (pats != m_cachedCustomPatterns) {
        m_cachedCustomPatterns = pats;
        m_cachedCustomCompiled.clear();
        for (const QString &pat : pats) {
            if (pat.size() > 200)
                continue;
            QRegularExpression re(pat, QRegularExpression::CaseInsensitiveOption);
            if (re.isValid())
                m_cachedCustomCompiled.append({pat, re});
        }
    }
    return m_cachedCustomCompiled;
}

QStringList SettingsManager::customSensitivePatterns() const
{
    return m_config->group(kGroupHistory).readEntry("CustomSensitivePatterns", QStringList());
}

void SettingsManager::setCustomSensitivePatterns(const QStringList &patterns)
{
    // Validate on save so a planted config/import cannot arm ReDoS on the
    // capture path: length cap + must compile.
    constexpr int kMaxPatternChars = 200;
    constexpr int kMaxPatternCount = 32;
    QStringList cleaned;
    for (QString p : patterns) {
        p = p.trimmed();
        if (p.isEmpty() || p.size() > kMaxPatternChars)
            continue;
        const QRegularExpression re(p, QRegularExpression::CaseInsensitiveOption);
        if (!re.isValid())
            continue;
        if (!cleaned.contains(p))
            cleaned << p;
        if (cleaned.size() >= kMaxPatternCount)
            break;
    }
    m_config->group(kGroupHistory).writeEntry("CustomSensitivePatterns", cleaned);
    save();
}

bool SettingsManager::ocrEnabled() const
{
    return m_config->group(kGroupHistory).readEntry("OcrEnabled", true);
}

void SettingsManager::setOcrEnabled(bool enabled)
{
    m_config->group(kGroupHistory).writeEntry("OcrEnabled", enabled);
    save();
}

QString SettingsManager::ocrLanguage() const
{
    return sanitizedOcrLanguage(
        m_config->group(kGroupOcr).readEntry("Language", QStringLiteral("eng")));
}

void SettingsManager::setOcrLanguage(const QString &lang)
{
    m_config->group(kGroupOcr).writeEntry("Language", sanitizedOcrLanguage(lang));
    save();
}

int SettingsManager::ocrMaxChars() const
{
    return qBound(512, m_config->group(kGroupOcr).readEntry("MaxChars", kDefaultOcrMaxChars), 65536);
}

void SettingsManager::setOcrMaxChars(int chars)
{
    m_config->group(kGroupOcr).writeEntry("MaxChars", qBound(512, chars, 65536));
    save();
}

bool SettingsManager::previewCodeHighlight() const
{
    return m_config->group(kGroupPreview).readEntry("CodeHighlight", true);
}

void SettingsManager::setPreviewCodeHighlight(bool enabled)
{
    m_config->group(kGroupPreview).writeEntry("CodeHighlight", enabled);
    save();
}

bool SettingsManager::previewLinkify() const
{
    return m_config->group(kGroupPreview).readEntry("Linkify", true);
}

void SettingsManager::setPreviewLinkify(bool enabled)
{
    m_config->group(kGroupPreview).writeEntry("Linkify", enabled);
    save();
}

bool SettingsManager::previewColorSwatches() const
{
    return m_config->group(kGroupPreview).readEntry("ColorSwatches", true);
}

void SettingsManager::setPreviewColorSwatches(bool enabled)
{
    m_config->group(kGroupPreview).writeEntry("ColorSwatches", enabled);
    save();
}

QStringList SettingsManager::disabledScripts() const
{
    return m_config->group(kGroupAutomation).readEntry("DisabledScripts", QStringList());
}

void SettingsManager::setDisabledScripts(const QStringList &ids)
{
    m_config->group(kGroupAutomation).writeEntry("DisabledScripts", ids);
    save();
}

bool SettingsManager::isScriptDisabled(const QString &id) const
{
    return disabledScripts().contains(id, Qt::CaseSensitive);
}

void SettingsManager::setScriptDisabled(const QString &id, bool disabled)
{
    QStringList cur = disabledScripts();
    if (disabled) {
        if (!cur.contains(id)) cur << id;
    } else {
        cur.removeAll(id);
    }
    setDisabledScripts(cur);
}

QStringList SettingsManager::hiddenTransforms() const
{
    return m_config->group(kGroupAutomation).readEntry("HiddenTransforms", QStringList());
}

void SettingsManager::setHiddenTransforms(const QStringList &names)
{
    m_config->group(kGroupAutomation).writeEntry("HiddenTransforms", names);
    save();
}

bool SettingsManager::isTransformHidden(const QString &name) const
{
    return hiddenTransforms().contains(name, Qt::CaseInsensitive);
}

QString SettingsManager::trayMode() const
{
    const QString v = m_config->group(kGroupUi).readEntry("TrayMode", QStringLiteral("auto"));
    if (v == QLatin1String("always") || v == QLatin1String("hidden")) return v;
    return QStringLiteral("auto");
}

void SettingsManager::setTrayMode(const QString &mode)
{
    QString v = mode;
    if (v != QLatin1String("always") && v != QLatin1String("hidden")) v = QStringLiteral("auto");
    m_config->group(kGroupUi).writeEntry("TrayMode", v);
    save();
}

bool SettingsManager::notificationsEnabled() const
{
    return m_config->group(kGroupUi).readEntry("NotificationsEnabled", true);
}

void SettingsManager::setNotificationsEnabled(bool enabled)
{
    m_config->group(kGroupUi).writeEntry("NotificationsEnabled", enabled);
    save();
}

bool SettingsManager::captureSoundEnabled() const
{
    return m_config->group(kGroupUi).readEntry("CaptureSound", true);
}

void SettingsManager::setCaptureSoundEnabled(bool enabled)
{
    m_config->group(kGroupUi).writeEntry("CaptureSound", enabled);
    save();
}

bool SettingsManager::captureNotificationEnabled() const
{
    return m_config->group(kGroupUi).readEntry("CaptureNotification", true);
}

void SettingsManager::setCaptureNotificationEnabled(bool enabled)
{
    m_config->group(kGroupUi).writeEntry("CaptureNotification", enabled);
    save();
}

QString SettingsManager::theme() const
{
    // Theme ids are checked against the color schemes actually installed: a
    // scheme that was uninstalled since the last run collapses to "system".
    const QString v = m_config->group(kGroupUi).readEntry("Theme", QStringLiteral("system"));
    return ColorSchemeIndex::isValid(v) ? v : QStringLiteral("system");
}

void SettingsManager::setTheme(const QString &theme)
{
    const QString v = ColorSchemeIndex::isValid(theme) ? theme : QStringLiteral("system");
    m_config->group(kGroupUi).writeEntry("Theme", v);
    save();
}

QString SettingsManager::iconTheme() const
{
    // Same rule as the color scheme: only icon themes that are actually
    // installed stay selected, anything else follows the desktop again.
    const QString v = m_config->group(kGroupUi).readEntry("IconTheme", QStringLiteral("system"));
    return IconThemeIndex::isValid(v) ? v : QStringLiteral("system");
}

void SettingsManager::setIconTheme(const QString &theme)
{
    const QString v = IconThemeIndex::isValid(theme) ? theme : QStringLiteral("system");
    m_config->group(kGroupUi).writeEntry("IconTheme", v);
    save();
}

int SettingsManager::fontPointDelta() const
{
    return qBound(kMinFontPointDelta, m_config->group(kGroupUi).readEntry("FontPointDelta", 0),
                  kMaxFontPointDelta);
}

void SettingsManager::setFontPointDelta(int delta)
{
    m_config->group(kGroupUi).writeEntry("FontPointDelta",
                                         qBound(kMinFontPointDelta, delta, kMaxFontPointDelta));
    save();
}

QString SettingsManager::textColor() const
{
    return normalizedColor(m_config->group(kGroupUi).readEntry("TextColor", QString()));
}

void SettingsManager::setTextColor(const QString &color)
{
    m_config->group(kGroupUi).writeEntry("TextColor", normalizedColor(color));
    save();
}

QString SettingsManager::dimTextColor() const
{
    return normalizedColor(m_config->group(kGroupUi).readEntry("DimTextColor", QString()));
}

void SettingsManager::setDimTextColor(const QString &color)
{
    m_config->group(kGroupUi).writeEntry("DimTextColor", normalizedColor(color));
    save();
}

TextAppearance::Overrides SettingsManager::textAppearance() const
{
    TextAppearance::Overrides overrides;
    overrides.fontPointDelta = fontPointDelta();
    overrides.textColor = QColor::fromString(textColor());
    overrides.customText = overrides.textColor.isValid();
    overrides.dimTextColor = QColor::fromString(dimTextColor());
    overrides.customDimText = overrides.dimTextColor.isValid();
    overrides.accentColor = QColor::fromString(accentColor());
    overrides.customAccent = overrides.accentColor.isValid();
    return overrides;
}

QString SettingsManager::accentColor() const
{
    return normalizedColor(m_config->group(kGroupUi).readEntry("AccentColor", QString()));
}

void SettingsManager::setAccentColor(const QString &color)
{
    m_config->group(kGroupUi).writeEntry("AccentColor", normalizedColor(color));
    save();
}

int SettingsManager::cornerRadius() const
{
    return qBound(kMinCornerRadius,
                  m_config->group(kGroupUi).readEntry("CornerRadius", kDefaultCornerRadius),
                  kMaxCornerRadius);
}

void SettingsManager::setCornerRadius(int px)
{
    m_config->group(kGroupUi).writeEntry("CornerRadius",
                                         qBound(kMinCornerRadius, px, kMaxCornerRadius));
    save();
}

int SettingsManager::windowOpacityPercent() const
{
    return qBound(kMinWindowOpacityPercent,
                  m_config->group(kGroupUi).readEntry("WindowOpacity", kMaxWindowOpacityPercent),
                  kMaxWindowOpacityPercent);
}

void SettingsManager::setWindowOpacityPercent(int percent)
{
    m_config->group(kGroupUi).writeEntry(
        "WindowOpacity",
        qBound(kMinWindowOpacityPercent, percent, kMaxWindowOpacityPercent));
    save();
}

bool SettingsManager::toolbarIconOnly() const
{
    return m_config->group(kGroupUi).readEntry("ToolbarIconOnly", false);
}

void SettingsManager::setToolbarIconOnly(bool iconOnly)
{
    m_config->group(kGroupUi).writeEntry("ToolbarIconOnly", iconOnly);
    save();
}

bool SettingsManager::reduceMotion() const
{
    return m_config->group(kGroupUi).readEntry("ReduceMotion", false);
}

void SettingsManager::setReduceMotion(bool reduce)
{
    m_config->group(kGroupUi).writeEntry("ReduceMotion", reduce);
    save();
}

bool SettingsManager::timelineEnabled() const
{
    return m_config->group(kGroupUi).readEntry("TimelineEnabled", true);
}

void SettingsManager::setTimelineEnabled(bool enabled)
{
    m_config->group(kGroupUi).writeEntry("TimelineEnabled", enabled);
    save();
}

bool SettingsManager::groupByDay() const
{
    return m_config->group(kGroupUi).readEntry("GroupByDay", false);
}

void SettingsManager::setGroupByDay(bool enabled)
{
    m_config->group(kGroupUi).writeEntry("GroupByDay", enabled);
    save();
}

bool SettingsManager::showEntryIndex() const
{
    return m_config->group(kGroupUi).readEntry("ShowEntryIndex", false);
}

void SettingsManager::setShowEntryIndex(bool show)
{
    m_config->group(kGroupUi).writeEntry("ShowEntryIndex", show);
    save();
}

bool SettingsManager::showUseCountBadge() const
{
    return m_config->group(kGroupUi).readEntry("ShowUseCountBadge", false);
}

void SettingsManager::setShowUseCountBadge(bool show)
{
    m_config->group(kGroupUi).writeEntry("ShowUseCountBadge", show);
    save();
}

bool SettingsManager::showSourceApp() const
{
    return m_config->group(kGroupUi).readEntry("ShowSourceApp", true);
}

void SettingsManager::setShowSourceApp(bool show)
{
    m_config->group(kGroupUi).writeEntry("ShowSourceApp", show);
    save();
}

bool SettingsManager::showPayloadSize() const
{
    return m_config->group(kGroupUi).readEntry("ShowPayloadSize", true);
}

void SettingsManager::setShowPayloadSize(bool show)
{
    m_config->group(kGroupUi).writeEntry("ShowPayloadSize", show);
    save();
}

bool SettingsManager::alternateRowColors() const
{
    return m_config->group(kGroupUi).readEntry("AlternateRowColors", false);
}

void SettingsManager::setAlternateRowColors(bool on)
{
    m_config->group(kGroupUi).writeEntry("AlternateRowColors", on);
    save();
}

bool SettingsManager::privacyBlur() const
{
    return m_config->group(kGroupUi).readEntry("PrivacyBlur", false);
}

void SettingsManager::setPrivacyBlur(bool blur)
{
    m_config->group(kGroupUi).writeEntry("PrivacyBlur", blur);
    save();
}

bool SettingsManager::previewPlainTextOnly() const
{
    return m_config->group(kGroupUi).readEntry("PreviewPlainTextOnly", true);
}

void SettingsManager::setPreviewPlainTextOnly(bool on)
{
    m_config->group(kGroupUi).writeEntry("PreviewPlainTextOnly", on);
    save();
}

bool SettingsManager::previewMonospace() const
{
    return m_config->group(kGroupUi).readEntry("PreviewMonospace", false);
}

void SettingsManager::setPreviewMonospace(bool on)
{
    m_config->group(kGroupUi).writeEntry("PreviewMonospace", on);
    save();
}

bool SettingsManager::closeAfterPaste() const
{
    return m_config->group(kGroupUi).readEntry("CloseAfterPaste", true);
}

void SettingsManager::setCloseAfterPaste(bool close)
{
    m_config->group(kGroupUi).writeEntry("CloseAfterPaste", close);
    save();
}

bool SettingsManager::bumpOnPaste() const
{
    return m_config->group(kGroupUi).readEntry("BumpOnPaste", true);
}

void SettingsManager::setBumpOnPaste(bool bump)
{
    m_config->group(kGroupUi).writeEntry("BumpOnPaste", bump);
    save();
}

bool SettingsManager::pasteAsPlainText() const
{
    return m_config->group(kGroupUi).readEntry("PasteAsPlainText", false);
}

void SettingsManager::setPasteAsPlainText(bool plain)
{
    m_config->group(kGroupUi).writeEntry("PasteAsPlainText", plain);
    save();
}

bool SettingsManager::portalPasteEnabled() const
{
    // Opt-in Wayland portal paste (RemoteDesktop Ctrl+V); off by default so
    // nothing ever talks to the portal without an explicit choice.
    return m_config->group(kGroupUi).readEntry("PortalPaste", false);
}

void SettingsManager::setPortalPasteEnabled(bool enabled)
{
    m_config->group(kGroupUi).writeEntry("PortalPaste", enabled);
    save();
}

QString SettingsManager::listDensity() const
{
    const QString v = m_config->group(kGroupUi).readEntry("ListDensity", QStringLiteral("comfortable"));
    if (v == QLatin1String("compact") || v == QLatin1String("spacious"))
        return v;
    return QStringLiteral("comfortable");
}

void SettingsManager::setListDensity(const QString &density)
{
    QString v = density;
    if (v != QLatin1String("compact") && v != QLatin1String("spacious"))
        v = QStringLiteral("comfortable");
    m_config->group(kGroupUi).writeEntry("ListDensity", v);
    save();
}

QString SettingsManager::rowStyle() const
{
    const QString v = m_config->group(kGroupUi).readEntry("RowStyle", QString::fromLatin1(kRowStyleDouble));
    if (v == QLatin1String(kRowStyleSingle) || v == QLatin1String(kRowStyleExtended))
        return v;
    return QString::fromLatin1(kRowStyleDouble);
}

void SettingsManager::setRowStyle(const QString &style)
{
    QString v = style;
    if (v != QLatin1String(kRowStyleSingle) && v != QLatin1String(kRowStyleExtended))
        v = QString::fromLatin1(kRowStyleDouble);
    m_config->group(kGroupUi).writeEntry("RowStyle", v);
    save();
}

int SettingsManager::sortMode() const
{
    const int v = m_config->group(kGroupUi).readEntry("SortMode", 0);
    return (v >= 0 && v <= 2) ? v : 0;
}

void SettingsManager::setSortMode(int mode)
{
    m_config->group(kGroupUi).writeEntry("SortMode", (mode >= 0 && mode <= 2) ? mode : 0);
    save();
}

int SettingsManager::searchScope() const
{
    const int v = m_config->group(kGroupUi).readEntry("SearchScope", 0);
    return (v >= 0 && v <= 3) ? v : 0;
}

void SettingsManager::setSearchScope(int scope)
{
    m_config->group(kGroupUi).writeEntry("SearchScope", (scope >= 0 && scope <= 3) ? scope : 0);
    save();
}

QStringList SettingsManager::recentSearches() const
{
    QStringList list = m_config->group(kGroupUi).readEntry("RecentSearches", QStringList());
    if (list.size() > kMaxRecentSearches)
        list = list.mid(0, kMaxRecentSearches);
    return list;
}

void SettingsManager::addRecentSearch(const QString &query)
{
    const QString trimmed = query.trimmed();
    if (trimmed.isEmpty())
        return;
    QStringList list = recentSearches();
    list.removeAll(trimmed);
    list.prepend(trimmed);
    if (list.size() > kMaxRecentSearches)
        list = list.mid(0, kMaxRecentSearches);
    m_config->group(kGroupUi).writeEntry("RecentSearches", list);
    save();
}

void SettingsManager::clearRecentSearches()
{
    m_config->group(kGroupUi).writeEntry("RecentSearches", QStringList());
    save();
}

QStringList SettingsManager::recentPaletteCommands() const
{
    QStringList list = m_config->group(kGroupUi).readEntry("RecentPaletteCommands", QStringList());
    if (list.size() > kMaxRecentSearches)
        list = list.mid(0, kMaxRecentSearches);
    return list;
}

void SettingsManager::addRecentPaletteCommand(const QString &commandId)
{
    const QString trimmed = commandId.trimmed();
    if (trimmed.isEmpty())
        return;
    QStringList list = recentPaletteCommands();
    list.removeAll(trimmed);
    list.prepend(trimmed);
    if (list.size() > kMaxRecentSearches)
        list = list.mid(0, kMaxRecentSearches);
    m_config->group(kGroupUi).writeEntry("RecentPaletteCommands", list);
    save();
}

bool SettingsManager::backupsEnabled() const
{
    return m_config->group(kGroupBackups).readEntry("Enabled", false);
}

void SettingsManager::setBackupsEnabled(bool enabled)
{
    m_config->group(kGroupBackups).writeEntry("Enabled", enabled);
    save();
}

QString SettingsManager::backupFolder() const
{
    return m_config->group(kGroupBackups).readEntry("Folder", QString());
}

void SettingsManager::setBackupFolder(const QString &folder)
{
    m_config->group(kGroupBackups).writeEntry("Folder", folder.trimmed());
    save();
}

int SettingsManager::backupKeep() const
{
    const int keep = m_config->group(kGroupBackups).readEntry("Keep", kDefaultBackupKeep);
    return (keep >= 1 && keep <= kMaxBackupKeep) ? keep : kDefaultBackupKeep;
}

void SettingsManager::setBackupKeep(int keep)
{
    m_config->group(kGroupBackups).writeEntry("Keep", qBound(1, keep, kMaxBackupKeep));
    save();
}

qint64 SettingsManager::lastBackupMs() const
{
    return m_config->group(kGroupBackups).readEntry<qint64>("LastRunMs", qint64(0));
}

void SettingsManager::setLastBackupMs(qint64 ms)
{
    m_config->group(kGroupBackups).writeEntry<qint64>("LastRunMs", ms);
    save();
}

QString SettingsManager::defaultBackupFolder()
{
    const QString documents = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if (!documents.isEmpty())
        return documents + QStringLiteral("/egoboard-backups");
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/backups");
}

QString SettingsManager::timestampStyle() const
{
    const QString v = m_config->group(kGroupUi).readEntry("TimestampStyle", QStringLiteral("relative"));
    if (v == QLatin1String("absolute"))
        return v;
    return QStringLiteral("relative");
}

void SettingsManager::setTimestampStyle(const QString &style)
{
    QString v = style;
    if (v != QLatin1String("absolute"))
        v = QStringLiteral("relative");
    m_config->group(kGroupUi).writeEntry("TimestampStyle", v);
    save();
}

bool SettingsManager::clock24h() const
{
    return m_config->group(kGroupUi).readEntry("Clock24h", true);
}

void SettingsManager::setClock24h(bool enable)
{
    m_config->group(kGroupUi).writeEntry("Clock24h", enable);
    save();
}

bool SettingsManager::rememberWindowGeometry() const
{
    return m_config->group(kGroupUi).readEntry("RememberWindowGeometry", true);
}

void SettingsManager::setRememberWindowGeometry(bool remember)
{
    m_config->group(kGroupUi).writeEntry("RememberWindowGeometry", remember);
    save();
}

bool SettingsManager::restoreLastFilter() const
{
    return m_config->group(kGroupUi).readEntry("RestoreLastFilter", false);
}

void SettingsManager::setRestoreLastFilter(bool restore)
{
    m_config->group(kGroupUi).writeEntry("RestoreLastFilter", restore);
    save();
}

bool SettingsManager::tourSeen() const
{
    return m_config->group(kGroupGeneral).readEntry("TourSeen", false);
}

void SettingsManager::setTourSeen(bool seen)
{
    m_config->group(kGroupGeneral).writeEntry("TourSeen", seen);
    save();
}

QByteArray SettingsManager::windowGeometry() const
{
    return m_config->group(kGroupUi).readEntry("WindowGeometry", QByteArray());
}

void SettingsManager::setWindowGeometry(const QByteArray &geometry)
{
    m_config->group(kGroupUi).writeEntry("WindowGeometry", geometry);
    save();
}

QByteArray SettingsManager::splitterState() const
{
    return m_config->group(kGroupUi).readEntry("SplitterState", QByteArray());
}

void SettingsManager::setSplitterState(const QByteArray &state)
{
    m_config->group(kGroupUi).writeEntry("SplitterState", state);
    save();
}

QByteArray SettingsManager::splitterStateForMode(int mode) const
{
    if (mode == 0)
        return splitterState();
    return m_config->group(kGroupUi).readEntry(
        QStringLiteral("SplitterStateMode%1").arg(mode), QByteArray());
}

void SettingsManager::setSplitterStateForMode(int mode, const QByteArray &state)
{
    if (mode == 0) {
        setSplitterState(state);
        return;
    }
    m_config->group(kGroupUi).writeEntry(
        QStringLiteral("SplitterStateMode%1").arg(mode), state);
    save();
}

QString SettingsManager::lastFilter() const
{
    return m_config->group(kGroupUi).readEntry("LastFilter", QString());
}

void SettingsManager::setLastFilter(const QString &filterJson)
{
    m_config->group(kGroupUi).writeEntry("LastFilter", filterJson);
    save();
}

bool SettingsManager::encryptionEnabled() const
{
    return m_config->group(kGroupHistory).readEntry("EncryptionEnabled", false);
}

void SettingsManager::setEncryptionEnabled(bool enabled)
{
    m_config->group(kGroupHistory).writeEntry("EncryptionEnabled", enabled);
    save();
}

void SettingsManager::resetPageToDefaults(SettingsPage page)
{
    m_suppressChanged = true;
    switch (page) {
    case SettingsPage::General:
        setStartVisible(false);
        setHideOnFocusOut(false);
        setAutostartEnabled(false);
        setAutostartCommand(QString());
        setRememberWindowGeometry(true);
        setRestoreLastFilter(false);
        setTrayMode(QStringLiteral("auto"));
        setTrayPrimaryClick(TrayClick::ShowWindow);
        setTraySecondaryClick(TrayClick::QuickPaste);
        setTrayWheelCycles(true);
        setNotificationsEnabled(true);
        setCaptureSoundEnabled(true);
        setCaptureNotificationEnabled(true);
        setCloseAfterPaste(true);
        setBumpOnPaste(true);
        setPasteAsPlainText(false);
        setPortalPasteEnabled(false);
        break;
    case SettingsPage::Appearance:
        // P9-29: the appearance knobs have their own page, so they reset with
        // it and no longer ride along with General.
        setTheme(QStringLiteral("system"));
        setIconTheme(QStringLiteral("system"));
        setFontPointDelta(0);
        setTextColor(QString());
        setDimTextColor(QString());
        setAccentColor(QString());
        setCornerRadius(kDefaultCornerRadius);
        setWindowOpacityPercent(kMaxWindowOpacityPercent);
        setListDensity(QStringLiteral("comfortable"));
        setRowStyle(QString::fromLatin1(kRowStyleDouble));
        setTimestampStyle(QStringLiteral("relative"));
        setClock24h(true);
        setToolbarIconOnly(false);
        setReduceMotion(false);
        setGroupByDay(false);
        setShowEntryIndex(false);
        setShowUseCountBadge(false);
        setShowSourceApp(true);
        setShowPayloadSize(true);
        setAlternateRowColors(false);
        setPreviewMonospace(false);
        setPrivacyBlur(false);
        setTimelineEnabled(true);
        setQuickPasteTwoLine(false);
        break;
    case SettingsPage::Capture:
        setMonitorPrimarySelection(false);
        setCaptureText(true);
        setCaptureRichText(true);
        setCaptureImages(true);
        setCaptureFiles(true);
        setPauseOnLock(true);
        setDebounceMs(kDefaultDebounceMs);
        setMaxItemBytes(kDefaultMaxItemBytes);
        setMaxImageBytes(kDefaultMaxImageBytes);
        setQuickPasteCount(kDefaultQuickPasteCount);
        setIgnoredSourceApps(QStringList());
        break;
    case SettingsPage::Privacy:
        // Encryption stays untouched: flipping it needs the confirm + rekey
        // flow in SettingsDialog::applyEncryptionSetting().
        setSensitiveMode(kDefaultSensitiveMode);
        setRedactKinds(QStringList());
        setCustomSensitivePatterns(QStringList());
        break;
    case SettingsPage::History:
        setMaxEntries(0);
        setDiskCapBytes(kDefaultDiskCapBytes);
        setExpireRules(QList<ExpireRule>());
        break;
    case SettingsPage::SearchPreview:
        setPreviewCodeHighlight(true);
        setPreviewLinkify(true);
        setPreviewColorSwatches(true);
        setPreviewPlainTextOnly(true);
        setOcrEnabled(true);
        setOcrLanguage(QStringLiteral("eng"));
        setOcrMaxChars(kDefaultOcrMaxChars);
        break;
    case SettingsPage::Automation:
        // Snippet/script contents are user data: only the visibility toggles
        // (hidden transforms, disabled scripts) reset.
        setDisabledScripts(QStringList());
        setHiddenTransforms(QStringList());
        break;
    case SettingsPage::Storage:
        setBackupsEnabled(false);
        setBackupFolder(QString());
        setBackupKeep(kDefaultBackupKeep);
        break;
    }
    m_suppressChanged = false;
    save(); // sync + the single changed() for the whole page
}

QString SettingsManager::profileGroupPrefix()
{
    return QStringLiteral("Profile ");
}

QString SettingsManager::normalizeProfileName(const QString &name)
{
    return name.trimmed();
}

bool SettingsManager::isValidProfileName(const QString &name)
{
    const QString normalized = normalizeProfileName(name);
    if (normalized.isEmpty() || normalized.size() > 40)
        return false;
    for (const QChar character : normalized) {
        if (character == QLatin1Char('/') || character == QLatin1Char('\\')
            || character == QLatin1Char('[') || character == QLatin1Char(']'))
            return false;
        if (!character.isPrint())
            return false;
    }
    return true;
}

QStringList SettingsManager::profileNames() const
{
    QStringList names;
    const QString prefix = profileGroupPrefix();
    for (const QString &group : m_config->groupList()) {
        if (group.startsWith(prefix))
            names.append(group.mid(prefix.size()));
    }
    std::sort(names.begin(), names.end(),
              [](const QString &a, const QString &b) {
                  return a.compare(b, Qt::CaseInsensitive) < 0;
              });
    return names;
}

bool SettingsManager::hasProfile(const QString &name) const
{
    const QString normalized = normalizeProfileName(name);
    if (normalized.isEmpty())
        return false;
    return m_config->hasGroup(profileGroupPrefix() + normalized);
}

QString SettingsManager::activeProfile() const
{
    const QString stored =
        m_config->group(kGroupGeneral).readEntry("ActiveProfile", QString());
    return normalizeProfileName(stored);
}

bool SettingsManager::saveProfile(const QString &name, QString *error)
{
    const QString normalized = normalizeProfileName(name);
    if (!isValidProfileName(normalized)) {
        if (error)
            *error = tr("Profile names use 1–40 printable characters without / \\ [ ].");
        return false;
    }
    const QJsonObject snapshot = exportToJson();
    KConfigGroup profile = m_config->group(profileGroupPrefix() + normalized);
    profile.writeEntry("Snapshot",
                       QString::fromUtf8(QJsonDocument(snapshot).toJson(QJsonDocument::Compact)));
    profile.writeEntry<qint64>("SavedMs", QDateTime::currentMSecsSinceEpoch());
    m_config->group(kGroupGeneral).writeEntry("ActiveProfile", normalized);
    m_config->sync();
    return true;
}

bool SettingsManager::applyProfile(const QString &name, QString *error)
{
    const QString normalized = normalizeProfileName(name);
    QString stored = normalized;
    if (!hasProfile(stored)) {
        // Palette completion is case-insensitive: resolve that way too.
        bool resolved = false;
        for (const QString &candidate : profileNames()) {
            if (candidate.compare(normalized, Qt::CaseInsensitive) == 0) {
                stored = candidate;
                resolved = true;
                break;
            }
        }
        if (!resolved) {
            if (error)
                *error = tr("Unknown profile “%1”.").arg(normalized);
            return false;
        }
    }
    const QString snapshotText =
        m_config->group(profileGroupPrefix() + stored).readEntry("Snapshot", QString());
    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(snapshotText.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        if (error)
            *error = tr("Profile “%1” is damaged and cannot be applied.").arg(stored);
        return false;
    }
    QString importError;
    if (!importFromJson(document.object(), &importError)) {
        if (error)
            *error = importError;
        return false;
    }
    // importFromJson already emitted the single changed(); record the active
    // profile without a second emission.
    m_suppressChanged = true;
    m_config->group(kGroupGeneral).writeEntry("ActiveProfile", stored);
    m_config->sync();
    m_suppressChanged = false;
    return true;
}

bool SettingsManager::deleteProfile(const QString &name, QString *error)
{
    const QString normalized = normalizeProfileName(name);
    if (!hasProfile(normalized)) {
        if (error)
            *error = tr("Unknown profile “%1”.").arg(normalized);
        return false;
    }
    m_config->deleteGroup(profileGroupPrefix() + normalized);
    if (activeProfile() == normalized)
        m_config->group(kGroupGeneral).writeEntry("ActiveProfile", QString());
    m_config->sync();
    return true;
}

void SettingsManager::save()
{
    m_config->sync();
    lockDownConfigFile(m_config);
    if (!m_suppressChanged)
        emit changed();
}

QString SettingsManager::defaultDatabasePath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/history.db");
}

QString SettingsManager::autostartDesktopFilePath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
        + QStringLiteral("/autostart/org.egoboard.Egoboard.desktop");
}

QString SettingsManager::settingsFormatTag()
{
    return QStringLiteral("egoboard-settings");
}

int SettingsManager::settingsFormatVersion()
{
    return 1;
}

namespace {
QJsonArray stringListToJson(const QStringList &list)
{
    QJsonArray array;
    for (const QString &item : list)
        array.append(item);
    return array;
}

QStringList stringListFromJson(const QJsonValue &value)
{
    QStringList list;
    if (!value.isArray())
        return list;
    for (const QJsonValue &item : value.toArray()) {
        const QString text = item.toString().trimmed();
        if (!text.isEmpty())
            list.append(text);
    }
    return list;
}
} // namespace

QJsonObject SettingsManager::exportToJson() const
{
    QJsonObject root;
    root.insert(QStringLiteral("format"), settingsFormatTag());
    root.insert(QStringLiteral("version"), settingsFormatVersion());
    // Capture
    root.insert(QStringLiteral("captureText"), captureText());
    root.insert(QStringLiteral("captureRichText"), captureRichText());
    root.insert(QStringLiteral("captureImages"), captureImages());
    root.insert(QStringLiteral("captureFiles"), captureFiles());
    root.insert(QStringLiteral("pauseOnLock"), pauseOnLock());
    root.insert(QStringLiteral("trayPrimaryClick"), int(trayPrimaryClick()));
    root.insert(QStringLiteral("traySecondaryClick"), int(traySecondaryClick()));
    root.insert(QStringLiteral("trayWheelCycles"), trayWheelCycles());
    // General
    root.insert(QStringLiteral("startVisible"), startVisible());
    root.insert(QStringLiteral("hideOnFocusOut"), hideOnFocusOut());
    root.insert(QStringLiteral("monitorPrimarySelection"), monitorPrimarySelection());
    root.insert(QStringLiteral("quickPasteCount"), quickPasteCount());
    root.insert(QStringLiteral("quickPasteTwoLine"), quickPasteTwoLine());
    {
        QJsonObject positions;
        const KConfigGroup ui = m_config->group(kGroupUi);
        const QString prefix = QStringLiteral("QuickPastePos_");
        for (const QString &key : ui.keyList()) {
            if (!key.startsWith(prefix))
                continue;
            const QString screen = key.mid(prefix.size());
            if (screen.isEmpty())
                continue;
            const QPoint pos = quickPastePos(screen);
            QJsonArray point;
            point.append(pos.x());
            point.append(pos.y());
            positions.insert(screen, point);
        }
        root.insert(QStringLiteral("quickPastePositions"), positions);
    }
    root.insert(QStringLiteral("autostartEnabled"), autostartEnabled());
    root.insert(QStringLiteral("autostartCommand"), autostartCommand());
    // History / privacy
    root.insert(QStringLiteral("debounceMs"), debounceMs());
    root.insert(QStringLiteral("sensitiveMode"), int(sensitiveMode()));
    root.insert(QStringLiteral("redactKinds"), stringListToJson(redactKinds()));
    root.insert(QStringLiteral("expireRules"), stringListToJson(encodeRules(expireRules())));
    root.insert(QStringLiteral("maxItemBytes"), double(maxItemBytes()));
    root.insert(QStringLiteral("maxImageBytes"), double(maxImageBytes()));
    root.insert(QStringLiteral("diskCapBytes"), double(diskCapBytes()));
    root.insert(QStringLiteral("maxEntries"), maxEntries());
    root.insert(QStringLiteral("ignoredSourceApps"), stringListToJson(ignoredSourceApps()));
    root.insert(QStringLiteral("customSensitivePatterns"),
                stringListToJson(customSensitivePatterns()));
    root.insert(QStringLiteral("encryptionEnabled"), encryptionEnabled());
    // OCR
    root.insert(QStringLiteral("ocrEnabled"), ocrEnabled());
    root.insert(QStringLiteral("ocrLanguage"), ocrLanguage());
    root.insert(QStringLiteral("ocrMaxChars"), ocrMaxChars());
    // Preview
    root.insert(QStringLiteral("previewCodeHighlight"), previewCodeHighlight());
    root.insert(QStringLiteral("previewLinkify"), previewLinkify());
    root.insert(QStringLiteral("previewColorSwatches"), previewColorSwatches());
    root.insert(QStringLiteral("previewPlainTextOnly"), previewPlainTextOnly());
    // Automation
    root.insert(QStringLiteral("disabledScripts"), stringListToJson(disabledScripts()));
    root.insert(QStringLiteral("hiddenTransforms"), stringListToJson(hiddenTransforms()));
    // UI
    root.insert(QStringLiteral("trayMode"), trayMode());
    root.insert(QStringLiteral("notificationsEnabled"), notificationsEnabled());
    root.insert(QStringLiteral("captureSoundEnabled"), captureSoundEnabled());
    root.insert(QStringLiteral("captureNotificationEnabled"), captureNotificationEnabled());
    root.insert(QStringLiteral("theme"), theme());
    root.insert(QStringLiteral("iconTheme"), iconTheme());
    root.insert(QStringLiteral("fontPointDelta"), fontPointDelta());
    root.insert(QStringLiteral("textColor"), textColor());
    root.insert(QStringLiteral("dimTextColor"), dimTextColor());
    root.insert(QStringLiteral("accentColor"), accentColor());
    root.insert(QStringLiteral("cornerRadius"), cornerRadius());
    root.insert(QStringLiteral("windowOpacityPercent"), windowOpacityPercent());
    root.insert(QStringLiteral("toolbarIconOnly"), toolbarIconOnly());
    root.insert(QStringLiteral("reduceMotion"), reduceMotion());
    root.insert(QStringLiteral("timelineEnabled"), timelineEnabled());
    root.insert(QStringLiteral("groupByDay"), groupByDay());
    root.insert(QStringLiteral("showEntryIndex"), showEntryIndex());
    root.insert(QStringLiteral("showUseCountBadge"), showUseCountBadge());
    root.insert(QStringLiteral("showSourceApp"), showSourceApp());
    root.insert(QStringLiteral("showPayloadSize"), showPayloadSize());
    root.insert(QStringLiteral("alternateRowColors"), alternateRowColors());
    root.insert(QStringLiteral("previewMonospace"), previewMonospace());
    root.insert(QStringLiteral("privacyBlur"), privacyBlur());
    root.insert(QStringLiteral("closeAfterPaste"), closeAfterPaste());
    root.insert(QStringLiteral("bumpOnPaste"), bumpOnPaste());
    root.insert(QStringLiteral("pasteAsPlainText"), pasteAsPlainText());
    root.insert(QStringLiteral("portalPasteEnabled"), portalPasteEnabled());
    root.insert(QStringLiteral("listDensity"), listDensity());
    root.insert(QStringLiteral("rowStyle"), rowStyle());
    root.insert(QStringLiteral("sortMode"), sortMode());
    root.insert(QStringLiteral("searchScope"), searchScope());
    root.insert(QStringLiteral("recentSearches"), stringListToJson(recentSearches()));
    root.insert(QStringLiteral("recentPaletteCommands"), stringListToJson(recentPaletteCommands()));
    root.insert(QStringLiteral("timestampStyle"), timestampStyle());
    root.insert(QStringLiteral("clock24h"), clock24h());
    root.insert(QStringLiteral("rememberWindowGeometry"), rememberWindowGeometry());
    root.insert(QStringLiteral("restoreLastFilter"), restoreLastFilter());
    root.insert(QStringLiteral("windowGeometryB64"),
                QString::fromLatin1(windowGeometry().toBase64()));
    root.insert(QStringLiteral("splitterStateB64"),
                QString::fromLatin1(splitterState().toBase64()));
    {
        QJsonObject modes;
        for (int mode = 0; mode < 3; ++mode)
            modes.insert(QString::number(mode), QString::fromLatin1(
                                                    splitterStateForMode(mode).toBase64()));
        root.insert(QStringLiteral("splitterStateForModeB64"), modes);
    }
    root.insert(QStringLiteral("lastFilter"), lastFilter());
    // Backups (schedule state excluded: lastBackupMs stays local)
    root.insert(QStringLiteral("backupsEnabled"), backupsEnabled());
    root.insert(QStringLiteral("backupFolder"), backupFolder());
    root.insert(QStringLiteral("backupKeep"), backupKeep());
    return root;
}

bool SettingsManager::validateSettingsImport(const QJsonObject &root, QString *error)
{
    if (root.value(QStringLiteral("format")).toString() != settingsFormatTag()) {
        if (error)
            *error = tr("Not an Egoboard settings file.");
        return false;
    }
    if (root.value(QStringLiteral("version")).toInt() > settingsFormatVersion()) {
        if (error)
            *error = tr("Settings file version %1 is newer than supported.")
                         .arg(root.value(QStringLiteral("version")).toInt());
        return false;
    }
    return true;
}

bool SettingsManager::importFromJson(const QJsonObject &root, QString *error)
{
    if (!validateSettingsImport(root, error))
        return false;
    const auto has = [&root](const char *key) {
        return root.contains(QLatin1String(key));
    };
    const auto getBool = [&root](const char *key) {
        return root.value(QLatin1String(key)).toBool();
    };
    const auto getInt = [&root](const char *key) {
        return root.value(QLatin1String(key)).toInt();
    };
    const auto getLong = [&root](const char *key) -> qint64 {
        const double value = root.value(QLatin1String(key)).toDouble();
        if (!std::isfinite(value))
            return 0;
        // Converting an out-of-range double to qint64 is undefined behaviour;
        // all byte-count settings clamp far below this bound anyway.
        constexpr double kLimit = 9.0e15;
        if (value >= kLimit)
            return qint64(kLimit);
        if (value <= -kLimit)
            return qint64(-kLimit);
        return qint64(value);
    };
    const auto getString = [&root](const char *key) {
        return root.value(QLatin1String(key)).toString();
    };
    m_suppressChanged = true;
    // Capture
    if (has("captureText"))
        setCaptureText(getBool("captureText"));
    if (has("captureRichText"))
        setCaptureRichText(getBool("captureRichText"));
    if (has("captureImages"))
        setCaptureImages(getBool("captureImages"));
    if (has("captureFiles"))
        setCaptureFiles(getBool("captureFiles"));
    if (has("pauseOnLock"))
        setPauseOnLock(getBool("pauseOnLock"));
    if (has("trayPrimaryClick"))
        setTrayPrimaryClick(static_cast<TrayClick>(getInt("trayPrimaryClick")));
    if (has("traySecondaryClick"))
        setTraySecondaryClick(static_cast<TrayClick>(getInt("traySecondaryClick")));
    if (has("trayWheelCycles"))
        setTrayWheelCycles(getBool("trayWheelCycles"));
    // General
    if (has("startVisible"))
        setStartVisible(getBool("startVisible"));
    if (has("hideOnFocusOut"))
        setHideOnFocusOut(getBool("hideOnFocusOut"));
    if (has("monitorPrimarySelection"))
        setMonitorPrimarySelection(getBool("monitorPrimarySelection"));
    if (has("quickPasteCount"))
        setQuickPasteCount(getInt("quickPasteCount"));
    if (has("quickPasteTwoLine"))
        setQuickPasteTwoLine(getBool("quickPasteTwoLine"));
    if (root.value(QStringLiteral("quickPastePositions")).isObject()) {
        KConfigGroup ui = m_config->group(kGroupUi);
        const QString prefix = QStringLiteral("QuickPastePos_");
        for (const QString &key : ui.keyList()) {
            if (key.startsWith(prefix))
                ui.deleteEntry(key);
        }
        const QJsonObject positions = root.value(QStringLiteral("quickPastePositions")).toObject();
        constexpr int kMaxPositions = 32;
        constexpr int kMaxScreenChars = 128;
        int imported = 0;
        for (auto it = positions.constBegin();
             it != positions.constEnd() && imported < kMaxPositions; ++it) {
            const QJsonArray point = it.value().toArray();
            if (it.key().isEmpty() || it.key().size() > kMaxScreenChars
                || point.size() != 2)
                continue;
            setQuickPastePos(it.key(), QPoint(point.at(0).toInt(), point.at(1).toInt()));
            ++imported;
        }
    }
    // Autostart is login-time code execution. When an imported/restored command
    // is present it must pass the local trust check; an untrusted command fails
    // closed for the whole autostart pair, so a crafted file can neither install
    // its own Exec= path nor silently flip the toggle around the running-binary
    // fallback. A missing command key leaves the enabled flag untouched.
    const bool autostartCommandPresent = has("autostartCommand");
    const QString importedAutostartCommand =
        autostartCommandPresent ? getString("autostartCommand") : QString();
    const bool autostartCommandTrusted =
        !autostartCommandPresent || importedAutostartCommand.isEmpty()
        || isImportableAutostartCommand(importedAutostartCommand);
    if (autostartCommandTrusted) {
        if (has("autostartEnabled"))
            setAutostartEnabled(getBool("autostartEnabled"));
        if (autostartCommandPresent)
            setAutostartCommand(importedAutostartCommand);
    }
    // History / privacy
    if (has("debounceMs"))
        setDebounceMs(getInt("debounceMs"));
    if (has("sensitiveMode"))
        setSensitiveMode(static_cast<SensitiveMode>(getInt("sensitiveMode")));
    if (has("redactKinds"))
        setRedactKinds(stringListFromJson(root.value(QStringLiteral("redactKinds"))));
    if (has("expireRules"))
        setExpireRules(decodeRules(stringListFromJson(root.value(QStringLiteral("expireRules")))));
    if (has("maxItemBytes"))
        setMaxItemBytes(getLong("maxItemBytes"));
    if (has("maxImageBytes"))
        setMaxImageBytes(getLong("maxImageBytes"));
    if (has("diskCapBytes"))
        setDiskCapBytes(getLong("diskCapBytes"));
    if (has("maxEntries"))
        setMaxEntries(getInt("maxEntries"));
    if (has("ignoredSourceApps"))
        setIgnoredSourceApps(stringListFromJson(root.value(QStringLiteral("ignoredSourceApps"))));
    if (has("customSensitivePatterns"))
        setCustomSensitivePatterns(
            stringListFromJson(root.value(QStringLiteral("customSensitivePatterns"))));
    if (has("encryptionEnabled"))
        setEncryptionEnabled(getBool("encryptionEnabled"));
    // OCR
    if (has("ocrEnabled"))
        setOcrEnabled(getBool("ocrEnabled"));
    if (has("ocrLanguage"))
        setOcrLanguage(getString("ocrLanguage"));
    if (has("ocrMaxChars"))
        setOcrMaxChars(getInt("ocrMaxChars"));
    // Preview
    if (has("previewCodeHighlight"))
        setPreviewCodeHighlight(getBool("previewCodeHighlight"));
    if (has("previewLinkify"))
        setPreviewLinkify(getBool("previewLinkify"));
    if (has("previewColorSwatches"))
        setPreviewColorSwatches(getBool("previewColorSwatches"));
    // Automation
    if (has("disabledScripts"))
        setDisabledScripts(stringListFromJson(root.value(QStringLiteral("disabledScripts"))));
    if (has("hiddenTransforms"))
        setHiddenTransforms(stringListFromJson(root.value(QStringLiteral("hiddenTransforms"))));
    // UI
    if (has("trayMode"))
        setTrayMode(getString("trayMode"));
    if (has("notificationsEnabled"))
        setNotificationsEnabled(getBool("notificationsEnabled"));
    if (has("captureSoundEnabled"))
        setCaptureSoundEnabled(getBool("captureSoundEnabled"));
    if (has("captureNotificationEnabled"))
        setCaptureNotificationEnabled(getBool("captureNotificationEnabled"));
    if (has("theme"))
        setTheme(getString("theme"));
    if (has("iconTheme"))
        setIconTheme(getString("iconTheme"));
    if (has("fontPointDelta"))
        setFontPointDelta(getInt("fontPointDelta"));
    if (has("textColor"))
        setTextColor(getString("textColor"));
    if (has("dimTextColor"))
        setDimTextColor(getString("dimTextColor"));
    if (has("accentColor"))
        setAccentColor(getString("accentColor"));
    if (has("cornerRadius"))
        setCornerRadius(getInt("cornerRadius"));
    if (has("windowOpacityPercent"))
        setWindowOpacityPercent(getInt("windowOpacityPercent"));
    if (has("toolbarIconOnly"))
        setToolbarIconOnly(getBool("toolbarIconOnly"));
    if (has("reduceMotion"))
        setReduceMotion(getBool("reduceMotion"));
    if (has("timelineEnabled"))
        setTimelineEnabled(getBool("timelineEnabled"));
    if (has("groupByDay"))
        setGroupByDay(getBool("groupByDay"));
    if (has("showEntryIndex"))
        setShowEntryIndex(getBool("showEntryIndex"));
    if (has("showUseCountBadge"))
        setShowUseCountBadge(getBool("showUseCountBadge"));
    if (has("showSourceApp"))
        setShowSourceApp(getBool("showSourceApp"));
    if (has("showPayloadSize"))
        setShowPayloadSize(getBool("showPayloadSize"));
    if (has("alternateRowColors"))
        setAlternateRowColors(getBool("alternateRowColors"));
    if (has("previewMonospace"))
        setPreviewMonospace(getBool("previewMonospace"));
    if (has("privacyBlur"))
        setPrivacyBlur(getBool("privacyBlur"));
    if (has("previewPlainTextOnly"))
        setPreviewPlainTextOnly(getBool("previewPlainTextOnly"));
    if (has("closeAfterPaste"))
        setCloseAfterPaste(getBool("closeAfterPaste"));
    if (has("bumpOnPaste"))
        setBumpOnPaste(getBool("bumpOnPaste"));
    if (has("pasteAsPlainText"))
        setPasteAsPlainText(getBool("pasteAsPlainText"));
    if (has("portalPasteEnabled"))
        setPortalPasteEnabled(getBool("portalPasteEnabled"));
    if (has("listDensity"))
        setListDensity(getString("listDensity"));
    if (has("rowStyle"))
        setRowStyle(getString("rowStyle"));
    if (has("sortMode"))
        setSortMode(getInt("sortMode"));
    if (has("searchScope"))
        setSearchScope(getInt("searchScope"));
    if (has("recentSearches")) {
        clearRecentSearches();
        const QStringList recents = stringListFromJson(root.value(QStringLiteral("recentSearches")));
        for (int i = recents.size() - 1; i >= 0; --i)
            addRecentSearch(recents.at(i)); // prepends: reversed to keep file order
    }
    if (has("recentPaletteCommands")) {
        KConfigGroup ui = m_config->group(kGroupUi);
        QStringList commands = stringListFromJson(
            root.value(QStringLiteral("recentPaletteCommands")));
        if (commands.size() > kMaxRecentSearches)
            commands = commands.mid(0, kMaxRecentSearches);
        ui.writeEntry("RecentPaletteCommands", commands);
    }
    if (has("timestampStyle"))
        setTimestampStyle(getString("timestampStyle"));
    if (has("clock24h"))
        setClock24h(getBool("clock24h"));
    if (has("rememberWindowGeometry"))
        setRememberWindowGeometry(getBool("rememberWindowGeometry"));
    if (has("restoreLastFilter"))
        setRestoreLastFilter(getBool("restoreLastFilter"));
    if (has("windowGeometryB64"))
        setWindowGeometry(QByteArray::fromBase64(getString("windowGeometryB64").toLatin1()));
    if (has("splitterStateB64"))
        setSplitterState(QByteArray::fromBase64(getString("splitterStateB64").toLatin1()));
    if (root.value(QStringLiteral("splitterStateForModeB64")).isObject()) {
        const QJsonObject modes = root.value(QStringLiteral("splitterStateForModeB64")).toObject();
        for (int mode = 0; mode < 3; ++mode) {
            const QString key = QString::number(mode);
            if (modes.contains(key))
                setSplitterStateForMode(
                    mode, QByteArray::fromBase64(modes.value(key).toString().toLatin1()));
        }
    }
    if (has("lastFilter"))
        setLastFilter(getString("lastFilter"));
    // Backups (lastBackupMs stays local by design)
    if (has("backupsEnabled"))
        setBackupsEnabled(getBool("backupsEnabled"));
    if (has("backupFolder"))
        setBackupFolder(getString("backupFolder"));
    if (has("backupKeep"))
        setBackupKeep(getInt("backupKeep"));
    m_suppressChanged = false;
    save(); // sync + the single changed() for the whole import
    return true;
}
