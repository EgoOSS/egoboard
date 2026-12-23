// P9-28: the transform chain dialog is usable keyboard-only. Enter adds from
// the available list, Delete removes from the chain and Alt+Up / Alt+Down
// reorder it. Focus returns to the chain list after each action so repeated
// reorders need no tabbing. Runs offscreen with no ScriptActionManager (the
// dialog's built-in transform path is the one under test).

#include <QtTest>

#include "TransformChainDialog.h"

#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>

class TestChainDialog : public QObject
{
    Q_OBJECT

private slots:
    void keyboardAddsRemovesAndReorders();
    void buttonsReturnFocusToTheChain();
};

namespace {
QListWidget *listWithName(QWidget &dialog, const QString &name)
{
    return dialog.findChild<QListWidget *>(name);
}
} // namespace

void TestChainDialog::keyboardAddsRemovesAndReorders()
{
    TransformChainDialog dialog(QStringLiteral("  Hello, World  "), nullptr);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    dialog.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&dialog));

    QListWidget *available = listWithName(dialog, QStringLiteral("availableTransforms"));
    QListWidget *chain = listWithName(dialog, QStringLiteral("transformChain"));
    QVERIFY(available);
    QVERIFY(chain);
    // Assistive technology reads the dialog, lists and preview by name.
    QVERIFY(!dialog.accessibleName().isEmpty());
    QVERIFY(!available->accessibleName().isEmpty());
    QVERIFY(!chain->accessibleName().isEmpty());
    auto *preview = dialog.findChild<QPlainTextEdit *>();
    QVERIFY(preview);
    QVERIFY(!preview->accessibleName().isEmpty());
    QVERIFY(preview->tabChangesFocus());

    QVERIFY(available->count() >= 2);
    available->setCurrentRow(0);
    QTest::keyClick(available, Qt::Key_Return);
    QCOMPARE(chain->count(), 1);

    available->setCurrentRow(1);
    QTest::keyClick(available, Qt::Key_Return);
    QCOMPARE(chain->count(), 2);

    const QString first = chain->item(0)->data(Qt::UserRole).toString();
    const QString second = chain->item(1)->data(Qt::UserRole).toString();
    QVERIFY(first != second);

    chain->setCurrentRow(1);
    QTest::keyClick(chain, Qt::Key_Up, Qt::AltModifier);
    QCOMPARE(chain->item(0)->data(Qt::UserRole).toString(), second);
    QCOMPARE(chain->currentRow(), 0);
    QCOMPARE(dialog.focusWidget(), chain);

    QTest::keyClick(chain, Qt::Key_Down, Qt::AltModifier);
    QCOMPARE(chain->item(1)->data(Qt::UserRole).toString(), second);
    QCOMPARE(chain->currentRow(), 1);

    QTest::keyClick(chain, Qt::Key_Delete);
    QCOMPARE(chain->count(), 1);
    QCOMPARE(chain->item(0)->data(Qt::UserRole).toString(), first);
    QCOMPARE(dialog.focusWidget(), chain);

    // The preview follows the chain, not the raw input.
    QVERIFY(dialog.resultText() != QStringLiteral("  Hello, World  ") || first.isEmpty());
    dialog.close();
}

void TestChainDialog::buttonsReturnFocusToTheChain()
{
    TransformChainDialog dialog(QStringLiteral("one two one"), nullptr);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    dialog.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&dialog));

    QListWidget *available = listWithName(dialog, QStringLiteral("availableTransforms"));
    QListWidget *chain = listWithName(dialog, QStringLiteral("transformChain"));
    QVERIFY(available);
    QVERIFY(chain);

    available->setCurrentRow(0);
    QTest::keyClick(available, Qt::Key_Return);
    available->setCurrentRow(1);
    QTest::keyClick(available, Qt::Key_Return);
    QCOMPARE(chain->count(), 2);

    const QString second = chain->item(1)->data(Qt::UserRole).toString();
    chain->setCurrentRow(1);
    // Click the "Up" button: a mouse user should be able to reorder and keep
    // going without putting the pointer back in the list.
    const QList<QPushButton *> buttons = dialog.findChildren<QPushButton *>();
    QPushButton *up = nullptr;
    for (QPushButton *button : buttons) {
        if (button->accessibleName().contains(QStringLiteral("up")))
            up = button;
    }
    QVERIFY(up);
    QTest::mouseClick(up, Qt::LeftButton);
    QCOMPARE(chain->item(0)->data(Qt::UserRole).toString(), second);
    QCOMPARE(dialog.focusWidget(), chain);

    QPushButton *remove = nullptr;
    for (QPushButton *button : buttons) {
        if (button->accessibleName().contains(QStringLiteral("Remove")))
            remove = button;
    }
    QVERIFY(remove);
    QTest::mouseClick(remove, Qt::LeftButton);
    QCOMPARE(chain->count(), 1);
    QCOMPARE(dialog.focusWidget(), chain);
    dialog.close();
}

QTEST_MAIN(TestChainDialog)
#include "tst_chaindialog.moc"
