#pragma once

#include "BookmarkManager.h"

#include <QPointer>
#include <QDockWidget>

class IClipboardStorage;
class GroupTreeModel;
class QAction;
class QPushButton;
class QTreeView;

// Left dock: the favorites group tree. Supports create/rename/delete/recolor/
// re-icon groups, drag entries from the history list onto a group, and
// drag groups onto other groups to re-parent them.
class GroupsDock : public QDockWidget {
    Q_OBJECT
public:
    explicit GroupsDock(BookmarkManager *bookmarks, QWidget *parent = nullptr,
                        IClipboardStorage *storage = nullptr);

    // U15/§7 focus area: keyboard lands in the group tree.
    void focusTree();
    // U10 groups overlay: under Medium/Narrow the dock floats as a drawer
    // instead of squeezing the list. Driven by MainWindow::applyResponsiveMode;
    // idempotent, keeps visibility, drawer width follows the parent window.
    void setOverlayMode(bool overlay);
    bool isOverlayMode() const { return m_overlayMode; }

    signals:
        void groupSelected(qint64 groupId); // 0 = show everything
        void entriesDropped(const QList<qint64> &entryIds, qint64 groupId);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void newGroup();
    void editSelected(); // rename + color + icon
    void deleteSelected();
    void onSelectionChanged();
    void updateEmptyState(); // U13 empty state
    void updateActionStates(); // edit/delete only act on a selected group
    void fitOverlayWidth(); // drawer width follows the host window

    BookmarkManager *m_bookmarks = nullptr;
    GroupTreeModel *m_model = nullptr;
    QTreeView *m_tree = nullptr;
    QWidget *m_emptyState = nullptr; // U13 empty state overlay
    QPushButton *m_showAllButton = nullptr;
    QAction *m_editAction = nullptr;
    QAction *m_deleteAction = nullptr;
    QPointer<QWidget> m_host; // the window the drawer sizes itself against
    int m_defaultTreeIndentation = 0; // Restore the style's spacing outside overlay mode.
    bool m_overlayMode = false; // U10: floating drawer under Medium/Narrow
};
