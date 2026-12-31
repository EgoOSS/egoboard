#pragma once

#include <QString>

#include <atomic>
#include <functional>

class ExportImportManager;
class QSqlDatabase;
class StorageManager;

namespace BackupArchive {

using Progress = std::function<void(int done, int total)>;

struct Package {
    QString payloadPath;
    QByteArray settingsJson;
    bool payloadIsDatabase = false;
    bool databaseEncrypted = false;
};

bool zipAvailable();
bool databaseSnapshotAvailable();
bool isBundlePath(const QString &path);

// Free space on the filesystem containing path, or -1 when it cannot be
// determined (the caller must then skip the space check).
qint64 availableBytesOnVolume(const QString &path);
// True when the filesystem containing volumeRoot can hold needed bytes plus
// headroom. A volume whose free space is unknown always passes (the existing
// size caps still bound the payload).
bool hasSpaceFor(quint64 needed, const QString &volumeRoot);

bool write(StorageManager *storage, ExportImportManager *io, const QString &folder, int keep,
           const QByteArray &settingsJson, const QString &encryptionKey,
           std::atomic<bool> *cancel, Progress progress, QString *path, QString *error);

// A ZIP payload is streamed to destinationFolder after the manifest, entry
// names, sizes, and hashes have been checked. Multi-file fallback bundles are
// verified in place and return their history JSON path.
bool extract(const QString &path, const QString &destinationFolder,
             std::atomic<bool> *cancel, Progress progress, Package *package, QString *error);

bool restoreDatabase(const QSqlDatabase &sourceDatabase, const QSqlDatabase &targetDatabase,
                     std::atomic<bool> *cancel, Progress progress, QString *error);

} // namespace BackupArchive
