// P9-20: integrated task-flow and interaction-contract checks across MainWindow,
// CommandPalette, GroupsDock, SettingsDialog, and BackupService. Runs offscreen
// in an isolated XDG/SQLite directory with D-Bus disconnected.

#include <QtTest>

#include "ApplicationContext.h"
#include "BackupService.h"
#include "BookmarkManager.h"
#include "ClipboardListModel.h"
#include "CommandPalette.h"
#include "ContentType.h"
#include "ExportImportDialogs.h"
#include "GroupsDock.h"
#include "MainWindow.h"
#include "PreviewPane.h"
#include "DesignTokens.h"
#include "SettingsDialog.h"
#include "SettingsManager.h"
#include "UiHelpers.h"
#include "StorageManager.h"
#include "TimelineStrip.h"

#include <QAbstractItemModel>
#include <QAbstractSpinBox>
#include <QAction>
#include <QApplication>
#include <QItemSelectionModel>
#include <QCheckBox>
#include <QComboBox>
#include <QClipboard>
#include <QGuiApplication>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalSpy>
#include <QSpinBox>
#include <QSqlQuery>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>

namespace {

struct EnvRestore {
    QByteArray config = qgetenv("XDG_CONFIG_HOME");
    QByteArray data = qgetenv("XDG_DATA_HOME");
    QByteArray cache = qgetenv("XDG_CACHE_HOME");
    QByteArray dbus = qgetenv("DBUS_SESSION_BUS_ADDRESS");
    ~EnvRestore()
    {
        auto restore = [](const char *name, const QByteArray &val) {
            if (val.isNull())
                qunsetenv(name);
            else
                qputenv(name, val);
        };
        restore("XDG_CONFIG_HOME", config);
        restore("XDG_DATA_HOME", data);
        restore("XDG_CACHE_HOME", cache);
        restore("DBUS_SESSION_BUS_ADDRESS", dbus);
    }
};

struct IsolatedContext {
    QTemporaryDir dir;
    std::unique_ptr<ApplicationContext> ctx;

    bool init(bool startCtx = false)
    {
        if (!dir.isValid())
            return false;
        qputenv("XDG_CONFIG_HOME", dir.filePath(QStringLiteral("config")).toUtf8());
        qputenv("XDG_DATA_HOME", dir.filePath(QStringLiteral("data")).toUtf8());
        qputenv("XDG_CACHE_HOME", dir.filePath(QStringLiteral("cache")).toUtf8());
        qputenv("DBUS_SESSION_BUS_ADDRESS", QByteArray());
        ctx = std::make_unique<ApplicationContext>(dir.filePath(QStringLiteral("history.db")), true);
        // Suppress the first-run tour modal so tests interact directly with MainWindow.
        ctx->settings()->setTourSeen(true);
        // Keep MainWindow visible on offscreen focus loss or paste.
        ctx->settings()->setCloseAfterPaste(false);
        ctx->settings()->setHideOnFocusOut(false);
        ctx->settings()->setBackupFolder(dir.filePath(QStringLiteral("backups")));
        if (startCtx)
            ctx->start();
        return ctx->storage()->database().isOpen();
    }

    qint64 addText(const QString &text, qint64 ts)
    {
        ClipboardRecord r;
        r.type = ContentType::Text;
        r.textData = text;
        r.preview = text;
        r.timestamp = ts;
        r.sizeBytes = text.toUtf8().size();
        r.hash = r.computeHash();
        return ctx->storage()->insertOrUpdate(r);
    }
};

QLineEdit *findSearchField(QWidget *root, const QString &accessibleName)
{
    for (QLineEdit *edit : root->findChildren<QLineEdit *>()) {
        if (edit->accessibleName() == accessibleName)
            return edit;
    }
    return nullptr;
}

QListView *findHistoryList(QWidget *root)
{
    for (QListView *view : root->findChildren<QListView *>()) {
        if (view->accessibleName() == MainWindow::tr("Clipboard history"))
            return view;
    }
    return nullptr;
}

QAction *findActionByText(QObject *root, const QString &text)
{
    for (QAction *action : root->findChildren<QAction *>()) {
        if (action->text() == text)
            return action;
    }
    return nullptr;
}

QPushButton *findButtonByText(QWidget *root, const QString &text)
{
    for (QPushButton *btn : root->findChildren<QPushButton *>()) {
        if (btn->text() == text)
            return btn;
    }
    return nullptr;
}

} // namespace

class TestTaskFlows : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();

    void flow1CaptureFindPreviewPasteAndStaleRecovery();
    void flow3PaletteEscapeRestoresFocusAndEmptySelectionNoOps();
    void flow4PinGroupDeleteUndoAndDeletedGroupFilter();
    void flow5SettingsSearchEscapeAndRestorePage();
    void flowAppearanceKnobsApplyInstantlyAndPersist();
    void appearancePageIsKeyboardReachable();
    void settingsSpinEditorsStayCenteredWithTheirLabels();
    void flow6RestoreMissingBackupWarnsBeforeOverwrite();
    void focusAreasAndModalFocusRestoration();
    void cheatsheetAndSearchShortcutsWorkFromFocusedViews();
    void tabOrderFollowsTheVisualLayout();
    void narrowShellIsReachableByResize();
    void searchEnterPastesTheFirstMatch();
    void filterSelectsTheFirstMatchAndCtrlCCopiesIt();
    void shiftEnterPastesAndKeepsTheWindowOpen();
    void settingsClearHistoryKeepsPinnedEntries();

private:
    std::unique_ptr<EnvRestore> m_envRestore;
};

void TestTaskFlows::initTestCase()
{
    m_envRestore = std::make_unique<EnvRestore>();
}

void TestTaskFlows::cleanupTestCase()
{
    m_envRestore.reset();
}

void TestTaskFlows::flow1CaptureFindPreviewPasteAndStaleRecovery()
{
    IsolatedContext env;
    QVERIFY(env.init());
    const qint64 id1 = env.addText(QStringLiteral("alpha clipboard note"), 1700000001000LL);
    const qint64 id2 = env.addText(QStringLiteral("beta release note"), 1700000002000LL);
    QVERIFY(id1 > 0 && id2 > 0);

    MainWindow *win = env.ctx->window();
    QVERIFY(win);
    win->show();
    QVERIFY(QTest::qWaitForWindowExposed(win));

    auto *list = findHistoryList(win);
    auto *preview = win->findChild<PreviewPane *>();
    QLineEdit *search = findSearchField(win, MainWindow::tr("Search history"));
    QVERIFY(list && preview && search);
    auto *model = qobject_cast<ClipboardListModel *>(list->model());
    QVERIFY(model);
    QTRY_COMPARE(model->rowCount(), 2);

    // Ctrl+F focuses search; typing filters after debounce (or Return).
    QTest::keyClick(list, Qt::Key_F, Qt::ControlModifier);
    QVERIFY(search->hasFocus());
    QTest::keyClicks(search, QStringLiteral("alpha"));
    // Typing filters after the debounce. Return in the search field pastes the
    // first match, which this flow covers separately below.
    QTRY_COMPARE(model->rowCount(), 1);
    QCOMPARE(model->index(0, 0).data(ClipboardListModel::IdRole).toLongLong(), id1);

    // Selecting row updates PreviewPane.
    list->setCurrentIndex(model->index(0, 0));
    QTest::qWait(20);
    auto *previewStack = preview->findChild<QStackedWidget *>();
    auto *previewEdit = preview->findChild<QPlainTextEdit *>();
    QVERIFY(previewStack && previewEdit);
    QVERIFY(previewStack->currentIndex() != 0);
    QCOMPARE(previewEdit->toPlainText(), QStringLiteral("alpha clipboard note"));

    // Activating row pastes its payload onto the clipboard.
    QGuiApplication::clipboard()->clear();
    list->setFocus();
    QTest::keyClick(list, Qt::Key_Return);
    QTRY_COMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("alpha clipboard note"));

    // Escape unwind order: active search -> active filter toggle -> hide window.
    QAction *pinnedOnly = findActionByText(win, MainWindow::tr("Pinned only"));
    QVERIFY(pinnedOnly);
    pinnedOnly->setChecked(true);
    QVERIFY(!search->text().isEmpty());

    QTest::keyClick(win, Qt::Key_Escape);
    QVERIFY(search->text().isEmpty());
    QVERIFY(win->isVisible());
    QVERIFY(pinnedOnly->isChecked());

    QTest::keyClick(win, Qt::Key_Escape);
    QVERIFY(!pinnedOnly->isChecked());
    QVERIFY(win->isVisible());

    QTest::keyClick(win, Qt::Key_Escape);
    QVERIFY(!win->isVisible());

    // Re-show and verify stale-record recovery: pasting id1 bumped id1 to row 0,
    // so locate id1/id2 dynamically; select id2 first (preview populates),
    // delete id1 directly from SQLite without model notification, then select
    // the stale id1 row -> preview must clear, never keep id2's text.
    win->show();
    QVERIFY(QTest::qWaitForWindowExposed(win));
    QTRY_COMPARE(model->rowCount(), 2);
    const int rowOfId1 = model->rowForId(id1);
    const int rowOfId2 = model->rowForId(id2);
    QVERIFY(rowOfId1 >= 0 && rowOfId2 >= 0);
    const QModelIndex idx2 = model->index(rowOfId2, 0);
    const QModelIndex idx1 = model->index(rowOfId1, 0);

    list->setCurrentIndex(idx2);
    QTest::qWait(20);
    QCOMPARE(previewEdit->toPlainText(), QStringLiteral("beta release note"));

    {
        QSqlQuery del(env.ctx->storage()->database());
        del.prepare(QStringLiteral("DELETE FROM entries WHERE id = :id"));
        del.bindValue(QStringLiteral(":id"), id1);
        QVERIFY(del.exec());
    }
    list->setCurrentIndex(idx1);
    QTest::qWait(20);
    QCOMPARE(previewStack->currentIndex(), 0); // empty state, not stale beta text
    QAction *pasteAction = findActionByText(win, MainWindow::tr("Paste"));
    QAction *copyAction = findActionByText(win, MainWindow::tr("Copy"));
    QAction *pinAction = findActionByText(win, MainWindow::tr("Pin"));
    QAction *deleteAction = findActionByText(win, MainWindow::tr("Delete"));
    QVERIFY(pasteAction && copyAction && pinAction && deleteAction);
    QVERIFY(!pasteAction->isEnabled());
    QVERIFY(!copyAction->isEnabled());
    QVERIFY(!pinAction->isEnabled());
    QVERIFY(!deleteAction->isEnabled());

    // Activating the stale row refreshes the model instead of crashing or saving search.
    win->pasteEntry(id1);
    QTRY_COMPARE(model->rowCount(), 1);
    QCOMPARE(model->index(0, 0).data(ClipboardListModel::IdRole).toLongLong(), id2);
}

void TestTaskFlows::flow3PaletteEscapeRestoresFocusAndEmptySelectionNoOps()
{
    IsolatedContext env;
    QVERIFY(env.init());
    const qint64 id1 = env.addText(QStringLiteral("palette target"), 1700000001000LL);
    QVERIFY(id1 > 0);

    MainWindow *win = env.ctx->window();
    win->show();
    QVERIFY(QTest::qWaitForWindowExposed(win));
    auto *list = findHistoryList(win);
    QVERIFY(list);

    // Focus list, open palette via Ctrl+K, dismiss with Escape -> focus returns to list.
    list->setFocus();
    QVERIFY(list->hasFocus());
    QTimer::singleShot(0, win, [&] {
        auto *palette = qobject_cast<CommandPalette *>(QApplication::activeModalWidget());
        QVERIFY(palette);
        QTest::keyClick(palette, Qt::Key_Escape);
    });
    QTest::keyClick(win, Qt::Key_K, Qt::ControlModifier);
    QTRY_VERIFY(QApplication::activeModalWidget() == nullptr);
    QTRY_VERIFY(list->hasFocus());

    // With no valid selection, selection-scoped palette commands safely no-op.
    list->clearSelection();
    QTest::qWait(20);
    QTimer::singleShot(0, win, [&] {
        auto *palette = qobject_cast<CommandPalette *>(QApplication::activeModalWidget());
        QVERIFY(palette);
        auto *input = palette->findChild<QLineEdit *>();
        QVERIFY(input);
        QTest::keyClicks(input, QStringLiteral(">pin"));
        QTest::keyClick(input, Qt::Key_Return);
    });
    QTest::keyClick(win, Qt::Key_K, Qt::ControlModifier);
    QTRY_VERIFY(QApplication::activeModalWidget() == nullptr);
    QTRY_VERIFY(list->hasFocus());

    ClipboardRecord afterPin;
    QVERIFY(env.ctx->storage()->fetchFull(id1, &afterPin));
    QVERIFY(!afterPin.pinned);

    QTimer::singleShot(0, win, [&] {
        auto *palette = qobject_cast<CommandPalette *>(QApplication::activeModalWidget());
        QVERIFY(palette);
        auto *input = palette->findChild<QLineEdit *>();
        QVERIFY(input);
        QTest::keyClicks(input, QStringLiteral(">group UnusedGroup"));
        QTest::keyClick(input, Qt::Key_Return);
    });
    QTest::keyClick(win, Qt::Key_K, Qt::ControlModifier);
    QTRY_VERIFY(QApplication::activeModalWidget() == nullptr);
    QTRY_VERIFY(list->hasFocus());
    QVERIFY(env.ctx->bookmarks()->groups().isEmpty());
}

void TestTaskFlows::flow4PinGroupDeleteUndoAndDeletedGroupFilter()
{
    IsolatedContext env;
    QVERIFY(env.init());
    const qint64 id1 = env.addText(QStringLiteral("organize me"), 1700000001000LL);
    const qint64 id2 = env.addText(QStringLiteral("other entry"), 1700000002000LL);
    QVERIFY(id1 > 0 && id2 > 0);

    MainWindow *win = env.ctx->window();
    win->show();
    QVERIFY(QTest::qWaitForWindowExposed(win));
    auto *list = findHistoryList(win);
    QVERIFY(list);
    auto *model = qobject_cast<ClipboardListModel *>(list->model());
    QVERIFY(model);
    QTRY_COMPARE(model->rowCount(), 2);

    // Select id1 (row 1, older), pin it via toolbar action.
    list->setCurrentIndex(model->index(1, 0));
    QTest::qWait(20);
    QAction *pinAction = findActionByText(win, MainWindow::tr("Pin"));
    QVERIFY(pinAction && pinAction->isEnabled());
    pinAction->trigger();
    ClipboardRecord pinnedRec;
    QVERIFY(env.ctx->storage()->fetchFull(id1, &pinnedRec));
    QVERIFY(pinnedRec.pinned);
    QVERIFY(pinAction->isChecked());

    // Assign id1 to "FlowGroup" via Ctrl+K `>group FlowGroup`.
    QTimer::singleShot(0, win, [&] {
        auto *palette = qobject_cast<CommandPalette *>(QApplication::activeModalWidget());
        QVERIFY(palette);
        auto *input = palette->findChild<QLineEdit *>();
        QVERIFY(input);
        QTest::keyClicks(input, QStringLiteral(">group FlowGroup"));
        QTest::keyClick(input, Qt::Key_Return);
    });
    QTest::keyClick(win, Qt::Key_K, Qt::ControlModifier);
    QTRY_VERIFY(QApplication::activeModalWidget() == nullptr);
    QCOMPARE(env.ctx->bookmarks()->groups().size(), 1);
    const qint64 groupId = env.ctx->bookmarks()->groups().first().id;
    QVERIFY(env.ctx->bookmarks()->groupIdsForEntry(id1).contains(groupId));

    // Filter by FlowGroup via GroupsDock, then delete FlowGroup -> stale group
    // filter must clear automatically so id2 becomes visible again.
    auto *dock = win->findChild<GroupsDock *>();
    QVERIFY(dock);
    emit dock->groupSelected(groupId);
    QVERIFY(model->filter().groupId.has_value());
    QCOMPARE(model->filter().groupId.value(), groupId);
    QTRY_COMPARE(model->rowCount(), 1);
    QCOMPARE(model->index(0, 0).data(ClipboardListModel::IdRole).toLongLong(), id1);

    QVERIFY(env.ctx->bookmarks()->deleteGroup(groupId));
    QTRY_COMPARE(model->rowCount(), 2);
    QVERIFY(!model->filter().groupId.has_value());

    // Re-assign id1 to "KeepGroup", delete via Delete key while list has focus,
    // then click Undo on the toast and confirm entry + pin + group return.
    const qint64 keepId = env.ctx->bookmarks()->createGroup(QStringLiteral("KeepGroup"));
    QVERIFY(keepId > 0);
    QVERIFY(env.ctx->bookmarks()->assignEntry(id1, keepId));

    const int row1 = model->index(0, 0).data(ClipboardListModel::IdRole).toLongLong() == id1 ? 0 : 1;
    list->setCurrentIndex(model->index(row1, 0));
    win->activateWindow();
    list->setFocus();
    QTRY_VERIFY(list->hasFocus());
    QTest::keyClick(list, Qt::Key_Delete);
    QTRY_COMPARE(model->rowCount(), 1);
    QVERIFY(!env.ctx->storage()->fetchFull(id1, &pinnedRec));

    QPushButton *undoBtn = findButtonByText(win, MainWindow::tr("Undo"));
    QVERIFY(undoBtn);
    undoBtn->click();
    QTRY_COMPARE(model->rowCount(), 2);

    ClipboardRecord restored;
    QVERIFY(env.ctx->storage()->fetchFull(id1, &restored));
    QVERIFY(restored.pinned);
    QVERIFY(env.ctx->bookmarks()->groupIdsForEntry(id1).contains(keepId));
}

void TestTaskFlows::flowAppearanceKnobsApplyInstantlyAndPersist()
{
    IsolatedContext env;
    QVERIFY(env.init());

    SettingsDialog dialog(*env.ctx);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    SettingsManager *settings = env.ctx->settings();

    // Corner radius, density, preview style, opacity and accent all save the
    // moment their control changes — no Apply needed — and reset with the page.
    QSpinBox *radius = nullptr;
    QSpinBox *opacity = nullptr;
    for (QSpinBox *spin : dialog.findChildren<QSpinBox *>()) {
        if (spin->accessibleName() == SettingsDialog::tr("Corner radius"))
            radius = spin;
        if (spin->accessibleName() == SettingsDialog::tr("Window opacity"))
            opacity = spin;
    }
    QVERIFY(radius && opacity);
    QSignalSpy changed(settings, &SettingsManager::changed);
    radius->setValue(9);
    QCOMPARE(settings->cornerRadius(), 9);
    opacity->setValue(85);
    QCOMPARE(settings->windowOpacityPercent(), 85);
    QCOMPARE(UiHelpers::windowOpacityPercent(), 85); // applied at once
    QCOMPARE(changed.count(), 2);

    QComboBox *density = nullptr;
    QComboBox *rowStyle = nullptr;
    QComboBox *accent = nullptr;
    for (QComboBox *combo : dialog.findChildren<QComboBox *>()) {
        if (combo->accessibleName() == SettingsDialog::tr("Layout density"))
            density = combo;
        if (combo->accessibleName() == SettingsDialog::tr("Item preview style"))
            rowStyle = combo;
        if (combo->accessibleName() == SettingsDialog::tr("Accent color"))
            accent = combo;
    }
    QVERIFY(density && rowStyle && accent);
    density->setCurrentIndex(density->findData(QStringLiteral("compact")));
    QCOMPARE(settings->listDensity(), QStringLiteral("compact"));
    rowStyle->setCurrentIndex(rowStyle->findData(QStringLiteral("extended")));
    QCOMPARE(settings->rowStyle(), QStringLiteral("extended"));

    // A top-level window shown while a non-default opacity is stored gets it.
    QWidget window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    // The platform window stores the opacity in 8-bit steps (85 % → 216/255).
    QVERIFY(qAbs(window.windowOpacity() - 0.85) < 0.01);
    opacity->setValue(100);
    QCOMPARE(window.windowOpacity(), 1.0); // open windows follow the change

    // The settings survive a fresh manager reading the same config file.
    {
        SettingsManager reloaded;
        QCOMPARE(reloaded.cornerRadius(), 9);
        QCOMPARE(reloaded.listDensity(), QStringLiteral("compact"));
        QCOMPARE(reloaded.rowStyle(), QStringLiteral("extended"));
    }

    // Reset puts the page back to its defaults and the controls follow.
    QPushButton *reset = nullptr;
    for (QPushButton *button : dialog.findChildren<QPushButton *>()) {
        if (button->accessibleName() == SettingsDialog::tr("Reset Appearance page to defaults"))
            reset = button;
    }
    QVERIFY(reset);
    QTest::mouseClick(reset, Qt::LeftButton);
    QCOMPARE(settings->cornerRadius(), 4);
    QCOMPARE(settings->listDensity(), QStringLiteral("comfortable"));
    QCOMPARE(settings->rowStyle(), QStringLiteral("double"));
    QCOMPARE(settings->windowOpacityPercent(), 100);
    QCOMPARE(radius->value(), 4); // the controls re-read the stored values
    QCOMPARE(density->currentData().toString(), QStringLiteral("comfortable"));
    // Leave the shared token state where the other cases expect it.
    DesignTokens::setDensity(DesignTokens::Density::Comfortable);
    DesignTokens::setCornerRadius(4);
}

void TestTaskFlows::appearancePageIsKeyboardReachable()
{
    IsolatedContext env;
    QVERIFY(env.init());
    SettingsDialog dialog(*env.ctx);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));

    // Every control on the Appearance page takes keyboard focus (no NoFocus
    // strays), and Tab from the first control walks a chain of focused
    // controls that all belong to the dialog without leaving it.
    QWidget *appearancePage = nullptr;
    for (QWidget *widget : dialog.findChildren<QWidget *>()) {
        if (widget->objectName().isEmpty() && widget->layout()
            && widget->findChildren<QComboBox *>().size() > 4) {
            appearancePage = widget;
            break;
        }
    }
    QVERIFY(appearancePage);
    const QList<QWidget *> controls = appearancePage->findChildren<QWidget *>();
    int interactive = 0;
    for (QWidget *widget : controls) {
        const bool isControl = qobject_cast<QComboBox *>(widget) || qobject_cast<QSpinBox *>(widget)
            || qobject_cast<QAbstractButton *>(widget) || qobject_cast<QLineEdit *>(widget);
        if (!isControl || !widget->isEnabled())
            continue;
        ++interactive;
        QVERIFY2(widget->focusPolicy() != Qt::NoFocus, qPrintable(widget->metaObject()->className()));
    }
    QVERIFY(interactive >= 15);

    // Tab through: focus never escapes the modal dialog, and every stop is a
    // control with a name or label an assistive technology can announce.
    QComboBox *first = appearancePage->findChild<QComboBox *>();
    QVERIFY(first);
    first->setFocus();
    QWidget *previous = first;
    for (int step = 0; step < 40; ++step) {
        QTest::keyClick(&dialog, Qt::Key_Tab);
        QWidget *focused = QApplication::focusWidget();
        QVERIFY(focused);
        QVERIFY(focused == &dialog || focused->window() == &dialog);
        if (focused->accessibleName().isEmpty() && focused->accessibleDescription().isEmpty()
            && focused->toolTip().isEmpty() && focused->windowTitle().isEmpty()) {
            // Buttons and checkboxes carry their text; combos and spins on this
            // page carry an accessible name or a tooltip with the same text.
            // ... and the page's scroll area names itself as such.
            QVERIFY2(qobject_cast<QPushButton *>(focused) || qobject_cast<QCheckBox *>(focused)
                         || (qobject_cast<QScrollArea *>(focused)
                             && !focused->accessibleName().isEmpty()),
                     qPrintable(QString::fromLatin1(focused->metaObject()->className())));
        }
        previous = focused;
    }
    Q_UNUSED(previous);

    // Escape closes the dialog; the appearance choices already applied stay.
    QTest::keyClick(&dialog, Qt::Key_Escape);
    QVERIFY(!dialog.isVisible());
}

void TestTaskFlows::flow5SettingsSearchEscapeAndRestorePage()
{
    IsolatedContext env;
    QVERIFY(env.init());

    SettingsDialog dialog(*env.ctx);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));

    QLineEdit *search = findSearchField(&dialog, SettingsDialog::tr("Search settings"));
    QListWidget *sidebar = dialog.findChild<QListWidget *>();
    QVERIFY(search && sidebar);
    const int initialRow = sidebar->currentRow();
    QCOMPARE(initialRow, 0);

    // Mutate an option on General so we can verify Escape on non-empty search
    // clears the search instead of closing the dialog and discarding changes.
    QCheckBox *startVisible = nullptr;
    for (QCheckBox *cb : dialog.findChildren<QCheckBox *>()) {
        if (cb->text().contains(QStringLiteral("Show history window"), Qt::CaseInsensitive)
            || cb->text().contains(SettingsDialog::tr("Show window on launch"), Qt::CaseInsensitive)) {
            startVisible = cb;
            break;
        }
    }
    if (!startVisible)
        startVisible = dialog.findChild<QCheckBox *>();
    QVERIFY(startVisible);
    const bool originalChecked = startVisible->isChecked();
    startVisible->setChecked(!originalChecked);

    // Ctrl+F focuses settings search.
    sidebar->setFocus();
    QTest::keyClick(&dialog, Qt::Key_F, Qt::ControlModifier);
    QVERIFY(search->hasFocus());

    // Filtering hides non-matching pages and switches away from row 0.
    QTest::keyClicks(search, QStringLiteral("privacy"));
    QVERIFY(sidebar->isRowHidden(0));
    QVERIFY(sidebar->currentRow() != 0);

    // First Escape clears the non-empty search, keeps dialog open, restores all
    // sidebar rows, returns to the original page, and preserves unsaved edits.
    QTest::keyClick(&dialog, Qt::Key_Escape);
    QVERIFY(dialog.isVisible());
    QVERIFY(search->text().isEmpty());
    QVERIFY(!sidebar->isRowHidden(0));
    QCOMPARE(sidebar->currentRow(), initialRow);
    QCOMPARE(startVisible->isChecked(), !originalChecked);

    // Non-matching query displays "No matching settings"; Escape clears it, then
    // a second Escape closes the dialog.
    QTest::keyClicks(search, QStringLiteral("xyznonexistent"));
    bool foundNoMatchLabel = false;
    for (QLabel *label : dialog.findChildren<QLabel *>()) {
        if (label->text() == SettingsDialog::tr("No matching settings"))
            foundNoMatchLabel = true;
    }
    QVERIFY(foundNoMatchLabel);

    QTest::keyClick(&dialog, Qt::Key_Escape);
    QVERIFY(dialog.isVisible());
    QVERIFY(search->text().isEmpty());

    QTest::keyClick(&dialog, Qt::Key_Escape);
    QVERIFY(!dialog.isVisible());
    QCOMPARE(dialog.result(), int(QDialog::Rejected));
}

void TestTaskFlows::settingsSpinEditorsStayCenteredWithTheirLabels()
{
    IsolatedContext env;
    QVERIFY(env.init());

    SettingsDialog dialog(*env.ctx);
    dialog.resize(960, 720);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));

    QListWidget *sidebar = dialog.findChild<QListWidget *>();
    QVERIFY(sidebar);

    int spinsChecked = 0;
    int editsChecked = 0;
    int combosChecked = 0;
    // Hidden stack pages have not been laid out, so each page is shown before
    // its editors are measured against the control that owns them.
    for (int row = 0; row < sidebar->count(); ++row) {
        if (sidebar->isRowHidden(row))
            continue;
        sidebar->setCurrentRow(row);
        QTest::qWait(20);

        for (QSpinBox *spin : dialog.findChildren<QSpinBox *>()) {
            if (!spin->isVisible())
                continue;
            QLineEdit *edit = spin->findChild<QLineEdit *>();
            QVERIFY(edit);
            QVERIFY2(spin->minimumHeight() >= DesignTokens::TouchTargetCompact,
                     qPrintable(spin->accessibleName()));
            // The spin box places this editor. A touch-target minimum on the
            // child makes it taller than the field and drops the value text.
            QCOMPARE(edit->minimumHeight(), 0);
            QVERIFY2(edit->geometry().bottom() < spin->height(),
                     qPrintable(QStringLiteral("%1 edit %2x%3 in spin %4")
                                    .arg(spin->text())
                                    .arg(edit->width())
                                    .arg(edit->height())
                                    .arg(spin->height())));
            QVERIFY2(qAbs(edit->geometry().center().y() - spin->rect().center().y()) <= 1,
                     qPrintable(QStringLiteral("%1 edit center %2 spin center %3")
                                    .arg(spin->text())
                                    .arg(edit->geometry().center().y())
                                    .arg(spin->rect().center().y())));
            ++spinsChecked;
        }

        for (QComboBox *combo : dialog.findChildren<QComboBox *>()) {
            if (!combo->isVisible() || !combo->isEditable() || !combo->lineEdit())
                continue;
            QLineEdit *edit = combo->lineEdit();
            QCOMPARE(edit->minimumHeight(), 0);
            QVERIFY(edit->geometry().bottom() < combo->height());
            QVERIFY(qAbs(edit->geometry().center().y() - combo->rect().center().y()) <= 1);
            ++combosChecked;
        }

        for (QLineEdit *edit : dialog.findChildren<QLineEdit *>()) {
            if (!edit->isVisible())
                continue;
            QWidget *owner = edit->parentWidget();
            if (qobject_cast<QAbstractSpinBox *>(owner) || qobject_cast<QComboBox *>(owner))
                continue;
            QVERIFY2(edit->minimumHeight() >= DesignTokens::TouchTargetCompact,
                     qPrintable(edit->accessibleName().isEmpty() ? edit->placeholderText()
                                                                 : edit->accessibleName()));
            ++editsChecked;
        }
    }

    QVERIFY(spinsChecked >= 8);
    QVERIFY(editsChecked >= 1);
    QVERIFY(combosChecked >= 1);
}

void TestTaskFlows::flow6RestoreMissingBackupWarnsBeforeOverwrite()
{
    IsolatedContext env;
    QVERIFY(env.init(/*startCtx=*/true));
    const qint64 keepId = env.addText(QStringLiteral("existing entry stays"), 1700000001000LL);
    QVERIFY(keepId > 0);

    // Write a real backup into the configured backup folder.
    QSignalSpy finishedSpy(env.ctx->backupService(), &BackupService::finished);
    QVERIFY(env.ctx->backupService()->runNow());
    QVERIFY(finishedSpy.wait(10000));
    QCOMPARE(finishedSpy.count(), 1);
    QVERIFY(finishedSpy.first().at(0).toBool());
    const QString backupPath = finishedSpy.first().at(1).toString();
    QVERIFY(QFileInfo::exists(backupPath));

    SettingsDialog dialog(*env.ctx);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));

    QPushButton *restoreBtn = findButtonByText(&dialog, SettingsDialog::tr("Restore…"));
    QVERIFY(restoreBtn);

    bool sawMissingWarning = false;
    bool sawOverwritePrompt = false;
    QTimer::singleShot(0, &dialog, [&] {
        auto *restoreDlg = qobject_cast<ExportImportDialogs::RestoreBackupDialog *>(
            QApplication::activeModalWidget());
        QVERIFY(restoreDlg);
        // Remove the selected backup while the picker is open.
        if (QFileInfo(backupPath).isDir())
            QDir(backupPath).removeRecursively();
        else
            QFile::remove(backupPath);
        QVERIFY(!QFileInfo::exists(backupPath));

        QTimer::singleShot(0, &dialog, [&] {
            if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                if (box->text().contains(QStringLiteral("no longer exists")))
                    sawMissingWarning = true;
                if (box->text().contains(QStringLiteral("replaces the current history")))
                    sawOverwritePrompt = true;
                box->accept();
            }
        });
        restoreDlg->accept();
    });
    restoreBtn->click();
    QTRY_VERIFY(sawMissingWarning);
    QVERIFY(!sawOverwritePrompt);

    // History stays untouched.
    ClipboardRecord intact;
    QVERIFY(env.ctx->storage()->fetchFull(keepId, &intact));
    QCOMPARE(intact.textData, QStringLiteral("existing entry stays"));
}

void TestTaskFlows::focusAreasAndModalFocusRestoration()
{
    IsolatedContext env;
    QVERIFY(env.init(/*startCtx=*/true));
    QVERIFY(env.addText(QStringLiteral("focus-area fixture"), 1700000001000LL) > 0);

    MainWindow window(*env.ctx);
    window.resize(1200, 760);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&window));

    QLineEdit *search = findSearchField(&window, MainWindow::tr("Search history"));
    QListView *list = findHistoryList(&window);
    auto *preview = window.findChild<PreviewPane *>();
    auto *groupsDock = window.findChild<GroupsDock *>();
    QVERIFY(search && list && preview && groupsDock);

    // Alt+1..5 move focus across search, list, preview, groups (revealing it if
    // hidden), and timeline.
    QTest::keyClick(&window, Qt::Key_1, Qt::AltModifier);
    QCOMPARE(window.focusWidget(), search);

    QTest::keyClick(&window, Qt::Key_2, Qt::AltModifier);
    QCOMPARE(window.focusWidget(), list);

    QTest::keyClick(&window, Qt::Key_3, Qt::AltModifier);
    QVERIFY(preview->isAncestorOf(window.focusWidget()) || window.focusWidget() == preview);

    groupsDock->hide();
    QTest::keyClick(&window, Qt::Key_4, Qt::AltModifier);
    QVERIFY(groupsDock->isVisible());
    QVERIFY(groupsDock->isAncestorOf(window.focusWidget()));

    // Opening a modal dialog (?) from the history list returns focus to the
    // list when closed with Escape.
    list->setFocus();
    QCOMPARE(window.focusWidget(), list);
    QTimer::singleShot(0, &window, [&] {
        if (QWidget *modal = QApplication::activeModalWidget())
            QTest::keyClick(modal, Qt::Key_Escape);
    });
    QTest::keyClick(&window, Qt::Key_Question);
    QTRY_COMPARE(window.focusWidget(), list);
}

void TestTaskFlows::cheatsheetAndSearchShortcutsWorkFromFocusedViews()
{
    IsolatedContext env;
    QVERIFY(env.init(/*startCtx=*/true));
    QVERIFY(env.addText(QStringLiteral("shortcut fixture"), 1700000003000LL) > 0);

    MainWindow window(*env.ctx);
    window.resize(1200, 760);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&window));

    QLineEdit *search = findSearchField(&window, MainWindow::tr("Search history"));
    QListView *list = findHistoryList(&window);
    auto *groupsDock = window.findChild<GroupsDock *>();
    QVERIFY(search && list && groupsDock);
    QTreeView *groupsTree = groupsDock->findChild<QTreeView *>();
    QVERIFY(groupsTree);
    groupsDock->show();

    for (QWidget *focusTarget : {static_cast<QWidget *>(list),
                                 static_cast<QWidget *>(groupsTree)}) {
        focusTarget->setFocus();
        QCOMPARE(window.focusWidget(), focusTarget);
        bool sawCheatsheet = false;
        QTimer::singleShot(0, &window, [&] {
            if (QWidget *modal = QApplication::activeModalWidget()) {
                sawCheatsheet = true;
                QTest::keyClick(modal, Qt::Key_Escape);
            }
        });
        QTest::keyClick(focusTarget, Qt::Key_Question);
        QTRY_VERIFY(sawCheatsheet);
        QTRY_COMPARE(window.focusWidget(), focusTarget);
    }

    list->setFocus();
    QCOMPARE(window.focusWidget(), list);
    QTest::keyClick(list, Qt::Key_Slash);
    QCOMPARE(window.focusWidget(), search);
}

void TestTaskFlows::tabOrderFollowsTheVisualLayout()
{
    // Tab must walk the header in the order it is painted on screen —
    // search row, command bar, timeline — and reach the history list next.
    // The command bar is constructed after the list it sits above, so
    // without an explicit chain its buttons land at the far end of the tab
    // sequence instead.
    IsolatedContext env;
    QVERIFY(env.init(/*startCtx=*/true));
    QVERIFY(env.addText(QStringLiteral("tab-order fixture"), 1700000001000LL) > 0);

    MainWindow window(*env.ctx);
    window.resize(1200, 760);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&window));

    QLineEdit *search = findSearchField(&window, MainWindow::tr("Search history"));
    QListView *list = findHistoryList(&window);
    auto *timeline = window.findChild<TimelineStrip *>();
    auto *preview = window.findChild<PreviewPane *>();
    QVERIFY(search && list && timeline && preview);

    QToolButton *filtersButton = nullptr;
    QToolButton *savedSearches = nullptr;
    for (QToolButton *button : window.findChildren<QToolButton *>()) {
        if (button->accessibleName() == MainWindow::tr("Filter options"))
            filtersButton = button;
        if (button->accessibleName() == MainWindow::tr("Saved searches"))
            savedSearches = button;
    }
    QVERIFY(filtersButton && savedSearches);

    // Command-bar buttons in painted order (More sits between Groups and
    // Settings), walked straight off the bar's layout.
    QList<QWidget *> barButtons;
    if (QWidget *bar = window.findChild<QWidget *>(QStringLiteral("commandBar"))) {
        const auto *barLayout = bar->layout();
        for (int i = 0; barLayout && i < barLayout->count(); ++i) {
            if (auto *button = qobject_cast<QToolButton *>(barLayout->itemAt(i)->widget()))
                barButtons << button;
        }
    }
    QCOMPARE(barButtons.size(), 8); // Paste, Copy, Pin, Delete, Pinned only, Groups, More, Settings

    // A selection enables the primary command buttons (Paste/Copy/Pin/Delete
    // stay disabled without one, and focus navigation skips disabled stops).
    if (QAbstractItemModel *model = list->model()) {
        list->selectionModel()->select(model->index(0, 0),
                                       QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        list->setCurrentIndex(model->index(0, 0));
    }
    QTest::qWait(20);

    // Expected stops in visual order (the filter row is collapsed by default).
    QList<QWidget *> expected;
    expected << search << filtersButton << savedSearches << barButtons << timeline << list;

    search->setFocus(Qt::TabFocusReason);
    QCOMPARE(window.focusWidget(), search);
    for (QWidget *stop : expected) {
        QCOMPARE(QApplication::focusWidget(), stop);
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
    }

    // The stop after the list is the preview — the walk left the header for
    // the content area, never cycling straight back to the search field.
    QVERIFY(window.focusWidget() != search);
    QVERIFY(preview->isAncestorOf(window.focusWidget()) || window.focusWidget() == preview);
}



void TestTaskFlows::narrowShellIsReachableByResize()
{
    // The labeled command bar was the widest row in the window and held the
    // window's minimum at ~840 px, so the 720 px Narrow shell (floating preview
    // drawer, groups overlay, icon-only bar) could never be reached by
    // resizing — dead responsive code. Labels must give way to icons before
    // the bar can force a minimum above the breakpoint.
    IsolatedContext env;
    QVERIFY(env.init(/*startCtx=*/true));
    QVERIFY(env.addText(QStringLiteral("narrow-shell fixture"), 1700000001000LL) > 0);

    MainWindow window(*env.ctx);
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QTest::qWait(50);

    // Wide window: labeled primary buttons (More always keeps its label).
    QToolButton *more = nullptr;
    QList<QToolButton *> primary;
    if (QWidget *bar = window.findChild<QWidget *>(QStringLiteral("commandBar"))) {
        for (QToolButton *button : bar->findChildren<QToolButton *>()) {
            if (button->accessibleName() == MainWindow::tr("More actions"))
                more = button;
            else
                primary << button;
        }
    }
    QVERIFY(more && !primary.isEmpty());
    for (QToolButton *button : primary)
        QCOMPARE(button->toolButtonStyle(), Qt::ToolButtonTextBesideIcon);

    // One resize straight into the narrow range — no second attempt needed:
    // the primary buttons' minimum is their icon-only width, so the labeled
    // bar cannot clamp the shrink (saved narrow geometry restores the same
    // way).
    window.resize(640, 600);
    QTest::qWait(50);
    QCOMPARE(window.width(), 640);
    QVERIFY(window.width() < DesignTokens::BreakpointNarrow);
    for (QToolButton *button : primary)
        QCOMPARE(button->toolButtonStyle(), Qt::ToolButtonIconOnly);
    QCOMPARE(more->toolButtonStyle(), Qt::ToolButtonTextBesideIcon);
    // Narrow shell engaged: the preview lives in a floating drawer, not the
    // wide side-by-side splitter.
    if (QDockWidget *previewDock = window.findChild<QDockWidget *>(QStringLiteral("previewDock")))
        QVERIFY(previewDock->isFloating());

    // Growing back restores the labeled bar.
    window.resize(1200, 800);
    QTest::qWait(50);
    for (QToolButton *button : primary)
        QCOMPARE(button->toolButtonStyle(), Qt::ToolButtonTextBesideIcon);
}

void TestTaskFlows::searchEnterPastesTheFirstMatch()
{
    IsolatedContext env;
    QVERIFY(env.init());
    const qint64 id = env.addText(QStringLiteral("alpha clipboard note"), 1700000001000LL);
    QVERIFY(env.addText(QStringLiteral("beta release note"), 1700000002000LL) > 0);
    QVERIFY(id > 0);

    MainWindow *win = env.ctx->window();
    QVERIFY(win);
    win->show();
    QVERIFY(QTest::qWaitForWindowExposed(win));
    QLineEdit *search = findSearchField(win, MainWindow::tr("Search history"));
    auto *list = findHistoryList(win);
    QVERIFY(search && list);
    auto *model = qobject_cast<ClipboardListModel *>(list->model());
    QVERIFY(model);
    QTRY_COMPARE(model->rowCount(), 2);

    QGuiApplication::clipboard()->clear();
    search->setFocus();
    QTest::keyClicks(search, QStringLiteral("alpha"));
    QTest::keyClick(search, Qt::Key_Return);
    QTRY_COMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("alpha clipboard note"));
    QVERIFY(win->isVisible()); // IsolatedContext turns close-after-paste off
}

void TestTaskFlows::filterSelectsTheFirstMatchAndCtrlCCopiesIt()
{
    IsolatedContext env;
    QVERIFY(env.init());
    QVERIFY(env.addText(QStringLiteral("alpha clipboard note"), 1700000001000LL) > 0);
    QVERIFY(env.addText(QStringLiteral("beta release note"), 1700000002000LL) > 0);

    MainWindow *win = env.ctx->window();
    QVERIFY(win);
    win->show();
    QVERIFY(QTest::qWaitForWindowExposed(win));
    QLineEdit *search = findSearchField(win, MainWindow::tr("Search history"));
    auto *list = findHistoryList(win);
    auto *preview = win->findChild<PreviewPane *>();
    QVERIFY(search && list && preview);
    auto *model = qobject_cast<ClipboardListModel *>(list->model());
    QVERIFY(model);

    search->setFocus();
    QTest::keyClicks(search, QStringLiteral("beta"));
    QTRY_COMPARE(model->rowCount(), 1);
    QTRY_VERIFY(list->selectionModel()->hasSelection());
    QCOMPARE(list->currentIndex().data(ClipboardListModel::IdRole).toLongLong(),
             model->index(0, 0).data(ClipboardListModel::IdRole).toLongLong());
    auto *previewEdit = preview->findChild<QPlainTextEdit *>();
    QVERIFY(previewEdit);
    QTRY_COMPARE(previewEdit->toPlainText(), QStringLiteral("beta release note"));

    QGuiApplication::clipboard()->clear();
    list->setFocus();
    QTest::keyClick(list, Qt::Key_C, Qt::ControlModifier);
    QTRY_COMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("beta release note"));
    QVERIFY(win->isVisible());
}

void TestTaskFlows::shiftEnterPastesAndKeepsTheWindowOpen()
{
    IsolatedContext env;
    QVERIFY(env.init());
    env.ctx->settings()->setCloseAfterPaste(true);
    QVERIFY(env.addText(QStringLiteral("keep open note"), 1700000001000LL) > 0);

    MainWindow *win = env.ctx->window();
    QVERIFY(win);
    win->show();
    QVERIFY(QTest::qWaitForWindowExposed(win));
    auto *list = findHistoryList(win);
    QVERIFY(list);
    auto *model = qobject_cast<ClipboardListModel *>(list->model());
    QVERIFY(model);
    QTRY_COMPARE(model->rowCount(), 1);
    QTRY_VERIFY(list->selectionModel()->hasSelection());

    QGuiApplication::clipboard()->clear();
    list->setFocus();
    QTest::keyClick(list, Qt::Key_Return, Qt::ShiftModifier);
    QTRY_COMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("keep open note"));
    QVERIFY(win->isVisible());
}

void TestTaskFlows::settingsClearHistoryKeepsPinnedEntries()
{
    // The maintenance button and its confirmation both promise "Pinned
    // stays" — the clear must not delete pinned entries.
    IsolatedContext env;
    QVERIFY(env.init());

    const qint64 pinnedId = env.addText(QStringLiteral("pinned keeper"), 1700000000);
    const qint64 looseId = env.addText(QStringLiteral("loose note"), 1700000001);
    QVERIFY(pinnedId > 0 && looseId > 0);
    QVERIFY(env.ctx->storage()->setPinned(pinnedId, true));

    SettingsDialog dialog(*env.ctx);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));

    QPushButton *clearButton = nullptr;
    for (QPushButton *button : dialog.findChildren<QPushButton *>()) {
        if (button->text() == SettingsDialog::tr("Clear history (keep pinned)"))
            clearButton = button;
    }
    QVERIFY(clearButton);

    // Answer the modal confirmation with Yes as soon as it opens.
    QTimer::singleShot(0, this, [] {
        for (QWidget *widget : QApplication::topLevelWidgets()) {
            if (QMessageBox *box = qobject_cast<QMessageBox *>(widget)) {
                if (QAbstractButton *yes = box->button(QMessageBox::Yes))
                    yes->click();
            }
        }
    });
    clearButton->click();

    ClipboardRecord pinned;
    QVERIFY(env.ctx->storage()->fetchFull(pinnedId, &pinned));
    QCOMPARE(pinned.textData, QStringLiteral("pinned keeper"));
    QVERIFY(pinned.pinned);
    ClipboardRecord loose;
    QVERIFY(!env.ctx->storage()->fetchFull(looseId, &loose));
}

QTEST_MAIN(TestTaskFlows)
#include "tst_taskflows.moc"
