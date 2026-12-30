#pragma once

#include "DesignTokens.h"
#include "ExportImportDialogs.h"
#include "FilterSpec.h"

#include <QMainWindow>
#include <QPointer>

#include <functional>

class ApplicationContext;
class ClipboardListModel;
class EntryDelegate;
class GroupsDock;
class PreviewPane;
class QAction;
class QComboBox;
class QDockWidget;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListView;
class QSplitter;
class QShowEvent;
class QTimer;
class QToolBar;
class QToolButton;
class QVBoxLayout;
class CommandPalette;
class TimelineStrip;

// Two-pane history window: filter bar on top, entry list (infinite scroll) in
// the middle, full payload preview on the right; optional groups dock.
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(ApplicationContext &context, QWidget *parent = nullptr);

    void toggleVisibility();
    void applyCurrentFilter();
    void pasteEntry(qint64 entryId);
    // Shift+Enter: paste without hiding the window, even when close-after-paste
    // is on. Kept off pasteEntry() so the palette can still connect the
    // one-argument slot.
    void pasteListedEntry(qint64 entryId, bool keepWindowOpen);
    void refreshAppFilter();
    void refreshTagFilter();
    void applySavedSearch(const FilterSpec &filter);
    void openSettings();
    void clearHistory();
    // U11 expire-sweep undo (called by ApplicationContext): toast restoring
    // exactly the swept ids.
    void showExpiredToast(int count, const QList<qint64> &trashedIds);
    // Palette ">export [format]": opens the export dialog, preselected
    // ("images" opens the image-only folder flow).
    void exportHistoryToFormat(const QString &format);
    // Palette ">profile <name>": switches the whole setting set to a saved
    // settings profile (warns when the name is unknown).
    void applyProfileByName(const QString &name);
    // R6 screencast awareness: status-dot indicator plus preview auto-blur
    // while the screen is shared (driven by ScreencastWatcher).
    void setScreencastActive(bool active);

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void changeEvent(QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override; // U15: first-run tour hook
    void hideEvent(QHideEvent *event) override;
    // Keeps the empty-list hint the size of the list viewport.
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void buildUi();
    void connectSignals();
    // Tab order follows the visual order (search row, filter combos, command
    // bar, chips, timeline, list, preview), not the construction order — the
    // command bar is built after the list it sits above.
    void applyTabOrder();
    // Status-bar count of the entries the current filter lists (and how many
    // of them are selected); re-run on every model or selection change.
    void updateStatusCount();
    // Responsive shell (R1): Wide = list + preview side-by-side, Medium =
    // preview bottom drawer, Narrow = single pane + preview dialog/drawer.
    void applyResponsiveMode(int width);
    int shellModeIndex() const { return int(m_shellMode); }
    void saveSplitterForMode();
    void restoreSplitterForMode();
    void updateFilterBarMode();
    // Sizes the bottom/floating preview drawer to the window and caps it so
    // the preview's content sizeHint cannot squeeze the list to one row.
    void layoutPreviewDock();
    int activeFilterCount() const;
    // R2: removable filter chips, bulk-action bar, day headers.
    void rebuildFilterChips();
    struct FilterChip {
        QString label;
        QString accessibleName;
        std::function<void()> clear;
    };
    QVector<FilterChip> currentFilterChips();
    void clearTypeFilter();
    void clearDateFilter();
    void clearAppFilter();
    void clearTagFilter();
    void clearGroupFilter();
    void clearPinnedFilter();
    void clearSensitiveFilter();
    void clearSearchFilter();
    // U13: the no-match empty state's action — resets every filter control at
    // once (combos, group, toggles, search) instead of only the search box.
    void clearAllFilters();
    void updateBulkBar();
    void bulkPin(bool pinned);
    // U10 narrow-combo variant: rebuilds the condensed day combo from the
    // strip's day options and syncs it with the active bar.
    void updateTimelineCombo();    void bulkTag();
    void bulkMoveToGroup();
    void bulkExport();
    // Image-only export flow (U17): folder + manifest, cancelable progress.
    void runImageExport(ExportImportManager::ImageExportRequest::Scope initialScope,
                        const QList<qint64> &selectedIds);
    void bulkDelete();
    void showUndoToast(const QString &message, const std::function<void()> &onUndo);
    void updateEmptyState(); // "no entries yet" vs "nothing matches this filter"
    void onSelectionChanged();
    void onActivated(const QModelIndex &index);
    void pasteCurrent();
    void pasteFirstOrSelected(bool keepWindowOpen);
    void selectFirstListedEntry();
    void copyCurrent();
    void showScopeMenu();
    void showRecentSearches();
    // Records the current search box text in the recent-searches list.
    void commitCurrentSearch();
    void deleteSelected();
    void deleteFiltered(); // bulk delete of everything matching the current filter
    void togglePinSelected();
    void showContextMenu(const QPoint &pos);
    void buildSavedSearchesMenu();
    void updateActionStates();
    void openPalette();
    void openSnippetDialog();
    void openTransformChain();
    void openCheatsheet(); // U15 shortcut reference (`?`)
    void openTour(); // U15 first-run tour (also on first launch, once)
    void openDashboard(); // P2-A local usage dashboard (aggregates only)
    // U15 first-launch hook: offers the tour once, then never again.
    void maybeShowFirstRunTour();
    // U15/§7 focus areas: 0 = search, 1 = list, 2 = preview, 3 = groups, 4 = timeline.
    void focusArea(int index);
    void repositionCenteredOnActiveScreen();

    ApplicationContext &m_ctx;
    ClipboardListModel *m_model = nullptr;
    EntryDelegate *m_delegate = nullptr;
    PreviewPane *m_preview = nullptr;
    GroupsDock *m_groupsDock = nullptr;
    QListView *m_list = nullptr;
    QLineEdit *m_search = nullptr;
    QAction *m_scopeAction = nullptr;
    QAction *m_recentSearchAction = nullptr;
    int m_searchScope = 0; // FilterSpec::SearchScope value
    QLabel *m_queryHint = nullptr;
    QWidget *m_chipRow = nullptr; // R2: removable active-filter chips
    QHBoxLayout *m_chipLayout = nullptr;
    QWidget *m_bulkBar = nullptr; // R2: bulk actions for multi-select
    QLabel *m_bulkCount = nullptr;
    QLabel *m_statusCount = nullptr;
    QWidget *m_emptyHint = nullptr; // U13 empty state over the list viewport
    QWidget *m_listSkeleton = nullptr; // U11 shimmer rows while the first page loads
    void showListSkeleton();
    void hideListSkeleton();
    QComboBox *m_typeCombo = nullptr;
    QComboBox *m_dateCombo = nullptr;
    QComboBox *m_appCombo = nullptr;
    QComboBox *m_tagCombo = nullptr;
    QComboBox *m_sortCombo = nullptr;
    QSplitter *m_splitter = nullptr;
    QToolButton *m_savedSearchesButton = nullptr;
    QTimer *m_searchDebounce = nullptr;
    // Responsive shell (R1): filter rows, preview dock, overflow menu.
    QWidget *m_filterWidget = nullptr; // search row
    QWidget *m_filterRow = nullptr; // combo row, collapses into m_filtersButton
    QToolButton *m_filtersButton = nullptr; // "Filters (n)" under Medium/Narrow
    QDockWidget *m_previewDock = nullptr; // Medium: bottom drawer hosting m_preview
    bool m_previewDocked = false; // true while m_preview lives in m_previewDock
    QWidget *m_central = nullptr;
    QVBoxLayout *m_centralLayout = nullptr;
    DesignTokens::ShellMode m_shellMode = DesignTokens::ShellMode::Wide;

    // toolbar / context actions
    QWidget *m_commandBar = nullptr; // slim primary-action bar over the search row
    QVector<QToolButton *> m_commandButtons; // buttons mirroring the bar actions
    // The labeled command bar's minimum width, measured once in buildUi so the
    // label→icon collapse threshold follows the actual font and translations
    // instead of a magic pixel constant (see updateFilterBarMode).
    int m_commandBarLabeledMinWidth = 0;
    QAction *m_pinAction = nullptr;
    QAction *m_copyAction = nullptr;
    QAction *m_pasteAction = nullptr;
    QAction *m_deleteAction = nullptr;
    QAction *m_groupsAction = nullptr;
    QAction *m_pinnedOnlyAction = nullptr;
    QAction *m_sensitiveAction = nullptr; // audit view: sensitive entries only
    QAction *m_deleteFilteredAction = nullptr;
    QToolButton *m_moreButton = nullptr; // "More" overflow under Medium/Narrow
    QVector<QAction *> m_overflowActions; // moved into m_moreButton off Wide

    qint64 m_selectedId = 0;
    qint64 m_groupFilter = 0; // 0 = all
    bool m_tourChecked = false; // U15: first-launch tour offered at most once
    ExportImportDialogs::DateRange m_lastRange;
    CommandPalette *m_palette = nullptr;
    QPointer<QWidget> m_paletteReturnFocus;
    TimelineStrip *m_timeline = nullptr;
    QComboBox *m_timelineCombo = nullptr; // U10: condensed day filter under Narrow
    QWidget *m_shareDot = nullptr; // R6: screencast indicator, bar shows iff set
};
