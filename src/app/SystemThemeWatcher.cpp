#include "SystemThemeWatcher.h"

#include "ColorSchemeIndex.h"

#include <KSharedConfig>

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QStandardPaths>
#include <QTimer>

#include <QDebug>

namespace {
constexpr int kCoalesceMs = 200; // KConfig writes key by key; wait for the batch
// ~1 changed() per second: the signal is unauthenticated (any same-UID writer
// can churn kdeglobals), so the re-apply path must not be drivable in a loop.
constexpr int kRateLimitMs = 1000;
// Bound for the fingerprint read; the file size is hashed alongside so
// changes beyond the bound still change the fingerprint.
// Only this many leading bytes are hashed (plus the size). Keeps the poll
// cheap on large configs. Known limit: a change past the window is invisible
// to this fingerprint; the KConfig channel still reports keyed edits.
constexpr qint64 kFingerprintMaxBytes = 256 * 1024;
constexpr QLatin1String kConfigFileName("kdeglobals");
constexpr QLatin1String kGeneralGroup("General");
constexpr QLatin1String kIconsGroup("Icons");
constexpr QLatin1String kColorSchemeKey("ColorScheme");
constexpr QLatin1String kIconsThemeKey("Theme");

QString configFilePath()
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation))
        .filePath(kConfigFileName);
}
} // namespace

SystemThemeWatcher::SystemThemeWatcher(QObject *parent)
    : QObject(parent)
    , m_configWatcher(KConfigWatcher::create(KSharedConfig::openConfig(kConfigFileName)))
    , m_lastFingerprint(fingerprintOf(configFilePath()))
{
    // Channel 1: KDE's own notification, sent when another client writes
    // kdeglobals with the Notify flag (System Settings does).
    connect(m_configWatcher.data(), &KConfigWatcher::configChanged, this,
            [this](const KConfigGroup &group, const QByteArrayList &keys) {
                if (touchesTheme(group.name(), keys))
                    triggerChecked();
            });

    // Channel 2: the file itself, for writers that never touch D-Bus.
    m_fileWatcher = new QFileSystemWatcher(this);
    m_coalesce = new QTimer(this);
    m_coalesce->setSingleShot(true);
    m_coalesce->setInterval(kCoalesceMs);
    connect(m_coalesce, &QTimer::timeout, this, &SystemThemeWatcher::onFileActivity);
    connect(m_fileWatcher, &QFileSystemWatcher::fileChanged, this,
            [this](const QString &) { m_coalesce->start(); });
    connect(m_fileWatcher, &QFileSystemWatcher::directoryChanged, this,
            [this](const QString &) { m_coalesce->start(); });
    // Rate limit shared by both channels; bursts coalesce into one trailing
    // emit so a real change inside the window is never lost.
    m_rateLimit = new QTimer(this);
    m_rateLimit->setSingleShot(true);
    m_rateLimit->setInterval(kRateLimitMs);
    connect(m_rateLimit, &QTimer::timeout, this, [this] {
        if (!m_pendingEmit)
            return;
        m_pendingEmit = false;
        emit changed();
        m_rateLimit->start();
    });
    armFileWatch();
}

bool SystemThemeWatcher::touchesTheme(const QString &group, const QByteArrayList &keys)
{
    const auto namesKey = [&keys](const QByteArray &key) {
        return keys.isEmpty() || keys.contains(key);
    };
    if (group == kGeneralGroup && namesKey(QByteArrayLiteral("ColorScheme")))
        return true;
    return group == kIconsGroup && namesKey(QByteArrayLiteral("Theme"));
}

QString SystemThemeWatcher::fingerprintOf(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString(); // absent/unreadable is its own state
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(QByteArray::number(file.size()));
    hash.addData(file.read(kFingerprintMaxBytes));
    return QString::fromLatin1(hash.result().toHex());
}

bool SystemThemeWatcher::activeThemeIdsValid()
{
    // Re-read: the trigger usually comes from an external writer, so the
    // shared KConfig instance must be reparsed before its values are trusted.
    KSharedConfig::Ptr config = KSharedConfig::openConfig(kConfigFileName);
    config->reparseConfiguration();
    const auto plain = [](const QString &id) {
        return id.isEmpty()
            || (!id.contains(QLatin1Char('/')) && !id.contains(QLatin1Char('\\'))
                && !id.startsWith(QLatin1Char('.')));
    };
    const QString scheme = config->group(kGeneralGroup).readEntry(kColorSchemeKey, QString());
    const QString iconTheme = config->group(kIconsGroup).readEntry(kIconsThemeKey, QString());
    return plain(scheme) && plain(iconTheme);
}

void SystemThemeWatcher::triggerChecked()
{
    if (!activeThemeIdsValid()) {
        qWarning("egoboard: kdeglobals carries an invalid theme id; not re-applying");
        return;
    }
    // Token bucket (~1/s): a churning writer must not drive the re-apply
    // path in a tight loop; bursts coalesce into one trailing emit.
    if (m_rateLimit->isActive()) {
        m_pendingEmit = true;
        return;
    }
    emit changed();
    m_rateLimit->start();
}

void SystemThemeWatcher::armFileWatch()
{
    const QString path = configFilePath();
    if (!m_fileWatcher->files().contains(path) && QFileInfo::exists(path))
        m_fileWatcher->addPath(path);
    // The directory keeps being watched across the atomic replace KConfig does.
    const QString directory = QFileInfo(path).absolutePath();
    if (QDir(directory).exists() && !m_fileWatcher->directories().contains(directory))
        m_fileWatcher->addPath(directory);
}

void SystemThemeWatcher::onFileActivity()
{
    const QString path = configFilePath();
    const QString fingerprint = fingerprintOf(path);
    armFileWatch(); // a replace drops the file watch; re-arm it for next time

    // The directory watch fires for every sibling file in ~/.config, so make
    // sure kdeglobals itself moved before waking the app up.
    if (fingerprint == m_lastFingerprint)
        return;
    m_lastFingerprint = fingerprint;
    triggerChecked();
}
