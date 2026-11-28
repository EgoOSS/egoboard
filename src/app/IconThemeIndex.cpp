#include "IconThemeIndex.h"

#include "ThemeFileAccess.h"

#include <KConfigGroup>
#include <KSharedConfig>

#include <QDir>
#include <QFileInfo>
#include <QIcon>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>

namespace {
constexpr QLatin1String kSystemId("system");
constexpr QLatin1String kIconDirName("icons");
constexpr QLatin1String kIndexFileName("index.theme");
constexpr QLatin1String kPlasmaDefaultId("breeze");
constexpr QLatin1String kFreedesktopFallbackId("hicolor");

// Ids name a directory under the icon roots, so anything path-like is
// refused: the id arrives from the config file and must never escape them.
bool isPlainIconId(const QString &id)
{
    return !id.isEmpty() && !id.contains(QLatin1Char('/'))
        && !id.contains(QLatin1Char('\\')) && !id.startsWith(QLatin1Char('.'));
}

// One key from the icon theme metadata inside a theme's index.theme.
// Verified single-open parse (security hardening — theme TOCTOU): the
// existence/canonical checks and the parse see the same open file (fd +
// fstat + canonical-prefix re-check), never a re-resolved path.
QString themeEntry(const QString &directory, const QString &key, const QString &fallback)
{
    const ThemeFileAccess::VerifiedConfig config = ThemeFileAccess::openVerifiedConfig(
        QDir(directory).absoluteFilePath(kIndexFileName), directory);
    if (!config)
        return fallback;
    return config.config->group(QStringLiteral("Icon Theme")).readEntry(key, fallback);
}

// An icon theme must declare icon directories. Cursor themes ship an
// index.theme as well, but only a cursors entry, so they are skipped.
bool isIconTheme(const QString &directory)
{
    const QFileInfo dirInfo(directory);
    if (dirInfo.isSymLink())
        return false; // theme dirs must not escape via symlink
    const QString indexPath = QDir(directory).absoluteFilePath(kIndexFileName);
    const QFileInfo indexInfo(indexPath);
    if (indexInfo.isSymLink() || !QFileInfo::exists(indexPath))
        return false;
    // Canonical prefix check: the index must resolve inside the theme dir.
    const QString canonDir = dirInfo.canonicalFilePath();
    const QString canonIndex = indexInfo.canonicalFilePath();
    if (!canonDir.isEmpty() && !canonIndex.isEmpty()
        && !canonIndex.startsWith(canonDir + QLatin1Char('/')))
        return false;
    return !themeEntry(directory, QStringLiteral("Directories"), QString()).isEmpty();
}

// Directory of the first installed theme with this id, empty when there is none.
QString themeDirectory(const QString &id)
{
    if (!isPlainIconId(id))
        return QString(); // ids come from the config file and name a directory

    const QStringList roots = IconThemeIndex::iconDirectories();
    for (const QString &root : roots) {
        const QString path = QDir(root).filePath(id);
        if (isIconTheme(path))
            return path;
    }
    return QString();
}
} // namespace

QStringList IconThemeIndex::iconDirectories()
{
    QStringList directories;

    // Qt's own list first, so themes installed where the platform theme points
    // Qt keep their precedence. Resource paths (":/icons") hold no theme dirs.
    const auto append = [&directories](const QString &directory) {
        if (!directory.isEmpty() && !directory.startsWith(QLatin1Char(':'))
            && !directories.contains(directory)) {
            directories.append(directory);
        }
    };
    const QStringList qtPaths = QIcon::themeSearchPaths();
    for (const QString &path : qtPaths)
        append(path);

    // ...then the XDG icon dirs, which is where Plasma installs themes.
    const QStringList roots = QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation);
    for (const QString &root : roots)
        append(QDir(root).filePath(kIconDirName));

    return directories;
}

QVector<IconThemeIndex::Entry> IconThemeIndex::scan()
{
    QVector<Entry> entries;
    QSet<QString> seenIds;

    const QStringList directories = iconDirectories();
    for (const QString &root : directories) {
        const QDir dir(root);
        const QStringList subdirs =
            dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
        for (const QString &id : subdirs) {
            if (!isPlainIconId(id) || seenIds.contains(id))
                continue; // a theme earlier in the search path wins
            const QString path = dir.absoluteFilePath(id);
            if (!isIconTheme(path))
                continue;
            seenIds.insert(id);
            QString name = themeEntry(path, QStringLiteral("Name"), id);
            // Sanitize display names: planted index.theme files must not spoof
            // the list with control chars, RTL overrides or huge blobs.
            name = name.trimmed().left(80);
            name.removeIf([](QChar c) {
                const ushort u = c.unicode();
                return u < 0x20 || u == 0x7F || c == QChar(0x202E) || c == QChar(0x200B);
            });
            if (name.isEmpty())
                name = id;
            entries.append({id, name});
        }
    }

    std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
        const int byName = QString::compare(a.name, b.name, Qt::CaseInsensitive);
        return byName != 0 ? byName < 0 : a.id < b.id;
    });
    return entries;
}

QString IconThemeIndex::resolvedId(const QString &id)
{
    if (id != kSystemId)
        return isPlainIconId(id) ? id : QString();
    const QString system = KSharedConfig::openConfig(QStringLiteral("kdeglobals"))
                               ->group(QStringLiteral("Icons"))
                               .readEntry(QStringLiteral("Theme"), QString());
    return isPlainIconId(system) ? system : QString();
}

QString IconThemeIndex::fallbackId()
{
    // Plasma's own default, then the freedesktop base theme, so icons the
    // selected theme does not ship still resolve to something.
    if (!themeDirectory(kPlasmaDefaultId).isEmpty())
        return kPlasmaDefaultId;
    if (!themeDirectory(kFreedesktopFallbackId).isEmpty())
        return kFreedesktopFallbackId;
    return QString();
}

bool IconThemeIndex::isValid(const QString &id)
{
    if (id == kSystemId)
        return true; // always selectable; it follows the desktop
    return !themeDirectory(id).isEmpty();
}
