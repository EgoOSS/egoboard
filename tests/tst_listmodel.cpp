#include <QtTest>

#include "ClipboardListModel.h"
#include "FakeClipboardStorage.h"
#include "StorageManager.h"

#include <QDataStream>
#include <QMimeData>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QTemporaryDir>

class TestListModel : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void emptyModel();
    void dataRoles();
    void roleNames();
    void keysetPagination();
    void filterResetsAndRefetches();
    void lookupsByIdAndRow();
    void dragAndDropMime();
    void pinnedChangedUpdatesRowWithoutFullReset();
    void removalAndResetRefreshes();
    void invalidIndexesAndParentsAreSafe();
    void initialPageLoadedSignalReportsEmptiness();
    void incrementalSignalsPatchTheWindow();
    void touchingEntryOutsideWindowReloadsToTop();
    void accessibleRolesDescribeEntry();
    void fakeSeamPaginationAndFiltering();
    void fakeSeamDedupAndLiveUpdates();
    void cleanupTestCase();

private:
    ClipboardRecord makeRecord(const QByteArray &hash, const QString &text, qint64 timestamp);
    QTemporaryDir m_dir;
    StorageManager *m_storage = nullptr;
};

void TestListModel::init()
{
    delete m_storage;
    const QString path = m_dir.filePath(
        QStringLiteral("model-%1.db").arg(QRandomGenerator::global()->generate64()));
    m_storage = new StorageManager(path);
}

void TestListModel::cleanupTestCase()
{
    delete m_storage; // final fixture; without this LSAN flags it at exit
    m_storage = nullptr;
}

ClipboardRecord TestListModel::makeRecord(const QByteArray &hash, const QString &text,
                                         qint64 timestamp)
{
    ClipboardRecord record;
    record.hash = hash;
    record.type = ContentType::Text;
    record.textData = text;
    record.preview = text.left(40);
    record.timestamp = timestamp;
    record.sizeBytes = text.size();
    record.sourceApp = QStringLiteral("test-app");
    record.sourceWindow = QStringLiteral("Window Title");
    return record;
}

void TestListModel::emptyModel()
{
    ClipboardListModel model(m_storage);
    QCOMPARE(model.rowCount(), 0);
    // Initially canFetchMore is true until the first fetch attempt
    QCOMPARE(model.canFetchMore({}), true);
    model.fetchMore({});
    QCOMPARE(model.rowCount(), 0);
    QCOMPARE(model.canFetchMore({}), false);
    QCOMPARE(model.idAt(0), 0);
    QCOMPARE(model.rowForId(42), -1);
    QVERIFY(!model.recordForId(42).has_value());
}

void TestListModel::dataRoles()
{
    ClipboardRecord rec = makeRecord(QByteArrayLiteral("role_hash"), QStringLiteral("Role test"), 5000);
    rec.pinned = true;
    rec.sensitive = true;
    rec.useCount = 3;
    const qint64 id = m_storage->insertOrUpdate(rec);
    QVERIFY(id > 0);

    ClipboardListModel model(m_storage);
    model.refresh();
    QCOMPARE(model.rowCount(), 1);

    const QModelIndex idx = model.index(0, 0);
    QVERIFY(idx.isValid());

    QCOMPARE(model.data(idx, ClipboardListModel::IdRole).toLongLong(), id);
    QCOMPARE(model.data(idx, ClipboardListModel::TimestampRole).toLongLong(), qint64(5000));
    QCOMPARE(model.data(idx, ClipboardListModel::TypeRole).toInt(), static_cast<int>(ContentType::Text));
    QCOMPARE(model.data(idx, ClipboardListModel::PreviewRole).toString(), QStringLiteral("Role test"));
    QCOMPARE(model.data(idx, Qt::DisplayRole).toString(), QStringLiteral("Role test"));
    QCOMPARE(model.data(idx, ClipboardListModel::SourceAppRole).toString(), QStringLiteral("test-app"));
    QCOMPARE(model.data(idx, ClipboardListModel::SourceWindowRole).toString(), QStringLiteral("Window Title"));
    QCOMPARE(model.data(idx, ClipboardListModel::PinnedRole).toBool(), true);
    QCOMPARE(model.data(idx, ClipboardListModel::SensitiveRole).toBool(), true);
    QCOMPARE(model.data(idx, ClipboardListModel::SizeRole).toLongLong(), qint64(9));
    QCOMPARE(model.data(idx, ClipboardListModel::UseCountRole).toInt(), 0); // initial insert useCount is 0
    QCOMPARE(model.data(idx, ClipboardListModel::HashRole).toByteArray(), QByteArrayLiteral("role_hash"));
    QCOMPARE(model.data(idx, Qt::UserRole + 999), QVariant());
}

void TestListModel::roleNames()
{
    ClipboardListModel model(m_storage);
    const auto names = model.roleNames();
    QCOMPARE(names.value(ClipboardListModel::IdRole), QByteArray("id"));
    QCOMPARE(names.value(ClipboardListModel::TimestampRole), QByteArray("timestamp"));
    QCOMPARE(names.value(ClipboardListModel::TypeRole), QByteArray("type"));
    QCOMPARE(names.value(ClipboardListModel::PreviewRole), QByteArray("preview"));
    QCOMPARE(names.value(ClipboardListModel::SourceAppRole), QByteArray("sourceApp"));
    QCOMPARE(names.value(ClipboardListModel::SourceWindowRole), QByteArray("sourceWindow"));
    QCOMPARE(names.value(ClipboardListModel::PinnedRole), QByteArray("pinned"));
    QCOMPARE(names.value(ClipboardListModel::SensitiveRole), QByteArray("sensitive"));
    QCOMPARE(names.value(ClipboardListModel::SizeRole), QByteArray("size"));
    QCOMPARE(names.value(ClipboardListModel::UseCountRole), QByteArray("useCount"));
    QCOMPARE(names.value(ClipboardListModel::HashRole), QByteArray("hash"));
}

void TestListModel::keysetPagination()
{
    // Insert 250 items. ClipboardListModel::kPageSize is 200.
    const int total = 250;
    for (int i = 0; i < total; ++i) {
        m_storage->insertOrUpdate(
            makeRecord(QByteArray::number(i), QStringLiteral("item-%1").arg(i), 1000 + i));
    }

    ClipboardListModel model(m_storage);
    model.refresh();

    // First page should be exactly kPageSize (200)
    QCOMPARE(model.rowCount(), ClipboardListModel::kPageSize);
    QVERIFY(model.canFetchMore({}));

    // Fetch next page
    model.fetchMore({});
    QCOMPARE(model.rowCount(), total);
    QVERIFY(!model.canFetchMore({}));

    // Calling fetchMore again when canFetchMore is false does nothing
    model.fetchMore({});
    QCOMPARE(model.rowCount(), total);
}

void TestListModel::filterResetsAndRefetches()
{
    for (int i = 0; i < 10; ++i) {
        ClipboardRecord rec = makeRecord(QByteArray::number(i), QStringLiteral("text %1").arg(i), 1000 + i);
        if (i % 2 == 0)
            rec.pinned = true;
        m_storage->insertOrUpdate(rec);
    }

    ClipboardListModel model(m_storage);
    model.refresh();
    QCOMPARE(model.rowCount(), 10);

    // Apply pinnedOnly filter
    FilterSpec pinnedFilter;
    pinnedFilter.pinnedOnly = true;
    model.setFilter(pinnedFilter);
    QCOMPARE(model.rowCount(), 5);
    for (int r = 0; r < model.rowCount(); ++r) {
        QVERIFY(model.data(model.index(r, 0), ClipboardListModel::PinnedRole).toBool());
    }

    // Apply search filter
    FilterSpec searchFilter;
    searchFilter.searchText = QStringLiteral("text 3");
    model.setFilter(searchFilter);
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(model.data(model.index(0, 0), ClipboardListModel::PreviewRole).toString(),
             QStringLiteral("text 3"));

    // Reset filter
    model.setFilter(FilterSpec{});
    QCOMPARE(model.rowCount(), 10);
}

void TestListModel::lookupsByIdAndRow()
{
    const qint64 id1 = m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("look1"), QStringLiteral("lookup 1"), 1000));
    const qint64 id2 = m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("look2"), QStringLiteral("lookup 2"), 2000));

    ClipboardListModel model(m_storage);
    model.refresh();

    // Row 0 is the newest (id2), Row 1 is older (id1)
    QCOMPARE(model.idAt(0), id2);
    QCOMPARE(model.idAt(1), id1);
    QCOMPARE(model.idAt(99), 0);
    QCOMPARE(model.idAt(-1), 0);

    QCOMPARE(model.rowForId(id2), 0);
    QCOMPARE(model.rowForId(id1), 1);
    QCOMPARE(model.rowForId(9999), -1);

    auto recOpt = model.recordForId(id2);
    QVERIFY(recOpt.has_value());
    QCOMPARE(recOpt->preview, QStringLiteral("lookup 2"));

    QCOMPARE(model.recordAt(0).preview, QStringLiteral("lookup 2"));
    QCOMPARE(model.recordAt(99).id, 0);
}

void TestListModel::dragAndDropMime()
{
    const qint64 id1 = m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("m1"), QStringLiteral("item one"), 1000));
    const qint64 id2 = m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("m2"), QStringLiteral("item two"), 2000));

    ClipboardListModel model(m_storage);
    model.refresh();

    QVERIFY(model.flags(model.index(0, 0)) & Qt::ItemIsDragEnabled);
    QVERIFY(!(model.flags(QModelIndex()) & Qt::ItemIsDragEnabled));

    const QStringList mimes = model.mimeTypes();
    QVERIFY(mimes.contains(QStringLiteral("application/x-egoboard-entry-ids")));
    QVERIFY(mimes.contains(QStringLiteral("text/plain")));

    QModelIndexList selection;
    selection.append(model.index(0, 0)); // id2
    selection.append(model.index(1, 0)); // id1

    QMimeData *data = model.mimeData(selection);
    QVERIFY(data != nullptr);
    QVERIFY(data->hasFormat(QStringLiteral("application/x-egoboard-entry-ids")));
    QVERIFY(data->hasText());

    // Check deserialized IDs
    QByteArray encoded = data->data(QStringLiteral("application/x-egoboard-entry-ids"));
    QDataStream stream(&encoded, QIODevice::ReadOnly);
    QList<qint64> ids;
    stream >> ids;
    QCOMPARE(ids.size(), 2);
    QCOMPARE(ids.at(0), id2);
    QCOMPARE(ids.at(1), id1);

    // Check plain text formatting
    const QString text = data->text();
    QVERIFY(text.contains(QStringLiteral("item two")));
    QVERIFY(text.contains(QStringLiteral("item one")));

    delete data;

    // Empty indexes yields null
    QVERIFY(model.mimeData({}) == nullptr);
}

void TestListModel::pinnedChangedUpdatesRowWithoutFullReset()
{
    const qint64 id = m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("pin_test"), QStringLiteral("pin me"), 1000));

    ClipboardListModel model(m_storage);
    model.refresh();

    QSignalSpy dataChangedSpy(&model, &QAbstractItemModel::dataChanged);
    QSignalSpy modelResetSpy(&model, &QAbstractItemModel::modelReset);

    // Toggle pin in storage
    QVERIFY(m_storage->setPinned(id, true));

    // pinnedChanged causes dataChanged for that row, not full modelReset
    QCOMPARE(dataChangedSpy.count(), 1);
    QCOMPARE(modelResetSpy.count(), 0);

    const QModelIndex changedIdx = dataChangedSpy.first().at(0).toModelIndex();
    QCOMPARE(changedIdx.row(), 0);
    QCOMPARE(model.data(changedIdx, ClipboardListModel::PinnedRole).toBool(), true);
}

void TestListModel::removalAndResetRefreshes()
{
    const qint64 id = m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("rem"), QStringLiteral("remove me"), 1000));

    ClipboardListModel model(m_storage);
    model.refresh();
    QCOMPARE(model.rowCount(), 1);

    // Remove entry
    m_storage->remove(id);
    QTRY_COMPARE(model.rowCount(), 0);

    // Insert again and reset
    m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("rem2"), QStringLiteral("new item"), 2000));
    QTRY_COMPARE(model.rowCount(), 1);

    m_storage->clearHistory(true);
    QTRY_COMPARE(model.rowCount(), 0);
}

void TestListModel::invalidIndexesAndParentsAreSafe()
{
    m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("parent-test"), QStringLiteral("parent"), 1000));
    ClipboardListModel model(m_storage);
    model.refresh();
    const QModelIndex validParent = model.index(0, 0);
    QVERIFY(validParent.isValid());
    QCOMPARE(model.rowCount(QModelIndex()), 1);
    QCOMPARE(model.rowCount(validParent), 0);
    QVERIFY(!model.data(QModelIndex(), ClipboardListModel::IdRole).isValid());
    QVERIFY(!model.data(model.index(1, 0), ClipboardListModel::IdRole).isValid());
    QVERIFY(!model.canFetchMore(validParent));

    model.fetchMore(validParent);
    QCOMPARE(model.rowCount(), 1);
    QVERIFY(model.mimeData({QModelIndex()}) == nullptr);
}

void TestListModel::initialPageLoadedSignalReportsEmptiness()
{
    ClipboardListModel model(m_storage);
    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);
    QSignalSpy loadedSpy(&model, &ClipboardListModel::initialPageLoaded);

    model.refresh();
    QCOMPARE(resetSpy.count(), 1);
    QCOMPARE(loadedSpy.count(), 1);
    QCOMPARE(loadedSpy.first().at(0).toBool(), true);

    m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("signal-model"), QStringLiteral("loaded"), 1000));
    model.refresh();
    QCOMPARE(resetSpy.count(), 2);
    QCOMPARE(loadedSpy.count(), 2);
    QCOMPARE(loadedSpy.last().at(0).toBool(), false);
    QCOMPARE(model.filter().isTrivial(), true);
}

void TestListModel::incrementalSignalsPatchTheWindow()
{
    // Capturing, bumping and deleting patch the loaded window in place: a full
    // reset on every capture would throw away scroll position and selection.
    const qint64 older = m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("inc-1"), QStringLiteral("older"), 1000));
    ClipboardListModel model(m_storage);
    model.refresh();
    QCOMPARE(model.rowCount(), 1);

    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);
    QSignalSpy insertedSpy(&model, &QAbstractItemModel::rowsInserted);
    QSignalSpy removedSpy(&model, &QAbstractItemModel::rowsRemoved);

    // New capture: spliced in at the top, no reset.
    const qint64 newer = m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("inc-2"), QStringLiteral("newer"), 2000));
    QCOMPARE(insertedSpy.count(), 1);
    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(model.idAt(0), newer);
    QCOMPARE(model.idAt(1), older);

    // Dedup touch of the older entry moves it back to the top.
    m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("inc-1"), QStringLiteral("older"), 3000));
    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(model.idAt(0), older);
    QCOMPARE(model.recordAt(0).timestamp, qint64(3000));

    // Removal drops exactly that row.
    QVERIFY(m_storage->remove(older));
    QCOMPARE(removedSpy.count(), 1);
    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(model.idAt(0), newer);

    // A filtered view cannot know whether a capture matches, so it reloads.
    FilterSpec filtered;
    filtered.pinnedOnly = true;
    model.setFilter(filtered);
    const int resetsBefore = resetSpy.count();
    m_storage->insertOrUpdate(makeRecord(QByteArrayLiteral("inc-3"), QStringLiteral("unpinned"), 4000));
    QCOMPARE(resetSpy.count(), resetsBefore + 1);

    // Full resets (import, clear) still reload from page one.
    m_storage->clearHistory(true);
    QCOMPARE(model.rowCount(), 0);
}

void TestListModel::touchingEntryOutsideWindowReloadsToTop()
{
    // Fill more than one page so an old entry stays outside the loaded window.
    const int total = ClipboardListModel::kPageSize + 50;
    qint64 oldestId = 0;
    for (int i = 0; i < total; ++i) {
        const qint64 id = m_storage->insertOrUpdate(makeRecord(
            QByteArray::number(i), QStringLiteral("item-%1").arg(i), 1000 + i));
        if (i == 0)
            oldestId = id;
    }

    ClipboardListModel model(m_storage);
    model.refresh();
    QCOMPARE(model.rowCount(), ClipboardListModel::kPageSize);
    QCOMPARE(model.rowForId(oldestId), -1); // beyond the first page

    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);
    // A dedup touch (same hash, newer timestamp) moves the entry to the top.
    m_storage->insertOrUpdate(
        makeRecord(QByteArrayLiteral("0"), QStringLiteral("item-0 again"), 900000));

    // The model reloads so the now-newest entry is visible at row 0.
    QCOMPARE(resetSpy.count(), 1);
    QCOMPARE(model.idAt(0), oldestId);
    QCOMPARE(model.recordAt(0).preview, QStringLiteral("item-0 again"));
    QVERIFY(model.rowCount() >= 1);
}

void TestListModel::accessibleRolesDescribeEntry()
{
    ClipboardRecord rec = makeRecord(QByteArrayLiteral("a11y_hash"), QStringLiteral("secret text"), 1700000000000);
    rec.type = ContentType::Image;
    rec.pinned = true;
    rec.sensitive = true;
    m_storage->insertOrUpdate(rec);

    ClipboardListModel model(m_storage);
    model.refresh();
    const QModelIndex idx = model.index(0, 0);

    // The delegate paints state as color/badges; the accessible text must
    // carry the same information.
    const QString accessible = model.data(idx, Qt::AccessibleTextRole).toString();
    QVERIFY(accessible.contains(QStringLiteral("secret text")));
    QVERIFY(accessible.contains(QStringLiteral("Image")));
    QVERIFY(accessible.contains(QStringLiteral("Pinned")));
    QVERIFY(accessible.contains(QStringLiteral("Sensitive")));
    QVERIFY(accessible.contains(QStringLiteral("test-app")));

    const QString description = model.data(idx, Qt::AccessibleDescriptionRole).toString();
    QVERIFY(description.contains(QStringLiteral("Pinned")));
}

// P5-13 seam-coverage acceptance: the model must run against the
// IClipboardStorage interface alone, with an in-memory fake standing in for
// the concrete StorageManager — otherwise the interface is dead weight.
void TestListModel::fakeSeamPaginationAndFiltering()
{
    FakeClipboardStorage storage;

    const int total = 250; // ClipboardListModel::kPageSize is 200
    for (int i = 0; i < total; ++i) {
        ClipboardRecord rec = makeRecord(QByteArray::number(i), QStringLiteral("item-%1").arg(i), 1000 + i);
        if (i % 50 == 0)
            rec.pinned = true;
        QVERIFY(storage.insertOrUpdate(rec) > 0);
    }

    ClipboardListModel model(&storage);
    model.refresh();

    // Newest order, keyset-paged across the fake's fetchPage.
    QCOMPARE(model.rowCount(), ClipboardListModel::kPageSize);
    QCOMPARE(model.idAt(0), total); // distinct timestamps: newest row first
    QVERIFY(model.canFetchMore({}));
    model.fetchMore({});
    QCOMPARE(model.rowCount(), total);
    QVERIFY(!model.canFetchMore({}));
    QCOMPARE(model.idAt(total - 1), 1); // oldest row last

    // Filter round-trips through the same seam.
    FilterSpec pinnedFilter;
    pinnedFilter.pinnedOnly = true;
    model.setFilter(pinnedFilter);
    QCOMPARE(model.rowCount(), 5);
    for (int r = 0; r < model.rowCount(); ++r)
        QVERIFY(model.data(model.index(r, 0), ClipboardListModel::PinnedRole).toBool());

    FilterSpec searchFilter;
    searchFilter.searchText = QStringLiteral("item-249");
    model.setFilter(searchFilter);
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(model.idAt(0), total);

    // MostUsed sort: the useCount part of the keyset cursor is honored too.
    // Bump one old entry repeatedly so it must outrank the 200-row first page.
    for (int bump = 0; bump < 3; ++bump)
        storage.insertOrUpdate(makeRecord(QByteArray::number(5), QStringLiteral("item-5"), 5000));
    FilterSpec usedFilter;
    usedFilter.sortMode = FilterSpec::SortMode::MostUsed;
    model.setFilter(usedFilter);
    QCOMPARE(model.rowCount(), ClipboardListModel::kPageSize);
    QCOMPARE(model.recordAt(0).useCount, 3);
    QCOMPARE(model.recordAt(0).textData.isEmpty(), true); // summary fields only
    model.fetchMore({});
    QCOMPARE(model.rowCount(), total);

    // Oldest order pages from the other end (the bumped item-5 sits at
    // timestamp 5000, the newest timestamp in the set).
    FilterSpec oldestFilter;
    oldestFilter.sortMode = FilterSpec::SortMode::Oldest;
    model.setFilter(oldestFilter);
    QCOMPARE(model.recordAt(0).timestamp, qint64(1000));
    model.fetchMore({});
    QCOMPARE(model.recordAt(total - 1).timestamp, qint64(5000));
}

void TestListModel::fakeSeamDedupAndLiveUpdates()
{
    FakeClipboardStorage storage;

    // Dedup contract, verbatim from the interface: a hash hit updates the row
    // instead of inserting, timestamps only move forward, the latest payload
    // wins and use_count climbs.
    ClipboardRecord first = makeRecord(QByteArrayLiteral("seam"), QStringLiteral("first"), 1000);
    first.ocrText = QStringLiteral("kept-ocr");
    first.pinned = true;
    const qint64 id = storage.insertOrUpdate(first);
    QVERIFY(id > 0);

    bool updated = false;
    ClipboardRecord older = makeRecord(QByteArrayLiteral("seam"), QStringLiteral("second"), 500);
    QCOMPARE(storage.insertOrUpdate(older, &updated), id);
    QCOMPARE(updated, true);
    const ClipboardRecord *stored = storage.recordById(id);
    QVERIFY(stored);
    QCOMPARE(stored->timestamp, qint64(1000)); // an older copy cannot sink the row
    QCOMPARE(stored->textData, QStringLiteral("second")); // latest payload wins
    QCOMPARE(stored->useCount, 1);
    QCOMPARE(stored->pinned, true); // a pin is never dropped
    QCOMPARE(stored->ocrText, QStringLiteral("kept-ocr")); // OCR survives a copy without text

    // A payload-less image copy must not wipe a stored blob.
    ClipboardRecord image = makeRecord(QByteArrayLiteral("blob"), QString(), 100);
    image.type = ContentType::Image;
    image.blobData = QByteArrayLiteral("png-bytes");
    image.hasBlob = true;
    const qint64 imageId = storage.insertOrUpdate(image);
    QVERIFY(storage.fetchFull(imageId, &image));
    QCOMPARE(image.blobData, QByteArrayLiteral("png-bytes"));
    image.hasBlob = true;
    image.blobData.clear(); // incoming copy claims a blob but carries no bytes
    storage.insertOrUpdate(image);
    QVERIFY(storage.fetchFull(imageId, &image));
    QCOMPARE(image.blobData, QByteArrayLiteral("png-bytes"));

    // Live model updates through the seam's signals.
    ClipboardListModel model(&storage);
    model.refresh();
    QCOMPARE(model.rowCount(), 2);

    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);
    QSignalSpy insertedSpy(&model, &QAbstractItemModel::rowsInserted);
    QSignalSpy removedSpy(&model, &QAbstractItemModel::rowsRemoved);
    QSignalSpy changedSpy(&model, &QAbstractItemModel::dataChanged);

    // New capture: spliced at the top, no reset.
    const qint64 newer = storage.insertOrUpdate(
        makeRecord(QByteArrayLiteral("live"), QStringLiteral("newer"), 3000));
    QCOMPARE(insertedSpy.count(), 1);
    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(model.idAt(0), newer);

    // Dedup touch of the pinned "seam" row moves it back to the top.
    storage.insertOrUpdate(makeRecord(QByteArrayLiteral("seam"), QStringLiteral("third"), 4000));
    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(model.rowCount(), 3);
    QCOMPARE(model.idAt(0), id);
    QCOMPARE(model.recordAt(0).preview, QStringLiteral("third"));

    // A pin toggle patches the one row without a reset (the dedup touch
    // above already fired one dataChanged via replaceRow).
    const int changedBefore = changedSpy.count();
    QVERIFY(storage.setPinned(newer, true));
    QCOMPARE(changedSpy.count(), changedBefore + 1);
    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(model.data(model.index(model.rowForId(newer), 0), ClipboardListModel::PinnedRole).toBool(),
             true);

    // Removal drops exactly that row.
    QVERIFY(storage.remove(newer));
    QCOMPARE(removedSpy.count(), 1);
    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(model.rowForId(newer), -1);

    // Full resets (import, clear) still reload from page one.
    QCOMPARE(storage.clearHistory(true), 2);
    QCOMPARE(resetSpy.count() > 0, true);
    QCOMPARE(model.rowCount(), 0);
}

QTEST_GUILESS_MAIN(TestListModel)
#include "tst_listmodel.moc"
