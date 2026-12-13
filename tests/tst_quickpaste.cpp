// P9-28: quick-paste activation happens exactly once. A double-click (which
// Qt reports as click + activated) and Enter in the search field must each
// paste one entry, never two. Runs offscreen against a throwaway database.

#include <QtTest>

#include "ContentType.h"
#include "QuickPasteMenu.h"
#include "StorageManager.h"

#include <QLineEdit>
#include <QListWidget>
#include <QSignalSpy>
#include <QTemporaryDir>

class TestQuickPaste : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();
    void doubleClickPastesOnce();
    void enterPastesOncePerPopup();

private:
    QTemporaryDir m_dir;
    StorageManager *m_storage = nullptr;
};

void TestQuickPaste::init()
{
    QVERIFY(m_dir.isValid());
    m_storage = new StorageManager(m_dir.filePath(QStringLiteral("history.db")));
    for (int i = 0; i < 3; ++i) {
        ClipboardRecord record;
        record.type = ContentType::Text;
        record.textData = QStringLiteral("entry %1").arg(i);
        record.preview = record.textData;
        record.timestamp = 1700000000000LL + i;
        record.sizeBytes = record.textData.size();
        record.hash = record.computeHash();
        QVERIFY(m_storage->insertOrUpdate(record) > 0);
    }
}

void TestQuickPaste::cleanup()
{
    delete m_storage;
    m_storage = nullptr;
}

void TestQuickPaste::doubleClickPastesOnce()
{
    QuickPasteMenu popup(m_storage, 5);
    QSignalSpy spy(&popup, &QuickPasteMenu::pasteRequested);
    popup.show();
    QVERIFY(QTest::qWaitForWindowExposed(&popup));

    QListWidget *list = popup.findChild<QListWidget *>();
    QVERIFY(list);
    QVERIFY(list->count() >= 1);
    QVERIFY(!list->accessibleName().isEmpty());

    list->scrollToItem(list->item(0));
    QTest::qWait(30);
    QVERIFY(popup.isVisible());
    QVERIFY(list->count() > 0);
    const QRect itemRect = list->visualItemRect(list->item(0));
    QVERIFY(itemRect.isValid());
    QVERIFY(list->viewport()->rect().contains(itemRect.center()));

    // The click half of a double-click pastes once...
    QTest::mouseClick(list->viewport(), Qt::LeftButton, Qt::NoModifier, itemRect.center());
    QCOMPARE(spy.count(), 1);
    QVERIFY(spy.first().first().toLongLong() > 0);
    QVERIFY(!popup.isVisible());

    // ...and the activated half Qt emits for the same double-click must not
    // paste the entry a second time.
    QListWidgetItem *item = list->item(0);
    QVERIFY(item);
    QVERIFY(QMetaObject::invokeMethod(list, "itemActivated", Qt::DirectConnection,
                                      Q_ARG(QListWidgetItem *, item)));
    QCOMPARE(spy.count(), 1);
}

void TestQuickPaste::enterPastesOncePerPopup()
{
    QuickPasteMenu popup(m_storage, 5);
    QSignalSpy spy(&popup, &QuickPasteMenu::pasteRequested);

    popup.show();
    QVERIFY(QTest::qWaitForWindowExposed(&popup));
    QLineEdit *search = popup.findChild<QLineEdit *>();
    QVERIFY(search);
    QTest::keyClick(search, Qt::Key_Return);
    QCOMPARE(spy.count(), 1);
    QVERIFY(!popup.isVisible());

    // Re-opening starts a fresh activation; a second popup cycle pastes once.
    popup.show();
    QVERIFY(QTest::qWaitForWindowExposed(&popup));
    QTest::keyClick(search, Qt::Key_Return);
    QCOMPARE(spy.count(), 2);
}

QTEST_MAIN(TestQuickPaste)
#include "tst_quickpaste.moc"
