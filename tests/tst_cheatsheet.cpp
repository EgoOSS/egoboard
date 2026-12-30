#include <QtTest>

#include "ShortcutCheatsheet.h"

#include "DesignTokens.h"
#include "UiHelpers.h"

#include <QAbstractButton>
#include <QDialogButtonBox>
#include <QLayout>
#include <QTableWidget>

class TestCheatsheet : public QObject
{
    Q_OBJECT

private slots:
    void defaultSectionsCoverEveryArea();
    void dialogBuildsAllRows();
    void dialogShellPolishMatchesMainWindow();
    void keyboardNavigatesEveryShortcutRow();
    void homeEndAndPageKeysSkipSectionTitles();
};

void TestCheatsheet::defaultSectionsCoverEveryArea()
{
    // U15: system, window, quick-paste, palette, settings and timeline areas,
    // every row with both a key combo and a description.
    const QList<ShortcutCheatsheet::Section> sections = ShortcutCheatsheet::defaultSections();
    QCOMPARE(sections.size(), 6);
    int totalRows = 0;
    bool hasMetaV = false;
    bool hasCtrlK = false;
    bool hasQuestion = false;
    bool hasDelete = false;
    bool hasStoragePortability = false;
    for (const auto &section : sections) {
        QVERIFY(!section.title.isEmpty());
        QVERIFY(!section.rows.isEmpty());
        for (const auto &[keys, action] : section.rows) {
            QVERIFY(!keys.isEmpty());
            QVERIFY(!action.isEmpty());
            hasMetaV = hasMetaV || keys == QStringLiteral("Meta+V");
            hasCtrlK = hasCtrlK || keys == QStringLiteral("Ctrl+K");
            hasQuestion = hasQuestion || keys == QStringLiteral("?");
            hasDelete = hasDelete || keys == QStringLiteral("Delete");
            hasStoragePortability = hasStoragePortability
                || (keys == QStringLiteral("Settings ▸ Storage")
                    && action.contains(QStringLiteral("ZIP/multi-file backup"))
                    && action.contains(QStringLiteral(".cpq")));
            ++totalRows;
        }
    }
    QVERIFY(hasMetaV);
    QVERIFY(hasCtrlK);
    QVERIFY(hasQuestion);
    QVERIFY(hasDelete);
    QVERIFY(hasStoragePortability);
    QVERIFY(totalRows >= 20);
}

void TestCheatsheet::dialogBuildsAllRows()
{
    const QList<ShortcutCheatsheet::Section> sections = ShortcutCheatsheet::defaultSections();
    int expected = 0;
    for (const auto &section : sections)
        expected += 1 + section.rows.size();
    ShortcutCheatsheet dialog(sections);
    dialog.show();
    QTest::qWait(20);
    const QList<QTableWidget *> tables = dialog.findChildren<QTableWidget *>();
    QCOMPARE(tables.size(), 1);
    QCOMPARE(tables.first()->rowCount(), expected);
    QVERIFY(!tables.first()->accessibleName().isEmpty());
    dialog.close();
}

void TestCheatsheet::keyboardNavigatesEveryShortcutRow()
{
    const QList<ShortcutCheatsheet::Section> sections = ShortcutCheatsheet::defaultSections();
    int shortcutRows = 0;
    for (const auto &section : sections)
        shortcutRows += section.rows.size();

    ShortcutCheatsheet dialog(sections);
    dialog.show();
    QTest::qWait(20);
    QTableWidget *table = dialog.findChild<QTableWidget *>();
    QVERIFY(table);
    // The table is the dialog's keyboard entry point, so arrow keys work
    // without tabbing first.
    QCOMPARE(dialog.focusProxy(), table);
    QVERIFY(table->currentRow() >= 0);

    // Every stop is a shortcut row: the section titles are skipped.
    QVERIFY(table->item(table->currentRow(), 0)->flags() & Qt::ItemIsSelectable);
    int visited = 0;
    int guard = table->rowCount() + 1;
    while (guard-- > 0) {
        QTableWidgetItem *keys = table->item(table->currentRow(), 0);
        QVERIFY(keys);
        QVERIFY2(keys->flags() & Qt::ItemIsSelectable,
                 qPrintable(QStringLiteral("stopped on a section title: %1").arg(keys->text())));
        QVERIFY(!keys->text().isEmpty());
        ++visited;
        const int rowBefore = table->currentRow();
        QTest::keyClick(table, Qt::Key_Down);
        if (table->currentRow() == rowBefore)
            break;
    }
    QCOMPARE(visited, shortcutRows);
    dialog.close();
}

void TestCheatsheet::dialogShellPolishMatchesMainWindow()
{
    ShortcutCheatsheet dialog(ShortcutCheatsheet::defaultSections());
    dialog.show();
    QTest::qWait(20);
    QVERIFY(dialog.layout());
    QCOMPARE(dialog.layout()->contentsMargins().left(), DesignTokens::windowMargin());
    QTableWidget *table = dialog.findChild<QTableWidget *>();
    QVERIFY(table);
    QVERIFY(table->alternatingRowColors());
    QVERIFY(table->styleSheet().contains(QStringLiteral("palette(base)")));
    auto *box = dialog.findChild<QDialogButtonBox *>();
    QVERIFY(box);
    for (QAbstractButton *button : box->buttons())
        QVERIFY2(button->minimumHeight() >= DesignTokens::TouchTargetCompact,
                 qPrintable(button->text()));
    dialog.close();
}

void TestCheatsheet::homeEndAndPageKeysSkipSectionTitles()
{
    ShortcutCheatsheet dialog(ShortcutCheatsheet::defaultSections());
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    QTableWidget *table = dialog.findChild<QTableWidget *>();
    QVERIFY(table);

    QTest::keyClick(table, Qt::Key_End);
    QVERIFY(table->currentRow() >= 0);
    QVERIFY(table->item(table->currentRow(), 0)->flags() & Qt::ItemIsSelectable);
    QCOMPARE(table->currentRow(), table->rowCount() - 1);

    QTest::keyClick(table, Qt::Key_Home);
    QVERIFY(table->currentRow() >= 1); // row 0 is the first section title
    QVERIFY(table->item(table->currentRow(), 0)->flags() & Qt::ItemIsSelectable);

    QTest::keyClick(table, Qt::Key_PageDown);
    QVERIFY(table->item(table->currentRow(), 0)->flags() & Qt::ItemIsSelectable);

    QTest::keyClick(table, Qt::Key_PageUp);
    QVERIFY(table->item(table->currentRow(), 0)->flags() & Qt::ItemIsSelectable);
    dialog.close();
}

QTEST_MAIN(TestCheatsheet)
#include "tst_cheatsheet.moc"
