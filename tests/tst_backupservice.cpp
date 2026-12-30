#include <QtTest>

#include "../src/app/BackupArchive.h"
#include "../src/app/BackupService.h"
#include "../src/app/SettingsManager.h"
#include "BookmarkManager.h"
#include "ExportImportManager.h"
#include "SnippetManager.h"
#include "StorageManager.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QScopeGuard>
#include <QJsonObject>
#include <QSignalSpy>
#include <QSqlQuery>
#include <QTemporaryDir>

#ifdef EGOBOARD_HAVE_ZIP_BACKUPS
#include <zip.h>
#endif

// Automatic backups: the service schedules the work, the worker opens its own
// connection on its own thread and the written file must restore cleanly.
class TestBackupService : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void serviceBacksUpOffThreadAndPrunes();
    void serviceRestoresBackupOverwrite();
    void backupPackageRoundTripsDatabaseAndSettings();
    void backupCancelLeavesNoPartialPackage();
    void corruptPackageIsRejectedBeforeOverwrite();
    void encryptedBackupIsRejectedBeforePlaintextOverwrite();
    void hostileNativeBackupTriggersAreRejectedBeforeOverwrite();
    void oversizedMetadataIsRejectedBeforeReadingPayloads();
    void payloadFitsAvailableSpaceBoundaries();
    void zipRestoreRefusesPayloadBeyondFreeSpace();
    void backupFormatUsesAvailableDependencies();
    void fiftyThousandEntryBackupRestoreStaysWithinExportBudget();
    void failedFirstBackupDoesNotRetryStorm();
    void enablingBackupsAfterStartRunsOnce();
    void restoreValidatesSettingsBeforeOverwrite();

private:
    QTemporaryDir m_configDir;
};

void TestBackupService::initTestCase()
{
    // Isolate KConfig so the test never touches the real egoboardrc.
    QVERIFY(m_configDir.isValid());
    qputenv("XDG_CONFIG_HOME", m_configDir.path().toUtf8());
}

void TestBackupService::serviceBacksUpOffThreadAndPrunes()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = dir.filePath(QStringLiteral("history.db"));
    {
        StorageManager storage(dbPath);
        ClipboardRecord record;
        record.hash = QByteArrayLiteral("backup-entry");
        record.type = ContentType::Text;
        record.textData = QStringLiteral("backed up payload");
        record.preview = record.textData;
        record.timestamp = 1000;
        QVERIFY(storage.insertOrUpdate(record) > 0);
    }

    SettingsManager settings;
    settings.setBackupsEnabled(true);
    settings.setBackupFolder(dir.filePath(QStringLiteral("backups")));
    settings.setBackupKeep(1);
    // Hermetic intent, spelled out: a stale lastBackupMs from an earlier slot
    // (shared KConfig) must not suppress the automatic first backup below.
    settings.setLastBackupMs(0);

    BackupService service(dbPath, &settings);
    QSignalSpy spy(&service, &BackupService::finished);

    // Enabling backups and starting the service writes the first backup right
    // away instead of waiting a day.
    service.start();
    QVERIFY(spy.wait(15000));
    QCOMPARE(spy.count(), 1);
    QVERIFY2(spy.first().at(0).toBool(), qPrintable(spy.first().at(2).toString()));
    QVERIFY(QFile::exists(spy.first().at(1).toString()));
    QVERIFY(settings.lastBackupMs() > 0);

    // A manual run works and pruning keeps only the newest file.
    QVERIFY(service.runNow());
    QVERIFY(spy.wait(15000));
    QCOMPARE(spy.count(), 2);
    QVERIFY2(spy.at(1).at(0).toBool(), qPrintable(spy.at(1).at(2).toString()));
    const QStringList backups = ExportImportManager::listBackups(settings.backupFolder());
    QCOMPARE(backups.size(), 1);
    QCOMPARE(backups.first(), spy.at(1).at(1).toString());

    // New packages are discoverable alongside legacy JSON backups.
    QVERIFY(QFileInfo(backups.first()).suffix() == QLatin1String("zip")
            || QFileInfo(backups.first()).suffix() == QLatin1String("backup"));
}

void TestBackupService::serviceRestoresBackupOverwrite()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = dir.filePath(QStringLiteral("history.db"));
    const auto insert = [](const QString &path, const char *hash, const QString &text) {
        StorageManager storage(path);
        ClipboardRecord record;
        record.hash = QByteArray(hash);
        record.type = ContentType::Text;
        record.textData = text;
        record.preview = text;
        record.timestamp = 1000;
        return storage.insertOrUpdate(record);
    };
    QVERIFY(insert(dbPath, "before-restore", QStringLiteral("original entry")) > 0);

    SettingsManager settings;
    settings.setBackupsEnabled(true);
    settings.setBackupFolder(dir.filePath(QStringLiteral("backups")));
    settings.setBackupKeep(5);
    // Hermetic: suppress the automatic first backup (start() below would race
    // the explicit runNow() for the same m_running slot when lastBackupMs is 0,
    // which is what made this slot pass only after earlier slots had written
    // lastBackupMs into the shared config).
    settings.setLastBackupMs(QDateTime::currentMSecsSinceEpoch());

    BackupService service(dbPath, &settings);
    QSignalSpy backupSpy(&service, &BackupService::finished);
    service.start();
    QVERIFY(service.runNow());
    QVERIFY(backupSpy.wait(15000));
    QVERIFY2(backupSpy.first().at(0).toBool(), qPrintable(backupSpy.first().at(2).toString()));
    const QString backupPath = backupSpy.first().at(1).toString();
    QVERIFY(QFile::exists(backupPath));

    // Diverge from the backup: drop everything and add a different entry.
    {
        StorageManager storage(dbPath);
        QCOMPARE(storage.clearHistory(true), 1);
        QVERIFY(storage.insertOrUpdate([&] {
            ClipboardRecord record;
            record.hash = QByteArrayLiteral("after-backup");
            record.type = ContentType::Text;
            record.textData = QStringLiteral("different entry");
            record.preview = record.textData;
            record.timestamp = 2000;
            return record;
        }()) > 0);
    }

    // Restoring replaces the current history with the backed-up state.
    QSignalSpy restoreSpy(&service, &BackupService::restoreFinished);
    QVERIFY(service.restoreNow(backupPath, ExportImportManager::ImportMode::Overwrite));
    QVERIFY(restoreSpy.wait(15000));
    QCOMPARE(restoreSpy.count(), 1);
    QVERIFY2(restoreSpy.first().at(0).toBool(), qPrintable(restoreSpy.first().at(2).toString()));
    QCOMPARE(restoreSpy.first().at(3).toInt(), 1); // entries imported

    StorageManager restored(dbPath);
    QCOMPARE(restored.stats().entryCount, qint64(1));
    FilterSpec filter;
    filter.searchText = QStringLiteral("original");
    const auto hits = restored.fetchPage(filter, {}, 10);
    QCOMPARE(hits.size(), 1);
    QCOMPARE(hits.first().hash, QByteArrayLiteral("before-restore"));

    // A missing file fails cleanly instead of crashing the worker.
    QSignalSpy failedSpy(&service, &BackupService::restoreFinished);
    QVERIFY(service.restoreNow(dir.filePath(QStringLiteral("nope.json")),
                               ExportImportManager::ImportMode::Merge));
    QVERIFY(failedSpy.wait(15000));
    QCOMPARE(failedSpy.count(), 1);
    QCOMPARE(failedSpy.first().at(0).toBool(), false);
}

void TestBackupService::backupPackageRoundTripsDatabaseAndSettings()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = dir.filePath(QStringLiteral("history.db"));
    {
        StorageManager storage(dbPath);
        ClipboardRecord record;
        record.hash = QByteArrayLiteral("bundle-source");
        record.type = ContentType::Text;
        record.textData = QStringLiteral("sensitive backup payload");
        record.preview = record.textData;
        record.timestamp = 1000;
        record.sensitive = true;
        QVERIFY(storage.insertOrUpdate(record) > 0);
    }

    SettingsManager settings;
    settings.setBackupsEnabled(false);
    settings.setBackupFolder(dir.filePath(QStringLiteral("backups")));
    settings.setStartVisible(false);
    BackupService service(dbPath, &settings);
    service.start();
    QSignalSpy backupSpy(&service, &BackupService::finished);
    QVERIFY(service.runNow());
    QVERIFY(backupSpy.wait(15000));
    QVERIFY2(backupSpy.first().at(0).toBool(), qPrintable(backupSpy.first().at(2).toString()));
    const QString backupPath = backupSpy.first().at(1).toString();
    QVERIFY(QFileInfo::exists(backupPath));

    settings.setStartVisible(true);
    {
        StorageManager storage(dbPath);
        QCOMPARE(storage.clearHistory(true), 1);
    }

    QSignalSpy restoreSpy(&service, &BackupService::restoreFinished);
    QVERIFY(service.restoreNow(backupPath, ExportImportManager::ImportMode::Overwrite, true));
    QVERIFY(restoreSpy.wait(15000));
    QCOMPARE(restoreSpy.count(), 1);
    QVERIFY2(restoreSpy.first().at(0).toBool(), qPrintable(restoreSpy.first().at(2).toString()));
    QCOMPARE(settings.startVisible(), false);

    StorageManager restored(dbPath);
    QCOMPARE(restored.stats().entryCount, qint64(1));
    FilterSpec filter;
    filter.searchText = QStringLiteral("sensitive backup payload");
    const auto hits = restored.fetchPage(filter, {}, 10);
    QCOMPARE(hits.size(), 1);
    QVERIFY(hits.first().sensitive);
}

void TestBackupService::backupCancelLeavesNoPartialPackage()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = dir.filePath(QStringLiteral("history.db"));
    {
        StorageManager storage(dbPath);
        for (int i = 0; i < 100; ++i) {
            ClipboardRecord record;
            record.hash = QByteArrayLiteral("cancel-") + QByteArray::number(i);
            record.type = ContentType::Text;
            record.textData = QString(4096, QLatin1Char('x'));
            record.preview = record.textData.left(100);
            record.timestamp = 1000 + i;
            QVERIFY(storage.insertOrUpdate(record) > 0);
        }
    }
    SettingsManager settings;
    settings.setBackupsEnabled(false);
    settings.setBackupFolder(dir.filePath(QStringLiteral("backups")));
    BackupService service(dbPath, &settings);
    service.start();
    QSignalSpy finishedSpy(&service, &BackupService::finished);
    QVERIFY(service.runNow());
    service.cancel();
    QVERIFY(finishedSpy.wait(15000));
    QCOMPARE(finishedSpy.count(), 1);
    QCOMPARE(finishedSpy.first().at(0).toBool(), false);
    QVERIFY(ExportImportManager::listBackups(settings.backupFolder()).isEmpty());
    const QStringList leftovers = QDir(settings.backupFolder()).entryList(
        QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);
    QVERIFY(leftovers.isEmpty());
}

void TestBackupService::corruptPackageIsRejectedBeforeOverwrite()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = dir.filePath(QStringLiteral("history.db"));
    {
        StorageManager storage(dbPath);
        ClipboardRecord record;
        record.hash = QByteArrayLiteral("must-survive-corrupt-restore");
        record.type = ContentType::Text;
        record.textData = QStringLiteral("keep me");
        record.preview = record.textData;
        record.timestamp = 1000;
        QVERIFY(storage.insertOrUpdate(record) > 0);
    }
    SettingsManager settings;
    settings.setBackupsEnabled(false);
    settings.setBackupFolder(dir.filePath(QStringLiteral("backups")));
    BackupService service(dbPath, &settings);
    service.start();

    QVERIFY(QDir().mkpath(settings.backupFolder()));
    const QString corruptPath = QDir(settings.backupFolder()).filePath(
        QStringLiteral("egoboard-backup-corrupt.zip"));
    QFile corrupt(corruptPath);
    QVERIFY(corrupt.open(QIODevice::WriteOnly));
    QCOMPARE(corrupt.write(QByteArrayLiteral("not a ZIP archive")), qint64(17));
    corrupt.close();

    QSignalSpy restoreSpy(&service, &BackupService::restoreFinished);
    QVERIFY(service.restoreNow(corruptPath, ExportImportManager::ImportMode::Overwrite));
    QVERIFY(restoreSpy.wait(15000));
    QCOMPARE(restoreSpy.first().at(0).toBool(), false);
    StorageManager unchanged(dbPath);
    QCOMPARE(unchanged.stats().entryCount, qint64(1));
    FilterSpec filter;
    filter.searchText = QStringLiteral("keep me");
    QCOMPARE(unchanged.fetchPage(filter, {}, 10).size(), 1);
}

void TestBackupService::encryptedBackupIsRejectedBeforePlaintextOverwrite()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString targetPath = dir.filePath(QStringLiteral("history.db"));
    {
        StorageManager storage(targetPath);
        ClipboardRecord survivor;
        survivor.hash = QByteArrayLiteral("must-survive-encryption-mismatch");
        survivor.type = ContentType::Text;
        survivor.textData = QStringLiteral("keep this history");
        survivor.preview = survivor.textData;
        survivor.timestamp = 1000;
        QVERIFY(storage.insertOrUpdate(survivor) > 0);
    }

    const QString payloadSource = dir.filePath(QStringLiteral("payload-source.db"));
    {
        StorageManager storage(payloadSource);
        ClipboardRecord record;
        record.hash = QByteArrayLiteral("encrypted-backup-payload");
        record.type = ContentType::Text;
        record.textData = QStringLiteral("backup payload");
        record.preview = record.textData;
        record.timestamp = 2000;
        QVERIFY(storage.insertOrUpdate(record) > 0);
    }

    const QString backupPath = dir.filePath(QStringLiteral("encryption-state.backup"));
    QVERIFY(QDir().mkpath(backupPath));
    const QString payloadPath = QDir(backupPath).filePath(QStringLiteral("database.sqlite"));
    QVERIFY(QFile::copy(payloadSource, payloadPath));

    SettingsManager settings;
    settings.setBackupsEnabled(false);
    const QByteArray settingsJson = QJsonDocument(settings.exportToJson())
                                        .toJson(QJsonDocument::Compact);
    const QString settingsPath = QDir(backupPath).filePath(QStringLiteral("settings.json"));
    QFile settingsFile(settingsPath);
    QVERIFY(settingsFile.open(QIODevice::WriteOnly));
    QCOMPARE(settingsFile.write(settingsJson), qint64(settingsJson.size()));
    settingsFile.close();

    const auto fileMetadata = [](const QString &path, QJsonObject *metadata) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return false;
        const QByteArray bytes = file.readAll();
        if (file.error() != QFile::NoError)
            return false;
        metadata->insert(QStringLiteral("size"), double(bytes.size()));
        metadata->insert(
            QStringLiteral("sha256"),
            QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256)
                                    .toHex()));
        return true;
    };
    QJsonObject payloadMetadata;
    QJsonObject settingsMetadata;
    QVERIFY(fileMetadata(payloadPath, &payloadMetadata));
    QVERIFY(fileMetadata(settingsPath, &settingsMetadata));

    QJsonObject entries;
    entries.insert(QStringLiteral("database.sqlite"), payloadMetadata);
    entries.insert(QStringLiteral("settings.json"), settingsMetadata);
    QJsonObject manifest;
    manifest.insert(QStringLiteral("format"), QStringLiteral("egoboard-backup"));
    manifest.insert(QStringLiteral("version"), 1);
    manifest.insert(QStringLiteral("payload"), QStringLiteral("database.sqlite"));
    manifest.insert(QStringLiteral("payloadFormat"), QStringLiteral("sqlite"));
    manifest.insert(QStringLiteral("databaseEncrypted"), true);
    manifest.insert(QStringLiteral("entries"), entries);
    QFile manifestFile(QDir(backupPath).filePath(QStringLiteral("manifest.json")));
    QVERIFY(manifestFile.open(QIODevice::WriteOnly));
    const QByteArray manifestJson = QJsonDocument(manifest).toJson(QJsonDocument::Compact);
    QCOMPARE(manifestFile.write(manifestJson), qint64(manifestJson.size()));
    manifestFile.close();

    BackupService service(targetPath, &settings);
    service.start();
    QSignalSpy restoreSpy(&service, &BackupService::restoreFinished);
    QVERIFY(service.restoreNow(backupPath, ExportImportManager::ImportMode::Overwrite));
    QVERIFY(restoreSpy.wait(15000));
    QCOMPARE(restoreSpy.count(), 1);
    QCOMPARE(restoreSpy.first().at(0).toBool(), false);
    QVERIFY(restoreSpy.first().at(2).toString().contains(
        QStringLiteral("SQLCipher state does not match")));

    StorageManager unchanged(targetPath);
    QCOMPARE(unchanged.stats().entryCount, qint64(1));
    FilterSpec filter;
    filter.searchText = QStringLiteral("keep this history");
    QCOMPARE(unchanged.fetchPage(filter, {}, 10).size(), 1);
}

void TestBackupService::hostileNativeBackupTriggersAreRejectedBeforeOverwrite()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString sourcePath = dir.filePath(QStringLiteral("source.db"));
    {
        StorageManager source(sourcePath);
        ClipboardRecord record;
        record.hash = QByteArrayLiteral("hostile-backup-source");
        record.type = ContentType::Text;
        record.textData = QStringLiteral("attacker payload");
        record.preview = record.textData;
        record.timestamp = 1000;
        QVERIFY(source.insertOrUpdate(record) > 0);
        QSqlQuery trigger(source.database());
        QVERIFY(trigger.exec(QStringLiteral(
            "CREATE TRIGGER hostile_backup_trigger AFTER INSERT ON entries "
            "BEGIN DELETE FROM entries; END")));
    }

    SettingsManager settings;
    settings.setBackupsEnabled(false);
    settings.setBackupFolder(dir.filePath(QStringLiteral("backups")));
    QString backupPath;
    {
        BackupService backupService(sourcePath, &settings);
        backupService.start();
        QSignalSpy backupSpy(&backupService, &BackupService::finished);
        QVERIFY(backupService.runNow());
        QVERIFY(backupSpy.wait(15000));
        QVERIFY2(backupSpy.first().at(0).toBool(), qPrintable(backupSpy.first().at(2).toString()));
        backupPath = backupSpy.first().at(1).toString();
    }

    const QString targetPath = dir.filePath(QStringLiteral("target.db"));
    {
        StorageManager target(targetPath);
        ClipboardRecord survivor;
        survivor.hash = QByteArrayLiteral("must-survive-hostile-restore");
        survivor.type = ContentType::Text;
        survivor.textData = QStringLiteral("keep this history");
        survivor.preview = survivor.textData;
        survivor.timestamp = 2000;
        QVERIFY(target.insertOrUpdate(survivor) > 0);
    }
    BackupService restoreService(targetPath, &settings);
    restoreService.start();
    QSignalSpy restoreSpy(&restoreService, &BackupService::restoreFinished);
    QVERIFY(restoreService.restoreNow(backupPath, ExportImportManager::ImportMode::Overwrite));
    QVERIFY(restoreSpy.wait(15000));
    QCOMPARE(restoreSpy.count(), 1);
    QCOMPARE(restoreSpy.first().at(0).toBool(), false);
    QVERIFY(restoreSpy.first().at(2).toString().contains(QStringLiteral("hostile_backup_trigger")));

    StorageManager unchanged(targetPath);
    QCOMPARE(unchanged.stats().entryCount, qint64(1));
    FilterSpec filter;
    filter.searchText = QStringLiteral("keep this history");
    QCOMPARE(unchanged.fetchPage(filter, {}, 10).size(), 1);
}

void TestBackupService::oversizedMetadataIsRejectedBeforeReadingPayloads()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = dir.filePath(QStringLiteral("history.db"));
    {
        StorageManager storage(dbPath);
        ClipboardRecord record;
        record.hash = QByteArrayLiteral("oversize-survivor");
        record.type = ContentType::Text;
        record.textData = QStringLiteral("keep this entry");
        record.preview = record.textData;
        record.timestamp = 1000;
        QVERIFY(storage.insertOrUpdate(record) > 0);
    }

    SettingsManager settings;
    settings.setBackupsEnabled(false);
    BackupService service(dbPath, &settings);
    service.start();

    const QString backupPath = dir.filePath(QStringLiteral("oversized.backup"));
    QVERIFY(QDir().mkpath(backupPath));
    QFile payload(QDir(backupPath).filePath(QStringLiteral("database.sqlite")));
    QVERIFY(payload.open(QIODevice::WriteOnly));
    payload.close();
    QFile settingsFile(QDir(backupPath).filePath(QStringLiteral("settings.json")));
    QVERIFY(settingsFile.open(QIODevice::WriteOnly));
    QCOMPARE(settingsFile.write(QByteArrayLiteral("{}")), qint64(2));
    settingsFile.close();
    const QByteArray manifest = QByteArrayLiteral(
        "{\"format\":\"egoboard-backup\",\"version\":1,"
        "\"payload\":\"database.sqlite\",\"payloadFormat\":\"sqlite\","
        "\"databaseEncrypted\":false,\"entries\":{"
        "\"database.sqlite\":{\"size\":0,\"sha256\":\"0000000000000000000000000000000000000000000000000000000000000000\"},"
        "\"settings.json\":{\"size\":8388609,\"sha256\":\"0000000000000000000000000000000000000000000000000000000000000000\"}}}");
    QFile manifestFile(QDir(backupPath).filePath(QStringLiteral("manifest.json")));
    QVERIFY(manifestFile.open(QIODevice::WriteOnly));
    QCOMPARE(manifestFile.write(manifest), qint64(manifest.size()));
    manifestFile.close();

    QSignalSpy restoreSpy(&service, &BackupService::restoreFinished);
    QVERIFY(service.restoreNow(backupPath, ExportImportManager::ImportMode::Overwrite));
    QVERIFY(restoreSpy.wait(15000));
    QCOMPARE(restoreSpy.count(), 1);
    QCOMPARE(restoreSpy.first().at(0).toBool(), false);
    QVERIFY(restoreSpy.first().at(2).toString().contains(QStringLiteral("invalid file metadata")));

    StorageManager unchanged(dbPath);
    QCOMPARE(unchanged.stats().entryCount, qint64(1));
    FilterSpec filter;
    filter.searchText = QStringLiteral("keep this entry");
    QCOMPARE(unchanged.fetchPage(filter, {}, 10).size(), 1);
}

void TestBackupService::payloadFitsAvailableSpaceBoundaries()
{
    // The disk-fill guard used before streaming a ZIP payload into the temp
    // dir: a manifest-declared multi-gigabyte payload must be refused up
    // front instead of filling the volume (or a tmpfs-backed temp dir) before
    // the hash check rejects it.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    // Zero demand always fits.
    QVERIFY(BackupArchive::payloadFitsAvailableSpace(0, dir.path()));
    // A demand beyond any real volume is refused on the real temp dir.
    QVERIFY(!BackupArchive::payloadFitsAvailableSpace(
        quint64(1) << 62, dir.path()));
    // Fails open when the free-space query itself cannot run (no such path).
    QVERIFY(BackupArchive::payloadFitsAvailableSpace(
        quint64(1) << 62, dir.filePath(QStringLiteral("no-such-directory"))));
}

void TestBackupService::zipRestoreRefusesPayloadBeyondFreeSpace()
{
#ifdef EGOBOARD_HAVE_ZIP_BACKUPS
    // End-to-end guard: a small ZIP whose manifest declares a 32 GiB payload
    // (the per-member cap) must be refused BEFORE the member is streamed into
    // the temp dir — the hash rejection would otherwise run only after the
    // whole volume (or a tmpfs temp dir) has been filled.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString zipPath = dir.filePath(QStringLiteral("diskfill.zip"));

    // Manifest sizes need no real data behind them: the free-space check
    // runs before any member is opened.
    const QByteArray sha = QByteArrayLiteral(
        "0000000000000000000000000000000000000000000000000000000000000000");
    const QByteArray manifest = QByteArrayLiteral(
        "{\"format\":\"egoboard-backup\",\"version\":1,"
        "\"payload\":\"database.sqlite\",\"payloadFormat\":\"sqlite\","
        "\"databaseEncrypted\":false,\"entries\":{"
        "\"database.sqlite\":{\"size\":34359738368,\"sha256\":\"")
        + sha + QByteArrayLiteral("\"},"
        "\"settings.json\":{\"size\":2,\"sha256\":\"") + sha
        + QByteArrayLiteral("\"}}}");

    int zipError = 0;
    zip_t *archive = zip_open(QFile::encodeName(zipPath).constData(),
                              ZIP_CREATE | ZIP_TRUNCATE, &zipError);
    QVERIFY2(archive, "cannot create the fixture ZIP");
    const auto addMember = [&archive](const char *name, const QByteArray &bytes) {
        zip_source_t *source = zip_source_buffer(archive, bytes.constData(),
                                                 quint64(bytes.size()), 0);
        QVERIFY2(source, "zip_source_buffer failed");
        QVERIFY2(zip_file_add(archive, name, source, ZIP_FL_ENC_UTF_8) >= 0,
                 "zip_file_add failed");
        // zip_file_add takes ownership of the source only on success.
    };
    addMember("manifest.json", manifest);
    addMember("settings.json", QByteArrayLiteral("{}"));
    addMember("database.sqlite", QByteArrayLiteral("x"));
    QVERIFY2(zip_close(archive) == 0, "zip_close failed");

    QTemporaryDir destination;
    QVERIFY(destination.isValid());
    BackupArchive::Package package;
    QString error;
    const bool extracted = BackupArchive::extract(zipPath, destination.path(),
                                                  nullptr, nullptr, &package, &error);
    QVERIFY(!extracted);
    QVERIFY2(error.contains(QStringLiteral("does not fit")),
             qPrintable(QStringLiteral("unexpected error: %1").arg(error)));
    // Nothing was streamed into the destination.
    QVERIFY(QDir(destination.path()).isEmpty());
#else
    QSKIP("ZIP backups are not available in this build");
#endif
}

void TestBackupService::backupFormatUsesAvailableDependencies()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = dir.filePath(QStringLiteral("history.db"));
    {
        StorageManager storage(dbPath);
        ClipboardRecord record;
        record.hash = QByteArrayLiteral("format-probe");
        record.type = ContentType::Text;
        record.textData = QStringLiteral("backup format");
        record.preview = record.textData;
        record.timestamp = 1000;
        QVERIFY(storage.insertOrUpdate(record) > 0);
    }
    SettingsManager settings;
    settings.setBackupsEnabled(false);
    settings.setBackupFolder(dir.filePath(QStringLiteral("backups")));
    BackupService service(dbPath, &settings);
    service.start();
    QSignalSpy finishedSpy(&service, &BackupService::finished);
    QVERIFY(service.runNow());
    QVERIFY(finishedSpy.wait(15000));
    QVERIFY2(finishedSpy.first().at(0).toBool(), qPrintable(finishedSpy.first().at(2).toString()));
    const QString backupPath = finishedSpy.first().at(1).toString();
    QCOMPARE(QFileInfo(backupPath).suffix(),
             BackupService::zipBackupsAvailable() ? QStringLiteral("zip")
                                                  : QStringLiteral("backup"));
    QVERIFY(QFileInfo::exists(backupPath));
}

void TestBackupService::fiftyThousandEntryBackupRestoreStaysWithinExportBudget()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = dir.filePath(QStringLiteral("history.db"));
    {
        StorageManager storage(dbPath);
        QVERIFY(storage.beginBulk());
        for (int i = 0; i < 50000; ++i) {
            ClipboardRecord record;
            record.type = ContentType::Text;
            record.textData = QStringLiteral("backup scale entry %1 with searchable content")
                                  .arg(i);
            record.preview = record.textData;
            record.sizeBytes = record.textData.size();
            record.timestamp = 1700000000000LL + i;
            record.hash = QCryptographicHash::hash(record.textData.toUtf8(),
                                                   QCryptographicHash::Sha256).toHex();
            QVERIFY(storage.insertOrUpdate(record) > 0);
        }
        QVERIFY(storage.endBulk(true));
        QCOMPARE(storage.stats().entryCount, qint64(50000));
    }

    SettingsManager settings;
    settings.setBackupsEnabled(false);
    settings.setBackupFolder(dir.filePath(QStringLiteral("backups")));
    BackupService service(dbPath, &settings);
    service.start();
    QSignalSpy backupProgressSpy(&service, &BackupService::backupProgress);
    QSignalSpy backupSpy(&service, &BackupService::finished);
    QElapsedTimer timer;
    timer.start();
    QVERIFY(service.runNow());
    QVERIFY(backupSpy.wait(15000));
    const qint64 backupMs = timer.elapsed();
    QVERIFY2(backupSpy.first().at(0).toBool(), qPrintable(backupSpy.first().at(2).toString()));
    QVERIFY(backupMs <= 10000); // same 10 s floor as the 50k JSON-export bench budget
    QVERIFY(backupProgressSpy.count() > 0);

    {
        StorageManager storage(dbPath);
        QCOMPARE(storage.clearHistory(true), 50000);
    }
    QSignalSpy restoreProgressSpy(&service, &BackupService::restoreProgress);
    QSignalSpy restoreSpy(&service, &BackupService::restoreFinished);
    timer.restart();
    QVERIFY(service.restoreNow(backupSpy.first().at(1).toString(),
                               ExportImportManager::ImportMode::Overwrite));
    QVERIFY(restoreSpy.wait(15000));
    const qint64 restoreMs = timer.elapsed();
    QVERIFY2(restoreSpy.first().at(0).toBool(), qPrintable(restoreSpy.first().at(2).toString()));
    QCOMPARE(restoreSpy.first().at(3).toInt(), 50000);
    QVERIFY(restoreMs <= 10000);
    QVERIFY(restoreProgressSpy.count() > 0);

    bool canceledInFlight = false;
    const QMetaObject::Connection cancelOnProgress = connect(
        &service, &BackupService::backupProgress, &service,
        [&service, &canceledInFlight](int, int) {
            if (!canceledInFlight) {
                canceledInFlight = true;
                service.cancel();
            }
        }, Qt::DirectConnection);
    QSignalSpy canceledSpy(&service, &BackupService::finished);
    QVERIFY(service.runNow());
    QVERIFY(canceledSpy.wait(15000));
    disconnect(cancelOnProgress);
    QCOMPARE(canceledInFlight, true);
    QCOMPARE(canceledSpy.first().at(0).toBool(), false);
    QCOMPARE(ExportImportManager::listBackups(settings.backupFolder()).size(), 1);

    {
        StorageManager storage(dbPath);
        QCOMPARE(storage.clearHistory(true), 50000);
    }
    bool canceledRestoreInFlight = false;
    const QMetaObject::Connection cancelRestoreOnProgress = connect(
        &service, &BackupService::restoreProgress, &service,
        [&service, &canceledRestoreInFlight](int, int) {
            if (!canceledRestoreInFlight) {
                canceledRestoreInFlight = true;
                service.cancel();
            }
        }, Qt::DirectConnection);
    QSignalSpy canceledRestoreSpy(&service, &BackupService::restoreFinished);
    QVERIFY(service.restoreNow(backupSpy.first().at(1).toString(),
                               ExportImportManager::ImportMode::Overwrite));
    QVERIFY(canceledRestoreSpy.wait(15000));
    disconnect(cancelRestoreOnProgress);
    QCOMPARE(canceledRestoreInFlight, true);
    QCOMPARE(canceledRestoreSpy.first().at(0).toBool(), false);
    StorageManager unchanged(dbPath);
    QCOMPARE(unchanged.stats().entryCount, qint64(0));
    qInfo("P2-B 50k-entry ZIP/fallback backup: %lld ms, restore: %lld ms",
          backupMs, restoreMs);
}

namespace {

bool seedOneEntry(const QString &dbPath, const QByteArray &hash, const QString &text)
{
    StorageManager storage(dbPath);
    ClipboardRecord r;
    r.hash = hash;
    r.type = ContentType::Text;
    r.textData = text;
    r.preview = text;
    r.timestamp = 1000;
    r.sizeBytes = text.toUtf8().size();
    return storage.insertOrUpdate(r) > 0;
}

QByteArray sha256HexOfFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QCryptographicHash::hash(f.readAll(), QCryptographicHash::Sha256).toHex();
}

} // namespace

void TestBackupService::failedFirstBackupDoesNotRetryStorm()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = dir.filePath(QStringLiteral("history.db"));
    QVERIFY(seedOneEntry(dbPath, QByteArrayLiteral("retry-seed"), QStringLiteral("seed row")));

    SettingsManager settings;
    const bool oldEnabled = settings.backupsEnabled();
    const qint64 oldLast = settings.lastBackupMs();
    const QString oldFolder = settings.backupFolder();
    const auto restoreSettings = qScopeGuard([&]() {
        settings.setBackupsEnabled(oldEnabled);
        settings.setLastBackupMs(oldLast);
        settings.setBackupFolder(oldFolder);
    });

    // Destination whose parent component is a regular file: mkpath always
    // fails, even when running as root or on permissive umasks.
    const QString blockerFile = dir.filePath(QStringLiteral("not-a-directory"));
    {
        QFile f(blockerFile);
        QVERIFY(f.open(QIODevice::WriteOnly));
        QVERIFY(f.write("blocker") > 0);
        f.close();
    }

    settings.setBackupsEnabled(true);
    settings.setBackupFolder(blockerFile + QStringLiteral("/backups"));
    settings.setLastBackupMs(0);

    BackupService service(dbPath, &settings);
    QSignalSpy spy(&service, &BackupService::finished);
    service.start();

    QVERIFY(spy.wait(15000));
    QVERIFY(!spy.first().at(0).toBool()); // first run failed as intended
    // Pre-fix schedule() saw lastBackupMs()==0 in the finished handler and
    // immediately restarted runNow() in a tight failure loop.
    QTest::qWait(700);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(settings.lastBackupMs(), qint64(0));
}

void TestBackupService::enablingBackupsAfterStartRunsOnce()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = dir.filePath(QStringLiteral("history.db"));
    QVERIFY(seedOneEntry(dbPath, QByteArrayLiteral("first-enable-seed"), QStringLiteral("seed row")));

    SettingsManager settings;
    const bool oldEnabled = settings.backupsEnabled();
    const qint64 oldLast = settings.lastBackupMs();
    const QString oldFolder = settings.backupFolder();
    const int oldKeep = settings.backupKeep();
    const auto restoreSettings = qScopeGuard([&]() {
        settings.setBackupsEnabled(oldEnabled);
        settings.setLastBackupMs(oldLast);
        settings.setBackupFolder(oldFolder);
        settings.setBackupKeep(oldKeep);
    });

    settings.setBackupsEnabled(false);
    settings.setLastBackupMs(0);
    settings.setBackupFolder(dir.filePath(QStringLiteral("backups")));

    BackupService service(dbPath, &settings);
    QSignalSpy spy(&service, &BackupService::finished);
    service.start();
    QCOMPARE(spy.count(), 0); // disabled at start: nothing runs

    // Toggling on after start triggers exactly one immediate catch-up backup
    // (previously schedule() ran runNow() AND maybeRunCatchUp() queued a 2nd).
    settings.setBackupsEnabled(true);
    QVERIFY(spy.wait(15000));
    QVERIFY2(spy.first().at(0).toBool(), qPrintable(spy.first().at(2).toString()));
    QTest::qWait(400);
    QCOMPARE(spy.count(), 1);
    QVERIFY(settings.lastBackupMs() > 0);
}

void TestBackupService::restoreValidatesSettingsBeforeOverwrite()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = dir.filePath(QStringLiteral("history.db"));
    QVERIFY(seedOneEntry(dbPath, QByteArrayLiteral("survivor-hash"), QStringLiteral("survivor row")));

    // A valid archive SQLite DB whose rows must NEVER replace the live DB
    // when its settings payload is rejected.
    const QString archiveDbPath = dir.filePath(QStringLiteral("archive-source.sqlite"));
    QVERIFY(seedOneEntry(archiveDbPath, QByteArrayLiteral("from-archive-hash"),
                         QStringLiteral("from archive")));

    SettingsManager settings;
    const bool oldEnabled = settings.backupsEnabled();
    settings.setBackupsEnabled(false);
    const auto restoreSettings = qScopeGuard([&]() { settings.setBackupsEnabled(oldEnabled); });

    BackupService service(dbPath, &settings);
    service.start();

    for (const bool wrongVersionOnly : {false, true}) {
        QJsonObject badSettings = settings.exportToJson();
        if (wrongVersionOnly)
            badSettings.insert(QStringLiteral("version"),
                               SettingsManager::settingsFormatVersion() + 1);
        else
            badSettings.insert(QStringLiteral("format"), QStringLiteral("foreign-settings"));

        const QString bundle = dir.filePath(wrongVersionOnly
            ? QStringLiteral("bad-version.backup") : QStringLiteral("bad-format.backup"));
        QVERIFY(QDir().mkpath(bundle));
        const QString payloadPath = QDir(bundle).filePath(QStringLiteral("database.sqlite"));
        const QString settingsPath = QDir(bundle).filePath(QStringLiteral("settings.json"));
        QVERIFY(QFile::copy(archiveDbPath, payloadPath));
        const QByteArray settingsBytes = QJsonDocument(badSettings).toJson(QJsonDocument::Compact);
        {
            QFile sf(settingsPath);
            QVERIFY(sf.open(QIODevice::WriteOnly));
            QCOMPARE(sf.write(settingsBytes), qint64(settingsBytes.size()));
            sf.close();
        }
        QFile payloadFile(payloadPath);
        QVERIFY(payloadFile.open(QIODevice::ReadOnly));
        const qint64 payloadSize = payloadFile.size();
        payloadFile.close();

        QJsonObject entries;
        QJsonObject pe;
        pe.insert(QStringLiteral("size"), double(payloadSize));
        pe.insert(QStringLiteral("sha256"),
                  QString::fromLatin1(sha256HexOfFile(payloadPath)));
        QJsonObject se;
        se.insert(QStringLiteral("size"), double(settingsBytes.size()));
        se.insert(QStringLiteral("sha256"),
                  QString::fromLatin1(QCryptographicHash::hash(
                      settingsBytes, QCryptographicHash::Sha256).toHex()));
        entries.insert(QStringLiteral("database.sqlite"), pe);
        entries.insert(QStringLiteral("settings.json"), se);
        QJsonObject manifest;
        manifest.insert(QStringLiteral("format"), QStringLiteral("egoboard-backup"));
        manifest.insert(QStringLiteral("version"), 1);
        manifest.insert(QStringLiteral("createdAt"), QStringLiteral("2026-12-30T00:00:00.000Z"));
        manifest.insert(QStringLiteral("payload"), QStringLiteral("database.sqlite"));
        manifest.insert(QStringLiteral("payloadFormat"), QStringLiteral("sqlite"));
        manifest.insert(QStringLiteral("databaseEncrypted"), false);
        manifest.insert(QStringLiteral("entries"), entries);
        QFile mf(QDir(bundle).filePath(QStringLiteral("manifest.json")));
        QVERIFY(mf.open(QIODevice::WriteOnly));
        QVERIFY(mf.write(QJsonDocument(manifest).toJson(QJsonDocument::Compact)) > 0);
        mf.close();

        QSignalSpy restoreSpy(&service, &BackupService::restoreFinished);
        QVERIFY(service.restoreNow(bundle, ExportImportManager::ImportMode::Overwrite, true));
        QVERIFY(restoreSpy.wait(15000));
        QCOMPARE(restoreSpy.count(), 1);
        QVERIFY2(!restoreSpy.first().at(0).toBool(), "bad backup settings must fail restore");
        QVERIFY(restoreSpy.first().at(2).toString().contains(QStringLiteral("settings"),
                                                            Qt::CaseInsensitive));

        // History on disk must still be the original survivor, not archive DB.
        StorageManager check(dbPath);
        QCOMPARE(check.stats().entryCount, qint64(1));
        const auto rows = check.fetchAll(FilterSpec{});
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.first().hash, QByteArrayLiteral("survivor-hash"));
    }
}

QTEST_GUILESS_MAIN(TestBackupService)
#include "tst_backupservice.moc"
