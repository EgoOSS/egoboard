#pragma once

#include <KSharedConfig>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryFile>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <memory>
#include <optional>

// Verified reads for theme files (security hardening — theme TOCTOU).
//
// The check-then-open pattern (exists()/isSymLink() ... then openConfig(path))
// resolves the path twice: a file swapped in between the check and the parse
// is parsed unverified. These helpers open the path once by fd (O_NOFOLLOW),
// fstat that fd (regular file + size cap), re-check that the canonical path
// still sits inside its root directory, and parse exactly the bytes that were
// verified — through a private 0600 temp snapshot, so KConfig's path-based
// open cannot re-resolve a swapped path either.
namespace ThemeFileAccess {

// Upper bound for a theme file parse: an unbounded INI parse is a DoS vector.
constexpr qint64 kMaxThemeFileBytes = 256 * 1024;

// The verified bytes of one theme file; nullopt when the path is not a
// regular file inside rootDir, is a symlink, exceeds maxBytes, or cannot be
// read.
inline std::optional<QByteArray> readVerified(const QString &path, const QString &rootDir,
                                              qint64 maxBytes = kMaxThemeFileBytes)
{
    // Canonical-prefix re-check: the path must resolve inside rootDir.
    const QString canonRoot = QFileInfo(rootDir).canonicalFilePath();
    const QString canonFile = QFileInfo(path).canonicalFilePath();
    const QString prefix = canonRoot.endsWith(QLatin1Char('/'))
        ? canonRoot
        : canonRoot + QLatin1Char('/');
    if (canonRoot.isEmpty() || canonFile.isEmpty()
        || !canonFile.startsWith(prefix))
        return std::nullopt;

    // One verified open: O_NOFOLLOW refuses a symlink at the kernel level and
    // the fstat below describes *this* open file, not a re-resolved path.
    const QByteArray nativePath = QFile::encodeName(path);
    const int fd = ::open(nativePath.constData(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return std::nullopt;
    struct stat st = {};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0
        || st.st_size > maxBytes) {
        ::close(fd);
        return std::nullopt;
    }
    QByteArray bytes;
    bytes.reserve(int(st.st_size));
    char buffer[16384];
    for (;;) {
        const ssize_t got = ::read(fd, buffer, sizeof(buffer));
        if (got < 0) {
            if (errno == EINTR)
                continue;
            ::close(fd);
            return std::nullopt;
        }
        if (got == 0)
            break;
        if (qint64(bytes.size()) + got > maxBytes) { // a growing file cannot escape the cap
            ::close(fd);
            return std::nullopt;
        }
        bytes.append(buffer, int(got));
    }
    ::close(fd);
    return bytes;
}

// A KConfig parse of the exact bytes read above. The snapshot is a private
// temp file QTemporaryFile creates exclusively with 0600, so nothing can swap
// content between the verification and the parse. Keep the returned object
// alive while reading from `config`.
struct VerifiedConfig {
    KSharedConfig::Ptr config;
    std::unique_ptr<QTemporaryFile> snapshot;

    explicit operator bool() const { return bool(config); }
};

inline VerifiedConfig openVerifiedConfig(const QString &path, const QString &rootDir,
                                         qint64 maxBytes = kMaxThemeFileBytes)
{
    VerifiedConfig out;
    const std::optional<QByteArray> bytes = readVerified(path, rootDir, maxBytes);
    if (!bytes)
        return out;
    auto snapshot = std::make_unique<QTemporaryFile>(
        QDir::tempPath() + QStringLiteral("/egoboard-theme-XXXXXX"));
    if (!snapshot->open())
        return out;
    if (snapshot->write(*bytes) != bytes->size())
        return out;
    snapshot->flush();
    out.config = KSharedConfig::openConfig(snapshot->fileName());
    out.snapshot = std::move(snapshot);
    return out;
}

} // namespace ThemeFileAccess
