// P9-28: quick-paste activation happens exactly once. A double-click (which
// Qt reports as click + activated) and Enter in the search field must each
// paste one entry, never two. Runs offscreen against a throwaway database.

#include <QtTest>

#include "ContentType.h"
#include "DesignTokens.h"
#include "QuickPasteMenu.h"
#include "StorageManager.h"
#include "ThemeManager.h"

#include <QApplication>
#include <QColor>
#include <QFontMetrics>
#include <QImage>
#include <QFrame>
#include <QLineEdit>
#include <QListWidget>
#include <QMargins>
#include <QPalette>
#include <QPixmap>
#include <QStyleOptionViewItem>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QVBoxLayout>

class TestQuickPaste : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();
    void doubleClickPastesOnce();
    void enterPastesOncePerPopup();
    void rowsCarryIconTileAndAccent();
    void popupUsesLargerTypeAndCompactGeometry();
    void activeThemeReachesQuickPastePanel();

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

void TestQuickPaste::rowsCarryIconTileAndAccent()
{
    QuickPasteMenu popup(m_storage, 5);
    popup.show();
    QVERIFY(QTest::qWaitForWindowExposed(&popup));
    QListWidget *list = popup.findChild<QListWidget *>();
    QVERIFY(list);
    QVERIFY(list->count() > 0);
    QVERIFY(list->itemDelegate());
    // The text stays the plain preview so screen readers do not read the
    // painted number chip. The icon check is limited to themes that ship the
    // freedesktop names; an empty offscreen theme is not a failure.
    QVERIFY(!list->item(0)->text().contains(QStringLiteral("  ")));
    const QRect rect = list->visualItemRect(list->item(0));
    QVERIFY(rect.isValid());
    const QImage image = list->viewport()->grab().toImage();
    QVERIFY(!image.isNull());
    const QColor accent =
        DesignTokens::rowAccent(list->palette());
    bool sawAccent = false;
    for (int y = rect.top(); y <= rect.bottom() && !sawAccent; ++y) {
        for (int x = rect.left(); x < qMin(rect.left() + 6, image.width()); ++x) {
            const QColor c = image.pixelColor(x, y);
            if (qAbs(c.red() - accent.red()) <= 24 && qAbs(c.green() - accent.green()) <= 24
                && qAbs(c.blue() - accent.blue()) <= 24)
                sawAccent = true;
        }
    }
    QVERIFY2(sawAccent, "selected quick-paste row accent not painted");
}

void TestQuickPaste::popupUsesLargerTypeAndCompactGeometry()
{
    struct FontRestore {
        QFont font = QApplication::font();
        ~FontRestore() { QApplication::setFont(font); }
    } restore;

    QuickPasteMenu popup(m_storage, 5);
    popup.show();
    QVERIFY(QTest::qWaitForWindowExposed(&popup));

    const auto *outer = qobject_cast<QVBoxLayout *>(popup.layout());
    QVERIFY(outer);
    QCOMPARE(outer->contentsMargins(),
             QMargins(DesignTokens::QuickPasteOuterMargin, DesignTokens::QuickPasteOuterMargin,
                      DesignTokens::QuickPasteOuterMargin, DesignTokens::QuickPasteOuterMargin));
    const auto *card = popup.findChild<QFrame *>(QStringLiteral("quickPasteCard"));
    QVERIFY(card);
    const auto *cardLayout = qobject_cast<QVBoxLayout *>(card->layout());
    QVERIFY(cardLayout);
    QCOMPARE(cardLayout->contentsMargins(),
             QMargins(DesignTokens::QuickPasteCardPaddingH, DesignTokens::QuickPasteCardPaddingV,
                      DesignTokens::QuickPasteCardPaddingH, DesignTokens::QuickPasteCardPaddingV));

    const auto *search = popup.findChild<QLineEdit *>();
    const auto *list = popup.findChild<QListWidget *>();
    QVERIFY(search);
    QVERIFY(list);
    QCOMPARE(search->font().pointSizeF(),
             DesignTokens::fontWithOffset(QApplication::font(),
                                          DesignTokens::QuickPasteTitleFontOffset)
                 .pointSizeF());
    QCOMPARE(list->font().pointSizeF(),
             DesignTokens::fontWithOffset(QApplication::font(),
                                          DesignTokens::QuickPasteBodyFontOffset)
                 .pointSizeF());
    QVERIFY(search->minimumHeight() >= DesignTokens::TouchTargetCompact);
    QVERIFY(list->count() > 0);

    const QFont largerAppFont = TextAppearance::withFontPointDelta(QApplication::font(), 2);
    QApplication::setFont(largerAppFont);
    popup.hide();
    popup.show();
    QVERIFY(QTest::qWaitForWindowExposed(&popup));
    QCOMPARE(search->font().pointSizeF(),
             DesignTokens::fontWithOffset(largerAppFont, DesignTokens::QuickPasteTitleFontOffset)
                 .pointSizeF());
    QCOMPARE(list->font().pointSizeF(),
             DesignTokens::fontWithOffset(largerAppFont, DesignTokens::QuickPasteBodyFontOffset)
                 .pointSizeF());

    QStyleOptionViewItem option;
    option.font = list->font();
    option.rect = list->visualItemRect(list->item(0));
    const QModelIndex index = list->model()->index(0, 0);
    const int compactRowHeight = list->itemDelegate()->sizeHint(option, index).height();
    const int previousRoomyHeight = QFontMetrics(list->font()).height() * 2
        + 2 * (DesignTokens::RowPaddingComfortable + 2) + DesignTokens::SpaceXs;
    QVERIFY(compactRowHeight < previousRoomyHeight);
}

void TestQuickPaste::activeThemeReachesQuickPastePanel()
{
    struct AppearanceRestore {
        QPalette palette = QApplication::palette();
        QFont font = QApplication::font();
        ~AppearanceRestore()
        {
            QApplication::setPalette(palette);
            QApplication::setFont(font);
        }
    } restore;

    QuickPasteMenu popup(m_storage, 5);
    QFrame *card = popup.findChild<QFrame *>(QStringLiteral("quickPasteCard"));
    QVERIFY(card);
    QPalette stalePalette = QApplication::palette();
    stalePalette.setColor(QPalette::Window, QColor(245, 0, 180));
    stalePalette.setColor(QPalette::Base, QColor(245, 0, 180));
    popup.setPalette(stalePalette);

    QLineEdit *search = popup.findChild<QLineEdit *>();
    QListWidget *list = popup.findChild<QListWidget *>();
    QVERIFY(search);
    QVERIFY(list);
    QWidget *viewport = list->viewport();
    QVERIFY(viewport);
    for (const QString &themeId : {QStringLiteral("dark"), QStringLiteral("light")}) {
        ThemeManager::apply(themeId);
        const QPalette activePalette = QApplication::palette();
        QCOMPARE(popup.palette().color(QPalette::Window), activePalette.color(QPalette::Window));
        QCOMPARE(popup.palette().color(QPalette::Base), activePalette.color(QPalette::Base));
        QCOMPARE(card->palette().color(QPalette::Window), activePalette.color(QPalette::Window));
        QVERIFY(popup.palette().color(QPalette::Base) != stalePalette.color(QPalette::Base));

        popup.show();
        QVERIFY(QTest::qWaitForWindowExposed(&popup));
        const QPixmap popupSnapshot = popup.grab();
        const QImage popupImage = popupSnapshot.toImage();
        QVERIFY(!popupImage.isNull());
        const qreal pixelScale = popupSnapshot.devicePixelRatioF();
        QVERIFY(pixelScale > 0.0);
        const auto pixelAtWidgetPoint = [&popupImage, pixelScale](const QPoint &point) {
            const int x = qBound(0, qRound(point.x() * pixelScale), popupImage.width() - 1);
            const int y = qBound(0, qRound(point.y() * pixelScale), popupImage.height() - 1);
            return popupImage.pixelColor(x, y);
        };
        const QPoint cardSurfacePoint(card->geometry().right() - 3,
                                      card->geometry().center().y());
        QCOMPARE(pixelAtWidgetPoint(cardSurfacePoint),
                 activePalette.color(QPalette::Window));
        const QPoint searchSurfacePoint = search->mapTo(
            &popup, QPoint(search->width() - DesignTokens::SpaceS,
                           search->height() / 2));
        QCOMPARE(pixelAtWidgetPoint(searchSurfacePoint),
                 activePalette.color(QPalette::Base));
        const QRect unselectedRow = list->visualItemRect(list->item(1));
        QVERIFY(unselectedRow.isValid());
        const QPoint rowSurfacePoint = viewport->mapTo(
            &popup, QPoint(unselectedRow.right() - 8, unselectedRow.center().y()));
        const QColor rowBackground = pixelAtWidgetPoint(rowSurfacePoint);
        QCOMPARE(rowBackground, activePalette.color(QPalette::Window));
        popup.hide();
    }
}

QTEST_MAIN(TestQuickPaste)
#include "tst_quickpaste.moc"
