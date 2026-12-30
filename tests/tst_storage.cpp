#include <QtTest>

#include "BookmarkManager.h"
#include "ClipboardListModel.h"
#include "StorageManager.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QRandomGenerator>
#include <QSet>
#include <QSignalSpy>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>

class TestStorage : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void insertAndFetch();
    void dedupUpdatesTimestamp();
    void dedupRefreshesPayloadAndKeepsTimestampMonotonic();
    void pagination();
    void filters();
    void pinnedAndRemove();
    void diskCap();
    void maxEntriesCap();
    void touchEntryBump();
    void tagLifecycleAndFilter();
    void savedSearchesRoundtrip();
    void sortModes();
    void fetchAllCoversEveryPageInAllSortModes();
    void broadFtsPaginationCoversAllSortModes();
    void emitsHistorySignals();
    void modelRefreshesOnHistoryChanges();
    void binaryPayloadAndMetadata();
    void searchEscapesLikeCharacters();
    void diskCapPreservesPinnedEntries();
    void sensitiveFilterAndStats();
    void expireRules();
    void bulkRemovalAndSignal();
    void clearHistorySelectiveAndTotal();
    void ocrTextStorageAndStats();
    void sourceAppsDistinctListing();
    void rejectsInvalidRequests();
    void clampsPageLimitAndReportsRegexRejection();
    void appliesInclusiveTimeBoundsAndCombinedFilters();
    void paginatesEntriesWithEqualTimestamps();
    void clearsOcrTextAndReturnsFullPayloads();
    void softDeleteMovesRowsToTrashWithExactRestore();
    void softDeletePreservesTagsGroupsAndPayloads();
    void restoreMergesRowsWhoseHashWentLive();
    void purgeTrashRespectsAgeBound();
    void softClearHistoryKeepsPinned();
    void expireEntriesToTrashSweepsRestorably();
    void trashEmitsViewSignals();
    void legacyDatabaseGainsTrashTables();
    void dedupKeepsBlobWhenPayloadMissing();
    void freshInsertCarriesOcrText();
    void sensitiveFlagNeverDowngradedByDedup();
    void bulkInnerRollbackPreventsStandalonePartialCommits();
    void regexSearchTimeBudgetBoundsPathologicalPattern();
    void schemaHardeningPragmasAndIndexes();
    void cleanupTestCase();

private:
    ClipboardRecord makeRecord(const QByteArray &hash, const QString &text, qint64 timestamp);
    QTemporaryDir m_dir;
    StorageManager *m_storage = nullptr;
};

// Not parented to the test object: slots recreate it directly.


void TestStorage::init()
{
    delete m_storage; // deleteLater() never runs without an event loop
    const QString path = m_dir.filePath(
        QStringLiteral("history-%1.db").arg(QRandomGenerator::global()->generate64()));
    m_storage = new StorageManager(path);
}

void TestStorage::cleanupTestCase()
{
    delete m_storage; // final fixture; without this LSAN flags it at exit
    m_storage = nullptr;
}

ClipboardRecord TestStorage::makeRecord(const QByteArray &hash, const QString &text,
                                        qint64 timestamp)
{
    ClipboardRecord record;
    record.hash = hash;
    record.type = ContentType::Text;
    record.textData = text;
    record.preview = text.left(40);
    record.timestamp = timestamp;
    record.sizeBytes = text.size();
    record.sourceApp = QStringLiteral("tester");
    return record;
}

void TestStorage::insertAndFetch()
{
    const qint64 id = m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("h1"), QStringLiteral("hello"), 1000));
    QVERIFY(id > 0);

    ClipboardRecord full;
    QVERIFY(m_storage->fetchFull(id, &full));
    QCOMPARE(full.textData, QStringLiteral("hello"));
    QCOMPARE(full.type, ContentType::Text);
    QVERIFY(full.hash == QByteArrayLiteral("h1"));

    bool hasMore = true;
    const auto page = m_storage->fetchPage(FilterSpec{}, {}, 10, &hasMore);
    QCOMPARE(page.size(), 1);
    QCOMPARE(page.first().id, id);
    QCOMPARE(page.first().preview, QStringLiteral("hello"));
    QVERIFY(!page.first().hasBlob); // summary record
    QVERIFY(!hasMore);
}

void TestStorage::dedupUpdatesTimestamp()
{
    const qint64 first = m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("dup"), QStringLiteral("same"), 1000));
    bool updated = false;
    const qint64 second =
        m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("dup"), QStringLiteral("same"), 9000), &updated);
    QCOMPARE(first, second);
    QVERIFY(updated);
    QCOMPARE(m_storage->stats().entryCount, qint64(1));

    ClipboardRecord full;
    QVERIFY(m_storage->fetchFull(first, &full));
    QCOMPARE(full.timestamp, qint64(9000));
    QCOMPARE(full.useCount, 1);
}

void TestStorage::dedupRefreshesPayloadAndKeepsTimestampMonotonic()
{
    ClipboardRecord first = makeRecord(QByteArrayLiteral("refresh"), QStringLiteral("old payload"), 5000);
    first.preview = QStringLiteral("old preview");
    first.sizeBytes = 3;
    const qint64 id = m_storage->insertOrUpdate(first);
    QVERIFY(id > 0);
    QVERIFY(m_storage->setOcrText(id, QStringLiteral("recognized once")));
    QVERIFY(m_storage->setPinned(id, true));

    // Same hash, older timestamp, new payload/flags: latest copy wins for the
    // payload, the timestamp only moves forward, OCR text and pin survive.
    ClipboardRecord again = makeRecord(QByteArrayLiteral("refresh"), QStringLiteral("new payload"), 1000);
    again.preview = QStringLiteral("new preview");
    again.sizeBytes = 42;
    again.sensitive = true;
    again.sourceApp = QStringLiteral("new-app");
    bool updated = false;
    QCOMPARE(m_storage->insertOrUpdate(again, &updated), id);
    QVERIFY(updated);

    ClipboardRecord full;
    QVERIFY(m_storage->fetchFull(id, &full));
    QCOMPARE(full.timestamp, qint64(5000)); // monotonic: no jump down
    QCOMPARE(full.useCount, 1);
    QCOMPARE(full.textData, QStringLiteral("new payload"));
    QCOMPARE(full.preview, QStringLiteral("new preview"));
    QCOMPARE(full.sizeBytes, qint64(42));
    QVERIFY(full.sensitive);
    QVERIFY(full.pinned);
    QCOMPARE(full.sourceApp, QStringLiteral("new-app"));
    QCOMPARE(full.ocrText, QStringLiteral("recognized once"));

    // A newer copy advances the timestamp and counts again.
    ClipboardRecord newer = makeRecord(QByteArrayLiteral("refresh"), QStringLiteral("new payload"), 9000);
    QCOMPARE(m_storage->insertOrUpdate(newer), id);
    QVERIFY(m_storage->fetchFull(id, &full));
    QCOMPARE(full.timestamp, qint64(9000));
    QCOMPARE(full.useCount, 2);
}

void TestStorage::pagination()
{
    for (int i = 0; i < 25; ++i)
        m_storage->insertOrUpdate(
            makeRecord(QByteArrayLiteral("p") + QByteArray::number(i),
                       QStringLiteral("entry %1").arg(i), 1000 + i));
    QCOMPARE(m_storage->stats().entryCount, qint64(25));

    bool hasMore = false;
    auto page = m_storage->fetchPage(FilterSpec{}, {}, 10, &hasMore);
    QCOMPARE(page.size(), 10);
    QVERIFY(hasMore);
    QCOMPARE(page.first().preview, QStringLiteral("entry 24")); // newest first

    PageCursor cursor{true, page.last().timestamp, page.last().id};
    page = m_storage->fetchPage(FilterSpec{}, cursor, 10, &hasMore);
    QCOMPARE(page.size(), 10);
    QVERIFY(hasMore);

    cursor = PageCursor{true, page.last().timestamp, page.last().id};
    page = m_storage->fetchPage(FilterSpec{}, cursor, 10, &hasMore);
    QCOMPARE(page.size(), 5);
    QVERIFY(!hasMore);

    // fetchAll walks everything.
    QCOMPARE(m_storage->fetchAll(FilterSpec{}).size(), 25);
}

void TestStorage::filters()
{
    m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("f1"), QStringLiteral("kde plasma"), 1000));
    m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("f2"), QStringLiteral("gnome shell"), 2000));

    ClipboardRecord image;
    image.hash = QByteArrayLiteral("f3");
    image.type = ContentType::Image;
    image.blobData = QByteArrayLiteral("PNGDATA");
    image.hasBlob = true;
    image.timestamp = 3000;
    image.preview = QStringLiteral("Image 10x10");
    image.sourceApp = QStringLiteral("spectacle");
    m_storage->insertOrUpdate(image);

    FilterSpec filter;
    filter.searchText = QStringLiteral("plasma");
    QCOMPARE(m_storage->fetchPage(filter, {}, 10).size(), 1);

    filter = FilterSpec{};
    filter.contentType = int(ContentType::Image);
    QCOMPARE(m_storage->fetchPage(filter, {}, 10).size(), 1);

    filter = FilterSpec{};
    filter.fromMs = 2500;
    QCOMPARE(m_storage->fetchPage(filter, {}, 10).size(), 1);

    filter = FilterSpec{};
    filter.sourceApp = QStringLiteral("tester");
    QCOMPARE(m_storage->fetchPage(filter, {}, 10).size(), 2);

    // LIKE metacharacters are escaped.
    filter = FilterSpec{};
    filter.searchText = QStringLiteral("%");
    QCOMPARE(m_storage->fetchPage(filter, {}, 10).size(), 0);

    QVERIFY(m_storage->sourceApps().contains(QStringLiteral("spectacle")));
}

void TestStorage::pinnedAndRemove()
{
    const qint64 pinnedId =
        m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("pin"), QStringLiteral("keep me"), 1000));
    m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("pin2"), QStringLiteral("remove me"), 2000));
    QVERIFY(m_storage->setPinned(pinnedId, true));
    QCOMPARE(m_storage->stats().pinnedCount, qint64(1));

    QCOMPARE(m_storage->clearHistory(false), 1); // only the unpinned one
    QCOMPARE(m_storage->stats().entryCount, qint64(1));
    QCOMPARE(m_storage->clearHistory(true), 1);
    QCOMPARE(m_storage->stats().entryCount, qint64(0));
}

void TestStorage::diskCap()
{
    for (int i = 0; i < 10; ++i) {
        ClipboardRecord record =
            makeRecord(QByteArrayLiteral("c") + QByteArray::number(i),
                       QStringLiteral("0123456789"), 1000 + i); // 10 bytes each
        record.sizeBytes = 10;
        m_storage->insertOrUpdate(record);
    }
    // Cap of 55 bytes => keep ~6 of 10 (oldest non-pinned removed).
    QCOMPARE(m_storage->stats().totalBytes, qint64(100));
    m_storage->enforceDiskCap(55);
    QVERIFY(m_storage->stats().totalBytes <= 55);
    QVERIFY(m_storage->stats().entryCount > 0);
}

void TestStorage::maxEntriesCap()
{
    for (int i = 0; i < 10; ++i)
        m_storage->insertOrUpdate(
            makeRecord(QByteArrayLiteral("m") + QByteArray::number(i),
                       QStringLiteral("entry"), 1000 + i));
    QCOMPARE(m_storage->stats().entryCount, qint64(10));

    // Keep only the 3 newest; oldest non-pinned rows go first.
    QCOMPARE(m_storage->enforceMaxEntries(3), 7);
    QCOMPARE(m_storage->stats().entryCount, qint64(3));

    // Pinned entries survive even when the cap is already full.
    const qint64 pinnedId =
        m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("p"), QStringLiteral("pinned"), 100));
    QVERIFY(m_storage->setPinned(pinnedId, true));
    QCOMPARE(m_storage->stats().entryCount, qint64(4));
    QCOMPARE(m_storage->stats().pinnedCount, qint64(1));
    QCOMPARE(m_storage->enforceMaxEntries(3), 1); // drop oldest unpinned
    QCOMPARE(m_storage->stats().entryCount, qint64(3));
    QCOMPARE(m_storage->stats().pinnedCount, qint64(1));

    // Unlimited / invalid caps are no-ops.
    QCOMPARE(m_storage->enforceMaxEntries(0), 0);
    QCOMPARE(m_storage->enforceMaxEntries(-5), 0);
    QCOMPARE(m_storage->stats().entryCount, qint64(3));
}

void TestStorage::touchEntryBump()
{
    const qint64 id = m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("touch"), QStringLiteral("touch me"), 1000));
    QVERIFY(id != 0);

    ClipboardRecord before;
    QVERIFY(m_storage->fetchFull(id, &before));
    QCOMPARE(before.useCount, 0);

    QSignalSpy touchedSpy(m_storage, &StorageManager::entryTouched);
    QTest::qWait(2); // timestamp resolution is milliseconds
    QVERIFY(m_storage->touchEntry(id));
    QCOMPARE(touchedSpy.count(), 1);
    QCOMPARE(touchedSpy.first().first().toLongLong(), id);

    ClipboardRecord after;
    QVERIFY(m_storage->fetchFull(id, &after));
    QVERIFY(after.timestamp > before.timestamp);
    QCOMPARE(after.useCount, before.useCount + 1);

    // Unknown ids fail without emitting.
    QVERIFY(!m_storage->touchEntry(999999));
    QCOMPARE(touchedSpy.count(), 1);
    QVERIFY(!m_storage->touchEntry(0));
    QCOMPARE(touchedSpy.count(), 1);
}

void TestStorage::tagLifecycleAndFilter()
{
    const qint64 e1 = m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("tg1"), QStringLiteral("one"), 1000));
    const qint64 e2 = m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("tg2"), QStringLiteral("two"), 2000));
    const qint64 e3 = m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("tg3"), QStringLiteral("three"), 3000));
    QVERIFY(e1 != 0 && e2 != 0 && e3 != 0);

    QVERIFY(m_storage->addTag(e1, QStringLiteral("work")));
    QVERIFY(m_storage->addTag(e2, QStringLiteral("work")));
    QVERIFY(m_storage->addTag(e2, QStringLiteral("urgent")));

    QCOMPARE(m_storage->tagsForEntry(e1), QStringList{QStringLiteral("work")});
    QCOMPARE(m_storage->tagsForEntry(e2),
             (QStringList{QStringLiteral("urgent"), QStringLiteral("work")}));
    QCOMPARE(m_storage->tagsForEntry(e3), QStringList());

    // Tag names are case-insensitive and unique.
    QVERIFY(m_storage->addTag(e1, QStringLiteral("WORK")));
    QCOMPARE(m_storage->allTags(),
             (QStringList{QStringLiteral("urgent"), QStringLiteral("work")}));
    QCOMPARE(m_storage->tagsForEntry(e1).size(), 1);

    // Tag filters use ALL semantics: an entry must carry every listed tag.
    FilterSpec filter;
    filter.tags = {QStringLiteral("work")};
    QCOMPARE(m_storage->fetchPage(filter, PageCursor{}, 10).size(), 2);
    filter.tags = {QStringLiteral("work"), QStringLiteral("urgent")};
    QCOMPARE(m_storage->fetchPage(filter, PageCursor{}, 10).size(), 1);
    QCOMPARE(m_storage->fetchPage(filter, PageCursor{}, 10).first().id, e2);
    filter.tags = {QStringLiteral("missing")};
    QVERIFY(m_storage->fetchPage(filter, PageCursor{}, 10).isEmpty());

    // Removing the last use of a tag deletes the tag itself.
    QVERIFY(m_storage->removeTag(e2, QStringLiteral("urgent")));
    QCOMPARE(m_storage->allTags(), QStringList{QStringLiteral("work")});

    // Unknown entry ids fail cleanly.
    QVERIFY(!m_storage->addTag(999999, QStringLiteral("work")));
    QVERIFY(!m_storage->removeTag(999999, QStringLiteral("work")));

    // Deleting an entry cascades its tag links.
    QVERIFY(m_storage->remove(e1));
    QCOMPARE(m_storage->tagsForEntry(e1), QStringList());
}

void TestStorage::savedSearchesRoundtrip()
{
    QVERIFY(m_storage->savedSearches().isEmpty());

    FilterSpec filter;
    filter.searchText = QStringLiteral("hello");
    filter.contentType = int(ContentType::Text);
    filter.fromMs = 1000;
    filter.toMs = 2000;
    filter.sourceApp = QStringLiteral("kate");
    filter.pinnedOnly = true;
    filter.groupId = qint64(7);
    filter.tags = {QStringLiteral("work")};
    filter.sortMode = FilterSpec::SortMode::MostUsed;

    const qint64 id = m_storage->addSavedSearch(QStringLiteral("My search"), filter);
    QVERIFY(id != 0);

    const auto searches = m_storage->savedSearches();
    QCOMPARE(searches.size(), 1);
    QCOMPARE(searches.first().id, id);
    QCOMPARE(searches.first().name, QStringLiteral("My search"));
    const FilterSpec loaded = searches.first().filter;
    QCOMPARE(loaded.searchText, filter.searchText);
    QCOMPARE(loaded.contentType, filter.contentType);
    QCOMPARE(loaded.fromMs, filter.fromMs);
    QCOMPARE(loaded.toMs, filter.toMs);
    QCOMPARE(loaded.sourceApp, filter.sourceApp);
    QCOMPARE(loaded.pinnedOnly, filter.pinnedOnly);
    QVERIFY(loaded.groupId.has_value());
    QCOMPARE(loaded.groupId.value(), qint64(7));
    QCOMPARE(loaded.tags, filter.tags);
    QCOMPARE(loaded.sortMode, FilterSpec::SortMode::MostUsed);

    // Re-saving under the same name is a true upsert: same row id, and the
    // name match is case-insensitive.
    FilterSpec updated;
    updated.searchText = QStringLiteral("bye");
    const qint64 replacedId = m_storage->addSavedSearch(QStringLiteral("MY SEARCH"), updated);
    QCOMPARE(replacedId, id);
    QCOMPARE(m_storage->savedSearches().size(), 1);
    QCOMPARE(m_storage->savedSearches().first().id, id);
    QCOMPARE(m_storage->savedSearches().first().filter.searchText, QStringLiteral("bye"));

    QVERIFY(m_storage->removeSavedSearch(replacedId));
    QVERIFY(m_storage->savedSearches().isEmpty());
    QVERIFY(!m_storage->removeSavedSearch(replacedId)); // already gone

    // Empty names are rejected.
    QCOMPARE(m_storage->addSavedSearch(QStringLiteral("   "), filter), qint64(0));
}

void TestStorage::sortModes()
{
    const qint64 a = m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("s1"), QStringLiteral("a"), 1000));
    const qint64 b = m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("s2"), QStringLiteral("b"), 2000));
    const qint64 c = m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("s3"), QStringLiteral("c"), 3000));
    QVERIFY(a != 0 && b != 0 && c != 0);

    // Newest (default): 3000, 2000, 1000.
    auto page = m_storage->fetchPage(FilterSpec{}, PageCursor{}, 10);
    QCOMPARE(page.size(), 3);
    QCOMPARE(page.at(0).timestamp, qint64(3000));
    QCOMPARE(page.at(2).timestamp, qint64(1000));

    // Oldest: reversed, and the keyset cursor continues after the last row.
    FilterSpec oldest;
    oldest.sortMode = FilterSpec::SortMode::Oldest;
    page = m_storage->fetchPage(oldest, PageCursor{}, 2);
    QCOMPARE(page.size(), 2);
    QCOMPARE(page.at(0).timestamp, qint64(1000));
    QCOMPARE(page.at(1).timestamp, qint64(2000));
    PageCursor cursor;
    cursor.valid = true;
    cursor.timestampMs = page.last().timestamp;
    cursor.id = page.last().id;
    page = m_storage->fetchPage(oldest, cursor, 2);
    QCOMPARE(page.size(), 1);
    QCOMPARE(page.at(0).timestamp, qint64(3000));

    // Most used: after touching `c` twice it leads; ties fall back to newest.
    QVERIFY(m_storage->touchEntry(c));
    QTest::qWait(2); // timestamp resolution is milliseconds
    QVERIFY(m_storage->touchEntry(c));
    FilterSpec mostUsed;
    mostUsed.sortMode = FilterSpec::SortMode::MostUsed;
    page = m_storage->fetchPage(mostUsed, PageCursor{}, 10);
    QCOMPARE(page.size(), 3);
    QCOMPARE(page.at(0).id, c);
    QCOMPARE(page.at(1).timestamp, qint64(2000));
    QCOMPARE(page.at(2).timestamp, qint64(1000));

    // Most-used keyset cursor: continue past the touched entry.
    cursor.valid = true;
    cursor.useCount = 2;
    cursor.timestampMs = page.at(0).timestamp;
    cursor.id = page.at(0).id;
    page = m_storage->fetchPage(mostUsed, cursor, 10);
    QCOMPARE(page.size(), 2);
    QCOMPARE(page.at(0).timestamp, qint64(2000));
    QCOMPARE(page.at(1).timestamp, qint64(1000));
}

void TestStorage::fetchAllCoversEveryPageInAllSortModes()
{
    // Regression: with more rows than one internal page (500) the MostUsed
    // cursor dropped useCount, so paging silently stopped after page one.
    const int total = 505;
    for (int i = 0; i < total; ++i)
        m_storage->insertOrUpdate(
            makeRecord(QByteArrayLiteral("page-") + QByteArray::number(i),
                       QStringLiteral("entry %1").arg(i), 1000 + i));
    QCOMPARE(m_storage->stats().entryCount, qint64(total));
    QCOMPARE(m_storage->fetchAll(FilterSpec{}).size(), total);
    // Payloads are fetched per page in one query; every page must survive the
    // round trip with its text intact.
    const auto allFull = m_storage->fetchAllFull(FilterSpec{});
    QCOMPARE(allFull.size(), total);
    QCOMPARE(allFull.first().textData, QStringLiteral("entry 504"));
    QCOMPARE(allFull.constLast().textData, QStringLiteral("entry 0"));

    // The oldest entry is the only one with useCount > 0 after touchEntry.
    const qint64 touched = m_storage->fetchAll(FilterSpec{}).constLast().id;
    QVERIFY(m_storage->touchEntry(touched));

    FilterSpec mostUsed;
    mostUsed.sortMode = FilterSpec::SortMode::MostUsed;
    const auto rows = m_storage->fetchAll(mostUsed);
    QCOMPARE(rows.size(), total);
    QCOMPARE(rows.first().id, touched);
}

void TestStorage::broadFtsPaginationCoversAllSortModes()
{
    // More than kBroadFtsMinMatches rows carry the same search term, so the
    // broad-FTS path (sort-index walk + row-value keyset cursor) serves every
    // page. All three sort modes must still return the whole result set once,
    // in order, across pages, ties included, and with combined filters.
    constexpr int kTotal = 1205;
    constexpr int kPageSize = 113; // odd, non-divisor: exercises partial pages
    QVector<qint64> ids;
    ids.reserve(kTotal);
    const qint64 base = 1700000000000LL;
    QVERIFY(m_storage->beginBulk());
    for (int i = 0; i < kTotal; ++i) {
        ClipboardRecord record = makeRecord(QByteArrayLiteral("broad-") + QByteArray::number(i),
                                            QStringLiteral("needle entry %1 common token").arg(i),
                                            base + (i / 3) * 1000);
        record.sourceApp = (i % 3 == 0) ? QStringLiteral("app-a") : QStringLiteral("app-b");
        const qint64 id = m_storage->insertOrUpdate(record);
        QVERIFY(id > 0);
        ids.append(id);
    }
    QVERIFY(m_storage->endBulk(true));
    // touchEntry bumps the timestamp to now as well, so use counts vary while
    // timestamps stay valid for ordering; the invariants below are checked
    // against the returned rows themselves.
    for (int i = 0; i < kTotal; i += 7)
        QVERIFY(m_storage->touchEntry(ids.at(i)));

    const auto pageAll = [this](const FilterSpec &filter) {
        QVector<ClipboardRecord> all;
        PageCursor cursor;
        bool hasMore = true;
        while (hasMore) {
            const QVector<ClipboardRecord> page =
                m_storage->fetchPage(filter, cursor, kPageSize, &hasMore);
            if (page.isEmpty())
                break;
            all.append(page);
            const ClipboardRecord &last = page.constLast();
            cursor = PageCursor{true, last.timestamp, last.id, last.useCount};
        }
        return all;
    };

    for (const FilterSpec::SortMode mode : {FilterSpec::SortMode::Newest,
                                            FilterSpec::SortMode::Oldest,
                                            FilterSpec::SortMode::MostUsed}) {
        FilterSpec filter;
        filter.searchText = QStringLiteral("needle");
        filter.sortMode = mode;
        const QVector<ClipboardRecord> all = pageAll(filter);
        QCOMPARE(all.size(), kTotal);
        QSet<qint64> unique;
        unique.reserve(kTotal);
        for (const ClipboardRecord &record : all)
            unique.insert(record.id);
        QCOMPARE(unique.size(), kTotal);
        for (int i = 1; i < all.size(); ++i) {
            const ClipboardRecord &prev = all.at(i - 1);
            const ClipboardRecord &cur = all.at(i);
            bool ordered = false;
            switch (mode) {
            case FilterSpec::SortMode::Newest:
                ordered = prev.timestamp > cur.timestamp
                    || (prev.timestamp == cur.timestamp && prev.id > cur.id);
                break;
            case FilterSpec::SortMode::Oldest:
                ordered = prev.timestamp < cur.timestamp
                    || (prev.timestamp == cur.timestamp && prev.id < cur.id);
                break;
            case FilterSpec::SortMode::MostUsed:
                ordered = prev.useCount > cur.useCount
                    || (prev.useCount == cur.useCount
                        && (prev.timestamp > cur.timestamp
                            || (prev.timestamp == cur.timestamp && prev.id > cur.id)));
                break;
            }
            QVERIFY2(ordered, qPrintable(QStringLiteral("sort order broke at row %1").arg(i)));
        }
    }

    // Combined filter on the broad-FTS path: only app-a rows (i % 3 == 0).
    FilterSpec filtered;
    filtered.searchText = QStringLiteral("needle");
    filtered.sourceApp = QStringLiteral("app-a");
    const QVector<ClipboardRecord> filteredRows = pageAll(filtered);
    QCOMPARE(filteredRows.size(), (kTotal + 2) / 3);
    for (const ClipboardRecord &record : filteredRows)
        QCOMPARE(record.sourceApp, QStringLiteral("app-a"));
}

void TestStorage::emitsHistorySignals()
{
    QSignalSpy addedSpy(m_storage, &StorageManager::entryAdded);
    QSignalSpy touchedSpy(m_storage, &StorageManager::entryTouched);

    const qint64 id = m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("signal"), QStringLiteral("signal entry"), 1000));
    QCOMPARE(addedSpy.count(), 1);
    QCOMPARE(touchedSpy.count(), 0);
    QCOMPARE(addedSpy.at(0).at(0).toLongLong(), id);

    const qint64 duplicateId = m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("signal"), QStringLiteral("signal entry"), 2000));
    QCOMPARE(duplicateId, id);
    QCOMPARE(addedSpy.count(), 1);
    QCOMPARE(touchedSpy.count(), 1);
    QCOMPARE(touchedSpy.at(0).at(0).toLongLong(), id);
}

void TestStorage::modelRefreshesOnHistoryChanges()
{
    ClipboardListModel model(m_storage);
    QCOMPARE(model.rowCount(), 0);

    const qint64 id = m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("model"), QStringLiteral("first"), 1000));
    QTRY_COMPARE(model.rowCount(), 1);
    QCOMPARE(model.idAt(0), id);
    QCOMPARE(model.recordAt(0).preview, QStringLiteral("first"));

    m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("model"), QStringLiteral("first"), 2000));
    QTRY_COMPARE(model.rowCount(), 1);
    QCOMPARE(model.recordAt(0).timestamp, qint64(2000));
}

void TestStorage::binaryPayloadAndMetadata()
{
    ClipboardRecord image;
    image.hash = QByteArrayLiteral("image");
    image.type = ContentType::Image;
    image.blobData = QByteArray::fromHex(QByteArrayLiteral("89504e47"));
    image.hasBlob = true;
    image.preview = QStringLiteral("Image 1x1");
    image.sizeBytes = image.blobData.size();
    image.timestamp = 1234;
    image.sourceApp = QStringLiteral("spectacle");
    image.sourceWindow = QStringLiteral("Screenshot");

    const qint64 id = m_storage->insertOrUpdate(image);
    QVERIFY(id > 0);
    QCOMPARE(m_storage->stats().imageCount, qint64(1));

    const auto summary = m_storage->fetchPage(FilterSpec{}, {}, 10);
    QCOMPARE(summary.size(), 1);
    QVERIFY(summary.first().hasBlob);

    ClipboardRecord full;
    QVERIFY(m_storage->fetchFull(id, &full));
    QCOMPARE(full.type, ContentType::Image);
    QCOMPARE(full.blobData, image.blobData);
    QCOMPARE(full.sourceApp, image.sourceApp);
    QCOMPARE(full.sourceWindow, image.sourceWindow);
}

void TestStorage::searchEscapesLikeCharacters()
{
    m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("percent"), QStringLiteral("literal % marker"), 1000));
    m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("underscore"), QStringLiteral("literal _ marker"), 2000));
    m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("slash"), QStringLiteral("literal \\ marker"), 3000));

    FilterSpec filter;
    filter.searchText = QStringLiteral("%");
    QCOMPARE(m_storage->fetchPage(filter, {}, 10).size(), 1);
    filter.searchText = QStringLiteral("_");
    QCOMPARE(m_storage->fetchPage(filter, {}, 10).size(), 1);
    filter.searchText = QStringLiteral("\\");
    QCOMPARE(m_storage->fetchPage(filter, {}, 10).size(), 1);
}

void TestStorage::diskCapPreservesPinnedEntries()
{
    ClipboardRecord pinned = makeRecord(QByteArrayLiteral("pinned"), QStringLiteral("1234567890"), 1000);
    pinned.sizeBytes = 10;
    const qint64 pinnedId = m_storage->insertOrUpdate(pinned);
    QVERIFY(m_storage->setPinned(pinnedId, true));

    for (int i = 0; i < 2; ++i) {
        ClipboardRecord record = makeRecord(QByteArrayLiteral("cap-") + QByteArray::number(i),
                                            QStringLiteral("1234567890"), 2000 + i);
        record.sizeBytes = 10;
        m_storage->insertOrUpdate(record);
    }

    m_storage->enforceDiskCap(15);
    QVERIFY(m_storage->stats().totalBytes <= 15);
    ClipboardRecord full;
    QVERIFY(m_storage->fetchFull(pinnedId, &full));
    QVERIFY(full.pinned);
}

void TestStorage::sensitiveFilterAndStats()
{
    ClipboardRecord normal =
        makeRecord(QByteArrayLiteral("s-normal"), QStringLiteral("nothing secret"), 1000);
    m_storage->insertOrUpdate(normal);

    ClipboardRecord secret = makeRecord(QByteArrayLiteral("s-secret"), QStringLiteral("password=hunter2"), 2000);
    secret.sensitive = true;
    m_storage->insertOrUpdate(secret);

    QCOMPARE(m_storage->stats().sensitiveCount, qint64(1));

    FilterSpec filter;
    QCOMPARE(m_storage->fetchPage(filter, {}, 10).size(), 2);
    filter.sensitiveOnly = true;
    const auto page = m_storage->fetchPage(filter, {}, 10);
    QCOMPARE(page.size(), 1);
    QVERIFY(page.first().sensitive);
    QVERIFY(!filter.isTrivial());
}

void TestStorage::expireRules()
{
    const qint64 oldText = m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("e-text"), QStringLiteral("old text"), 1000));
    ClipboardRecord oldImage;
    oldImage.hash = QByteArrayLiteral("e-image");
    oldImage.type = ContentType::Image;
    oldImage.blobData = QByteArrayLiteral("PNG");
    oldImage.hasBlob = true;
    oldImage.preview = QStringLiteral("Image");
    oldImage.timestamp = 2000;
    oldImage.sourceApp = QStringLiteral("spectacle");
    m_storage->insertOrUpdate(oldImage);

    ClipboardRecord pinned = makeRecord(QByteArrayLiteral("e-pinned"), QStringLiteral("keep pinned"), 3000);
    const qint64 pinnedId = m_storage->insertOrUpdate(pinned);
    QVERIFY(m_storage->setPinned(pinnedId, true));

    m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("e-new"), QStringLiteral("fresh"), 90000));

    QCOMPARE(m_storage->stats().entryCount, qint64(4));

    // Expire everything older than 50s, keep pinned.
    QCOMPARE(m_storage->expireEntries(50000, -1, QString(), true), 2);
    QCOMPARE(m_storage->stats().entryCount, qint64(2));
    ClipboardRecord gone;
    QVERIFY(!m_storage->fetchFull(oldText, &gone)); // row expired

    // Only images older than 50s from spectacle*.
    ClipboardRecord oldSpectacle;
    oldSpectacle.hash = QByteArrayLiteral("e-old-spec");
    oldSpectacle.type = ContentType::Image;
    oldSpectacle.timestamp = 4000;
    oldSpectacle.sourceApp = QStringLiteral("spectacle");
    oldSpectacle.preview = QStringLiteral("Image");
    m_storage->insertOrUpdate(oldSpectacle);
    ClipboardRecord oldFirefox;
    oldFirefox.hash = QByteArrayLiteral("e-old-fx");
    oldFirefox.type = ContentType::Image;
    oldFirefox.timestamp = 4500;
    oldFirefox.sourceApp = QStringLiteral("firefox");
    oldFirefox.preview = QStringLiteral("Image");
    m_storage->insertOrUpdate(oldFirefox);
    ClipboardRecord freshImage;
    freshImage.hash = QByteArrayLiteral("e-fresh-img");
    freshImage.type = ContentType::Image;
    freshImage.timestamp = 60000;
    freshImage.sourceApp = QStringLiteral("spectacle");
    freshImage.preview = QStringLiteral("Image");
    m_storage->insertOrUpdate(freshImage);
    QCOMPARE(m_storage->stats().entryCount, qint64(5));

    // Only the old spectacle image qualifies: type and app wildcard both apply.
    QCOMPARE(m_storage->expireEntries(50000, int(ContentType::Image), QStringLiteral("spectacle*"), true), 1);

    // keepPinned=false also removes old pinned rows (and the old firefox image).
    QCOMPARE(m_storage->expireEntries(50000, -1, QString(), false), 2);
    ClipboardRecord full;
    QVERIFY(!m_storage->fetchFull(pinnedId, &full));
    QCOMPARE(m_storage->stats().entryCount, qint64(2)); // fresh text + fresh image
}

void TestStorage::bulkRemovalAndSignal()
{
    const qint64 id1 = m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("b1"), QStringLiteral("bulk 1"), 1000));
    const qint64 id2 = m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("b2"), QStringLiteral("bulk 2"), 2000));
    const qint64 id3 = m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("b3"), QStringLiteral("bulk 3"), 3000));
    QCOMPARE(m_storage->stats().entryCount, qint64(3));

    QSignalSpy spy(m_storage, &IClipboardStorage::entriesRemoved);

    // Remove empty list is no-op
    QCOMPARE(m_storage->removeEntries({}), 0);
    QCOMPARE(spy.count(), 0);

    // Bulk remove id1 and id3 plus one id that does not exist: the signal
    // reports only the rows that were actually deleted.
    const int removed = m_storage->removeEntries({id1, id3, 99999});
    QCOMPARE(removed, 2);
    QCOMPARE(m_storage->stats().entryCount, qint64(1));
    QCOMPARE(spy.count(), 1);

    const QList<qint64> removedIds = spy.first().at(0).value<QList<qint64>>();
    QCOMPARE(removedIds.size(), 2);
    QVERIFY(removedIds.contains(id1));
    QVERIFY(removedIds.contains(id3));

    ClipboardRecord rec;
    QVERIFY(!m_storage->fetchFull(id1, &rec));
    QVERIFY(m_storage->fetchFull(id2, &rec));
    QVERIFY(!m_storage->fetchFull(id3, &rec));
}

void TestStorage::clearHistorySelectiveAndTotal()
{
    const qint64 unpinned1 = m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("u1"), QStringLiteral("unpinned 1"), 1000));
    const qint64 unpinned2 = m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("u2"), QStringLiteral("unpinned 2"), 2000));
    const qint64 pinned1 = m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("p1"), QStringLiteral("pinned 1"), 3000));
    m_storage->setPinned(pinned1, true);

    QCOMPARE(m_storage->stats().entryCount, qint64(3));
    QCOMPARE(m_storage->stats().pinnedCount, qint64(1));

    QSignalSpy resetSpy(m_storage, &IClipboardStorage::storageReset);
    QSignalSpy removedSpy(m_storage, &IClipboardStorage::entriesRemoved);

    // Clear without including pinned
    const int removedUnpinned = m_storage->clearHistory(false);
    QCOMPARE(removedUnpinned, 2);
    QCOMPARE(m_storage->stats().entryCount, qint64(1));
    QCOMPARE(m_storage->stats().pinnedCount, qint64(1));
    QCOMPARE(resetSpy.count(), 1);
    QCOMPARE(removedSpy.count(), 1);
    const QList<qint64> clearedIds = removedSpy.first().at(0).value<QList<qint64>>();
    QCOMPARE(clearedIds.size(), 2);
    QVERIFY(clearedIds.contains(unpinned1));
    QVERIFY(clearedIds.contains(unpinned2));

    ClipboardRecord rec;
    QVERIFY(!m_storage->fetchFull(unpinned1, &rec));
    QVERIFY(!m_storage->fetchFull(unpinned2, &rec));
    QVERIFY(m_storage->fetchFull(pinned1, &rec));

    // Clear including pinned
    const int removedAll = m_storage->clearHistory(true);
    QCOMPARE(removedAll, 1);
    QCOMPARE(m_storage->stats().entryCount, qint64(0));
    QCOMPARE(resetSpy.count(), 2);
    QVERIFY(!m_storage->fetchFull(pinned1, &rec));
}

void TestStorage::ocrTextStorageAndStats()
{
    ClipboardRecord image;
    image.hash = QByteArrayLiteral("ocr_stats");
    image.type = ContentType::Image;
    image.blobData = QByteArrayLiteral("imgdata");
    image.hasBlob = true;
    image.preview = QStringLiteral("Image");
    image.timestamp = 1000;

    const qint64 id = m_storage->insertOrUpdate(image);
    QVERIFY(id > 0);
    QCOMPARE(m_storage->stats().imageCount, qint64(1));
    QCOMPARE(m_storage->stats().ocrCount, qint64(0));

    // Set OCR text
    QVERIFY(m_storage->setOcrText(id, QStringLiteral("Extracted text from image")));
    QCOMPARE(m_storage->stats().ocrCount, qint64(1));

    ClipboardRecord full;
    QVERIFY(m_storage->fetchFull(id, &full));
    QCOMPARE(full.ocrText, QStringLiteral("Extracted text from image"));

    // Setting OCR text on non-existent entry returns false
    QVERIFY(!m_storage->setOcrText(99999, QStringLiteral("none")));
}

void TestStorage::sourceAppsDistinctListing()
{
    ClipboardRecord r1 = makeRecord(QByteArrayLiteral("s1"), QStringLiteral("t1"), 1000);
    r1.sourceApp = QStringLiteral("Kate");
    m_storage->insertOrUpdate(r1);

    ClipboardRecord r2 = makeRecord(QByteArrayLiteral("s2"), QStringLiteral("t2"), 2000);
    r2.sourceApp = QStringLiteral("firefox");
    m_storage->insertOrUpdate(r2);

    ClipboardRecord r3 = makeRecord(QByteArrayLiteral("s3"), QStringLiteral("t3"), 3000);
    r3.sourceApp = QStringLiteral("kate"); // case insensitive duplicate
    m_storage->insertOrUpdate(r3);

    ClipboardRecord r4 = makeRecord(QByteArrayLiteral("s4"), QStringLiteral("t4"), 4000);
    r4.sourceApp = QString(); // empty source app
    m_storage->insertOrUpdate(r4);

    const QStringList apps = m_storage->sourceApps();
    QVERIFY(!apps.contains(QString()));
    // Ordered by COLLATE NOCASE
    QVERIFY(apps.contains(QStringLiteral("firefox"), Qt::CaseInsensitive));
    QVERIFY(apps.contains(QStringLiteral("kate"), Qt::CaseInsensitive));
}

void TestStorage::rejectsInvalidRequests()
{
    bool hasMore = true;
    QVERIFY(m_storage->fetchPage(FilterSpec{}, {}, 0, &hasMore).isEmpty());
    QVERIFY(!hasMore);
    hasMore = true;
    QVERIFY(m_storage->fetchPage(FilterSpec{}, {}, -1, &hasMore).isEmpty());
    QVERIFY(!hasMore);

    ClipboardRecord record;
    QVERIFY(!m_storage->fetchFull(99999, &record));
    QVERIFY(!m_storage->fetchFull(99999, nullptr));
    QVERIFY(!m_storage->remove(99999));
    QVERIFY(!m_storage->setPinned(99999, true));
    QVERIFY(!m_storage->setOcrText(99999, QStringLiteral("missing")));
    QCOMPARE(m_storage->removeEntries({99999}), 0);
    QCOMPARE(m_storage->expireEntries(0, -1, QString(), true), 0);
    QCOMPARE(m_storage->expireEntries(-1, -1, QString(), false), 0);
    QCOMPARE(m_storage->enforceDiskCap(0), 0);
    QCOMPARE(m_storage->enforceDiskCap(-1), 0);
}

void TestStorage::clampsPageLimitAndReportsRegexRejection()
{
    for (int i = 0; i < 600; ++i)
        m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("cap-") + QByteArray::number(i),
                                            QStringLiteral("entry %1").arg(i), 1000 + i));

    bool hasMore = false;
    bool incomplete = false;
    const auto page = m_storage->fetchPage(FilterSpec{}, {}, 1000, &hasMore, &incomplete);
    QCOMPARE(page.size(), 500); // kMaxPageLimit: a single page stays bounded
    QVERIFY(hasMore);
    QVERIFY(!incomplete);

    PageCursor cursor{true, page.last().timestamp, page.last().id, page.last().useCount};
    const auto rest = m_storage->fetchPage(FilterSpec{}, cursor, 1000, &hasMore, &incomplete);
    QCOMPARE(rest.size(), 100);
    QVERIFY(!hasMore);

    // An invalid or over-long regex must not masquerade as an empty result.
    FilterSpec invalid;
    invalid.regexText = QStringLiteral("(");
    incomplete = false;
    hasMore = false;
    QVERIFY(m_storage->fetchPage(invalid, {}, 10, &hasMore, &incomplete).isEmpty());
    QVERIFY(incomplete);

    FilterSpec tooLong;
    tooLong.regexText = QString(201, QLatin1Char('a'));
    incomplete = false;
    QVERIFY(m_storage->fetchPage(tooLong, {}, 10, &hasMore, &incomplete).isEmpty());
    QVERIFY(incomplete);
}

void TestStorage::appliesInclusiveTimeBoundsAndCombinedFilters()
{
    ClipboardRecord before = makeRecord(QByteArrayLiteral("bounds-before"), QStringLiteral("before"), 1000);
    m_storage->insertOrUpdate(before);

    ClipboardRecord matching = makeRecord(QByteArrayLiteral("bounds-match"), QStringLiteral("matching"), 2000);
    matching.pinned = true;
    matching.sensitive = true;
    m_storage->insertOrUpdate(matching);

    ClipboardRecord different = makeRecord(QByteArrayLiteral("bounds-different"), QStringLiteral("different"), 3000);
    different.type = ContentType::Image;
    different.sourceApp = QStringLiteral("other-app");
    m_storage->insertOrUpdate(different);

    FilterSpec filter;
    filter.fromMs = 2000;
    filter.toMs = 2000;
    filter.contentType = int(ContentType::Text);
    filter.sourceApp = QStringLiteral("tester");
    filter.pinnedOnly = true;
    filter.sensitiveOnly = true;

    const auto page = m_storage->fetchPage(filter, {}, 10);
    QCOMPARE(page.size(), 1);
    QCOMPARE(page.first().preview, QStringLiteral("matching"));
    QVERIFY(!filter.isTrivial());
}

void TestStorage::paginatesEntriesWithEqualTimestamps()
{
    const qint64 first = m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("same-time-1"), QStringLiteral("one"), 5000));
    const qint64 second = m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("same-time-2"), QStringLiteral("two"), 5000));
    const qint64 third = m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("same-time-3"), QStringLiteral("three"), 5000));

    bool hasMore = false;
    const auto firstPage = m_storage->fetchPage(FilterSpec{}, {}, 2, &hasMore);
    QCOMPARE(firstPage.size(), 2);
    QVERIFY(hasMore);
    QCOMPARE(firstPage.at(0).id, third);
    QCOMPARE(firstPage.at(1).id, second);

    const PageCursor cursor{true, firstPage.last().timestamp, firstPage.last().id};
    const auto secondPage = m_storage->fetchPage(FilterSpec{}, cursor, 2, &hasMore);
    QCOMPARE(secondPage.size(), 1);
    QVERIFY(!hasMore);
    QCOMPARE(secondPage.first().id, first);
}

void TestStorage::clearsOcrTextAndReturnsFullPayloads()
{
    ClipboardRecord record = makeRecord(QByteArrayLiteral("full-payload"), QStringLiteral("full text"), 1000);
    const qint64 id = m_storage->insertOrUpdate(record);
    QVERIFY(m_storage->setOcrText(id, QStringLiteral("recognized")));
    QCOMPARE(m_storage->stats().ocrCount, qint64(1));

    QVERIFY(m_storage->setOcrText(id, QString()));
    QCOMPARE(m_storage->stats().ocrCount, qint64(0));

    ClipboardRecord full;
    QVERIFY(m_storage->fetchFull(id, &full));
    QCOMPARE(full.textData, QStringLiteral("full text"));
    QCOMPARE(full.ocrText, QString());

    const auto allFull = m_storage->fetchAllFull(FilterSpec{});
    QCOMPARE(allFull.size(), 1);
    QCOMPARE(allFull.first().id, id);
    QCOMPARE(allFull.first().textData, QStringLiteral("full text"));
}

void TestStorage::softDeleteMovesRowsToTrashWithExactRestore()
{
    // U11: soft-delete removes rows from history (invisible to queries and
    // stats) while the trash buffer keeps them for an exact-ID restore.
    const qint64 keep =
        m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("t-keep"), QStringLiteral("stay"), 1000));
    const qint64 doomed =
        m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("t-gone"), QStringLiteral("go"), 2000));
    QVERIFY(keep > 0 && doomed > 0);

    QCOMPARE(m_storage->softDeleteEntries({}), QList<qint64>{});
    QCOMPARE(m_storage->softDeleteEntries({doomed, 99999}), QList<qint64>({doomed}));
    QCOMPARE(m_storage->stats().entryCount, qint64(1));
    QCOMPARE(m_storage->trashCount(), 1);
    ClipboardRecord gone;
    QVERIFY(!m_storage->fetchFull(doomed, &gone)); // gone from history...
    QVERIFY(m_storage->fetchFull(keep, &gone)); // ...but the survivor is intact

    QCOMPARE(m_storage->restoreTrashEntries({}), 0);
    QCOMPARE(m_storage->restoreTrashEntries({doomed}), 1);
    QCOMPARE(m_storage->stats().entryCount, qint64(2));
    QCOMPARE(m_storage->trashCount(), 0);
    QVERIFY(m_storage->fetchFull(doomed, &gone));
    QCOMPARE(gone.textData, QStringLiteral("go"));
    QCOMPARE(gone.timestamp, qint64(2000)); // same row back, not a re-insert
    QCOMPARE(m_storage->restoreTrashEntries({doomed}), 0); // already restored
}

void TestStorage::softDeletePreservesTagsGroupsAndPayloads()
{
    // Links and payloads (blob, pin, use-count, OCR) must survive the round
    // trip — that is what makes trash restore exact where re-insert was lossy.
    ClipboardRecord image;
    image.hash = QByteArrayLiteral("t-img");
    image.type = ContentType::Image;
    image.blobData = QByteArrayLiteral("PNGDATA");
    image.hasBlob = true;
    image.timestamp = 5000;
    image.preview = QStringLiteral("Image 10x10");
    image.sizeBytes = image.blobData.size();
    image.sourceApp = QStringLiteral("spectacle");
    const qint64 id = m_storage->insertOrUpdate(image);
    QVERIFY(id > 0);
    QVERIFY(m_storage->addTag(id, QStringLiteral("proj")));
    QVERIFY(m_storage->setPinned(id, true));
    QVERIFY(m_storage->setOcrText(id, QStringLiteral("recognized")));
    QVERIFY(m_storage->touchEntry(id)); // use_count 1, timestamp moves to now
    BookmarkManager bookmarks(m_storage->database());
    const qint64 gid = bookmarks.createGroup(QStringLiteral("Work"));
    QVERIFY(gid != 0);
    QVERIFY(bookmarks.assignEntry(id, gid));

    ClipboardRecord before;
    QVERIFY(m_storage->fetchFull(id, &before));
    QCOMPARE(m_storage->softDeleteEntries({id}), QList<qint64>({id}));
    QCOMPARE(m_storage->restoreTrashEntries({id}), 1);

    ClipboardRecord after;
    QVERIFY(m_storage->fetchFull(id, &after));
    QCOMPARE(after.blobData, QByteArrayLiteral("PNGDATA"));
    QVERIFY(after.hasBlob);
    QVERIFY(after.pinned);
    QCOMPARE(after.useCount, before.useCount);
    QCOMPARE(after.timestamp, before.timestamp);
    QCOMPARE(after.ocrText, QStringLiteral("recognized"));
    QCOMPARE(after.sourceApp, QStringLiteral("spectacle"));
    QCOMPARE(m_storage->tagsForEntry(id), QStringList({QStringLiteral("proj")}));
    QCOMPARE(bookmarks.groupIdsForEntry(id), QList<qint64>({gid}));
}

void TestStorage::restoreMergesRowsWhoseHashWentLive()
{
    // Re-capture the trashed hash as a new row, then Undo. The current row
    // remains unique while recoverable metadata and links move across.
    ClipboardRecord old =
        makeRecord(QByteArrayLiteral("t-dup"), QStringLiteral("same"), 1000);
    old.sensitive = true;
    const qint64 oldId = m_storage->insertOrUpdate(old);
    QVERIFY(m_storage->setPinned(oldId, true));
    QVERIFY(m_storage->setOcrText(oldId, QStringLiteral("recognized before delete")));
    QVERIFY(m_storage->touchEntry(oldId));
    QVERIFY(m_storage->addTag(oldId, QStringLiteral("restored-tag")));
    BookmarkManager bookmarks(m_storage->database());
    const qint64 groupId = bookmarks.createGroup(QStringLiteral("Restored group"));
    QVERIFY(groupId > 0);
    QVERIFY(bookmarks.assignEntry(oldId, groupId));
    QCOMPARE(m_storage->softDeleteEntries({oldId}), QList<qint64>({oldId}));
    const qint64 newId =
        m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("t-dup"), QStringLiteral("same"), 2000));
    QVERIFY(newId != oldId);
    QCOMPARE(m_storage->restoreTrashEntries({oldId}), 0);
    QCOMPARE(m_storage->stats().entryCount, qint64(1));
    QCOMPARE(m_storage->trashCount(), 0);
    ClipboardRecord live;
    QVERIFY(m_storage->fetchFull(newId, &live));
    QCOMPARE(live.textData, QStringLiteral("same"));
    QVERIFY(live.pinned);
    QVERIFY(live.sensitive);
    QCOMPARE(live.useCount, 1);
    QCOMPARE(live.ocrText, QStringLiteral("recognized before delete"));
    QCOMPARE(m_storage->tagsForEntry(newId), QStringList{QStringLiteral("restored-tag")});
    QCOMPARE(bookmarks.groupIdsForEntry(newId), QList<qint64>{groupId});
}

void TestStorage::purgeTrashRespectsAgeBound()
{
    const qint64 id =
        m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("t-purge"), QStringLiteral("x"), 1000));
    QCOMPARE(m_storage->softDeleteEntries({id}), QList<qint64>({id}));
    QCOMPARE(m_storage->purgeTrash(0), 0); // trashed_ms is epoch-ms, never <= 0
    QCOMPARE(m_storage->trashCount(), 1);
    QCOMPARE(m_storage->purgeTrash(QDateTime::currentMSecsSinceEpoch() + 1000), 1);
    QCOMPARE(m_storage->trashCount(), 0);
    QCOMPARE(m_storage->restoreTrashEntries({id}), 0); // purged: nothing to restore
    QCOMPARE(m_storage->stats().entryCount, qint64(0));
}

void TestStorage::softClearHistoryKeepsPinned()
{
    m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("t-c1"), QStringLiteral("one"), 1000));
    m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("t-c2"), QStringLiteral("two"), 2000));
    const qint64 pinnedId =
        m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("t-c3"), QStringLiteral("three"), 3000));
    QVERIFY(m_storage->setPinned(pinnedId, true));

    const QList<qint64> trashed = m_storage->softClearHistory(false);
    QCOMPARE(trashed.size(), 2);
    QVERIFY(!trashed.contains(pinnedId));
    QCOMPARE(m_storage->stats().entryCount, qint64(1));
    QCOMPARE(m_storage->trashCount(), 2);
    QCOMPARE(m_storage->restoreTrashEntries(trashed), 2);
    QCOMPARE(m_storage->stats().entryCount, qint64(3));
}

void TestStorage::expireEntriesToTrashSweepsRestorably()
{
    // The scheduler's variant: victims leave history but stay restorable,
    // while the hard expireEntries path is unchanged for its callers.
    const qint64 oldId =
        m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("t-old"), QStringLiteral("old"), 1000));
    m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("t-new"), QStringLiteral("new"),
                                         QDateTime::currentMSecsSinceEpoch()));
    const QList<qint64> swept = m_storage->expireEntriesToTrash(50000, -1, QString(), true);
    QCOMPARE(swept, QList<qint64>({oldId}));
    QCOMPARE(m_storage->stats().entryCount, qint64(1));
    ClipboardRecord gone;
    QVERIFY(!m_storage->fetchFull(oldId, &gone));
    QCOMPARE(m_storage->restoreTrashEntries(swept), 1);
    QCOMPARE(m_storage->stats().entryCount, qint64(2));
    QVERIFY(m_storage->fetchFull(oldId, &gone));
}

void TestStorage::trashEmitsViewSignals()
{
    // Views stay live: precise removal on delete, full reload on restore.
    const qint64 id =
        m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("t-sig"), QStringLiteral("s"), 1000));
    QSignalSpy removedSpy(m_storage, &StorageManager::entriesRemoved);
    QCOMPARE(m_storage->softDeleteEntries({id}), QList<qint64>({id}));
    QCOMPARE(removedSpy.count(), 1);
    QCOMPARE(removedSpy.at(0).at(0).value<QList<qint64>>(), QList<qint64>({id}));

    QSignalSpy resetSpy(m_storage, &StorageManager::storageReset);
    QCOMPARE(m_storage->restoreTrashEntries({id}), 1);
    QCOMPARE(resetSpy.count(), 1);
}

void TestStorage::legacyDatabaseGainsTrashTables()
{
    // Additive migration: a database written before the trash tables existed
    // gains them on open, and soft-delete works on it right away.
    const QString path = m_dir.filePath(QStringLiteral("legacy.db"));
    delete m_storage;
    m_storage = nullptr;
    {
        StorageManager first(path);
        QVERIFY(first.insertOrUpdate(makeRecord(QByteArrayLiteral("t-leg"), QStringLiteral("l"), 1000))
                > 0);
    } // closed: connection released with the instance
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                    QStringLiteral("legacy-drop"));
        db.setDatabaseName(path);
        QVERIFY(db.open());
        QSqlQuery query(db);
        QVERIFY(query.exec(QStringLiteral("DROP TABLE IF EXISTS trash_entry_tags")));
        QVERIFY(query.exec(QStringLiteral("DROP TABLE IF EXISTS trash_entry_groups")));
        QVERIFY(query.exec(QStringLiteral("DROP TABLE IF EXISTS trash_entries")));
        db.close();
        db = QSqlDatabase(); // release the handle before removing the connection
        QSqlDatabase::removeDatabase(QStringLiteral("legacy-drop"));
    }
    m_storage = new StorageManager(path);
    QCOMPARE(m_storage->stats().entryCount, qint64(1)); // legacy rows intact
    bool hasMore = false;
    const auto page = m_storage->fetchPage(FilterSpec{}, {}, 10, &hasMore);
    QVERIFY(!page.isEmpty());
    QCOMPARE(m_storage->softDeleteEntries({page.first().id}), QList<qint64>({page.first().id}));
    QCOMPARE(m_storage->trashCount(), 1);
    QCOMPARE(m_storage->restoreTrashEntries({page.first().id}), 1);
    QCOMPARE(m_storage->stats().entryCount, qint64(1));
}

void TestStorage::dedupKeepsBlobWhenPayloadMissing()
{
    ClipboardRecord image;
    image.hash = QByteArrayLiteral("retouch-image");
    image.type = ContentType::Image;
    image.blobData = QByteArray::fromHex(QByteArrayLiteral("89504e470d0a1a0a"));
    image.hasBlob = true;
    image.textData = QStringLiteral("/tmp/shot.png");
    image.preview = QStringLiteral("Screenshot");
    image.sizeBytes = image.blobData.size();
    image.timestamp = 1000;
    image.ocrText = QStringLiteral("INVOICE 42");

    const qint64 id = m_storage->insertOrUpdate(image);
    QVERIFY(id > 0);

    // A repeat copy of the same image can arrive without the binary payload
    // (e.g. a text-only re-capture). It must refresh the text but never erase
    // the stored PNG or its OCR text.
    ClipboardRecord again = image;
    again.hasBlob = false;
    again.blobData.clear();
    again.textData = QStringLiteral("new text only");
    again.ocrText.clear();
    again.timestamp = 2000;
    bool updated = false;
    QCOMPARE(m_storage->insertOrUpdate(again, &updated), id);
    QVERIFY(updated);

    ClipboardRecord full;
    QVERIFY(m_storage->fetchFull(id, &full));
    QCOMPARE(full.blobData, image.blobData);
    QVERIFY(full.hasBlob);
    QCOMPARE(full.textData, QStringLiteral("new text only"));
    QCOMPARE(full.ocrText, QStringLiteral("INVOICE 42"));
    QCOMPARE(m_storage->stats().entryCount, qint64(1));

    // A copy that claims a payload but carries no bytes is payload-less too.
    ClipboardRecord emptyPayload = image;
    emptyPayload.hasBlob = true;
    emptyPayload.blobData.clear();
    emptyPayload.textData = QStringLiteral("empty payload");
    emptyPayload.timestamp = 3000;
    QCOMPARE(m_storage->insertOrUpdate(emptyPayload), id);
    QVERIFY(m_storage->fetchFull(id, &full));
    QCOMPARE(full.blobData, image.blobData);
    QCOMPARE(full.textData, QStringLiteral("empty payload"));
}

void TestStorage::freshInsertCarriesOcrText()
{
    // OCR is attached at capture time for some paths; a fresh INSERT must
    // store it in the same statement instead of relying on a later setOcrText.
    ClipboardRecord record = makeRecord(QByteArrayLiteral("ocr-on-insert"),
                                        QStringLiteral("scanned"), 1000);
    record.ocrText = QStringLiteral("recognized on capture");

    const qint64 id = m_storage->insertOrUpdate(record);
    QVERIFY(id > 0);

    ClipboardRecord full;
    QVERIFY(m_storage->fetchFull(id, &full));
    QCOMPARE(full.ocrText, QStringLiteral("recognized on capture"));
    QCOMPARE(m_storage->stats().ocrCount, qint64(1));

    FilterSpec filter;
    filter.hasOcrOnly = true;
    QCOMPARE(m_storage->fetchPage(filter, {}, 10).size(), 1);
}

void TestStorage::sensitiveFlagNeverDowngradedByDedup()
{
    ClipboardRecord r = makeRecord(QByteArrayLiteral("sens-hash"),
                                   QStringLiteral("flagged secret"), 1000);
    r.sensitive = true;
    const qint64 id = m_storage->insertOrUpdate(r);
    QVERIFY(id > 0);

    ClipboardRecord unflagged = makeRecord(QByteArrayLiteral("sens-hash"),
                                           QStringLiteral("flagged secret"), 2000);
    unflagged.sensitive = false;
    bool updated = false;
    QCOMPARE(m_storage->insertOrUpdate(unflagged, &updated), id);
    QVERIFY(updated);

    ClipboardRecord full;
    QVERIFY(m_storage->fetchFull(id, &full));
    QVERIFY2(full.sensitive, "a later unflagged copy must never clear sensitive=1 on dedup");
}

void TestStorage::bulkInnerRollbackPreventsStandalonePartialCommits()
{
    for (int i = 0; i < 3; ++i)
        QVERIFY(m_storage->insertOrUpdate(makeRecord(
            QByteArrayLiteral("base-") + QByteArray::number(i),
            QStringLiteral("baseline %1").arg(i), 100 + i)) > 0);

    QSqlQuery trigger(m_storage->database());
    QVERIFY(trigger.exec(QStringLiteral(
        "CREATE TRIGGER block_bad BEFORE INSERT ON entries"
        " WHEN NEW.content_hash = 'bad-hash' BEGIN SELECT RAISE(ABORT, 'blocked'); END")));

    // Inner insert failure rolls back the whole SQLite transaction. Later
    // inserts inside the same bulk must fail fast (not open standalone
    // auto-commit transactions), and endBulk(true) must report failure.
    QVERIFY(m_storage->beginBulk());
    QVERIFY(m_storage->insertOrUpdate(
                makeRecord(QByteArrayLiteral("good-1"), QStringLiteral("good one"), 200)) > 0);
    QCOMPARE(m_storage->insertOrUpdate(
                 makeRecord(QByteArrayLiteral("bad-hash"), QStringLiteral("bad"), 201)),
             qint64(0));
    QVERIFY(m_storage->bulkAborted());
    QCOMPARE(m_storage->insertOrUpdate(
                 makeRecord(QByteArrayLiteral("good-2"), QStringLiteral("good two"), 202)),
             qint64(0));
    QVERIFY(!m_storage->endBulk(true));
    QCOMPARE(m_storage->stats().entryCount, qint64(3));
    for (const ClipboardRecord &row : m_storage->fetchAll(FilterSpec{})) {
        QVERIFY(row.hash != QByteArrayLiteral("good-1"));
        QVERIFY(row.hash != QByteArrayLiteral("good-2"));
        QVERIFY(row.hash != QByteArrayLiteral("bad-hash"));
    }

    // Connection must not be left inside a leaked open transaction: new
    // writes and a subsequent cancel both work cleanly afterwards.
    QVERIFY(m_storage->insertOrUpdate(
                makeRecord(QByteArrayLiteral("after"), QStringLiteral("after recovery"), 300)) > 0);
    QCOMPARE(m_storage->stats().entryCount, qint64(4));

    QVERIFY(m_storage->beginBulk());
    QVERIFY(m_storage->insertOrUpdate(
                makeRecord(QByteArrayLiteral("cancel-1"), QStringLiteral("cancel me"), 301)) > 0);
    QCOMPARE(m_storage->insertOrUpdate(
                 makeRecord(QByteArrayLiteral("bad-hash"), QStringLiteral("bad"), 302)),
             qint64(0));
    QVERIFY(m_storage->endBulk(false));
    QCOMPARE(m_storage->stats().entryCount, qint64(4));

    QVERIFY(trigger.exec(QStringLiteral("DROP TRIGGER block_bad")));
}

void TestStorage::regexSearchTimeBudgetBoundsPathologicalPattern()
{
    for (int i = 0; i < 300; ++i) {
        QString text(3000, QLatin1Char('a'));
        text += QLatin1Char('!');
        text += QString::number(i);
        QVERIFY(m_storage->insertOrUpdate(
                    makeRecord(QByteArrayLiteral("re-") + QByteArray::number(i), text, 1000 + i)) > 0);
    }
    QVERIFY(m_storage->insertOrUpdate(makeRecord(
                QByteArrayLiteral("needle-0"), QStringLiteral("needle-row-0"), 5000)) > 0);

    FilterSpec evil;
    evil.regexText = QStringLiteral("(a+)+$");
    evil.searchScope = FilterSpec::SearchScope::FullText;
    bool incomplete = false;
    bool hasMore = false;
    QElapsedTimer timer;
    timer.start();
    m_storage->fetchPage(evil, {}, 50, &hasMore, &incomplete);
    const qint64 ms = timer.elapsed();
    QVERIFY2(incomplete, "regex time-budget cutoff must set regexIncomplete=true");
    QVERIFY2(ms < 4000, qPrintable(QStringLiteral("pathological regex page took %1 ms").arg(ms)));

    FilterSpec normal;
    normal.regexText = QStringLiteral("^needle-row-");
    normal.searchScope = FilterSpec::SearchScope::FullText;
    bool normalIncomplete = true;
    const auto hits = m_storage->fetchPage(normal, {}, 50, &hasMore, &normalIncomplete);
    QCOMPARE(hits.size(), 1);
    QVERIFY(!normalIncomplete);
}

void TestStorage::schemaHardeningPragmasAndIndexes()
{
    QSqlQuery pragma(m_storage->database());
    QVERIFY(pragma.exec(QStringLiteral("PRAGMA busy_timeout")));
    QVERIFY(pragma.next());
    QCOMPARE(pragma.value(0).toInt(), 5000);
    pragma.finish();

    QSqlQuery idx(m_storage->database());
    QVERIFY(idx.exec(QStringLiteral(
        "SELECT name FROM sqlite_master WHERE type='index' AND name='idx_groups_parent'")));
    QVERIFY2(idx.next(), "idx_groups_parent must exist for sibling group lookups");
}

QTEST_GUILESS_MAIN(TestStorage)
#include "tst_storage.moc"
