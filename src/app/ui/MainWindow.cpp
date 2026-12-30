#include "MainWindow.h"

#include "../ApplicationContext.h"
#include "../AutoPaster.h"
#include "../ScriptActionManager.h"
#include "../SettingsManager.h"
#include "SnippetManager.h"
#include "TransformEngine.h"
#include "BookmarkManager.h"
#include "ClipboardListModel.h"
#include "DesignTokens.h"
#include "EntryDelegate.h"
#include "ExportImportDialogs.h"
#include "GroupsDock.h"
#include "PreviewPane.h"
#include "SearchEngine.h"
#include "SettingsDialog.h"
#include "SnippetDialog.h"
#include "StorageManager.h"
#include "CommandPalette.h"
#include "DashboardDialog.h"
#include "FirstRunTour.h"
#include "ShortcutCheatsheet.h"
#include "TimelineStrip.h"
#include "TransformChainDialog.h"
#include "UiHelpers.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDrag>
#include <QFileDialog>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QItemSelectionModel>
#include <QInputDialog>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPointer>
#include <QRegularExpression>
#include <QScreen>
#include <QSplitter>
#include <QStatusBar>
#include <QTimer>
#include <QDockWidget>
#include <QProgressDialog>
#include <QPushButton>
#include <QResizeEvent>
#include <QShortcut>
#include <QWidgetAction>
#include <QToolBar>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

#include <atomic>

using DateRange = ExportImportDialogs::DateRange;

namespace {

// The empty state is a card, not a full-bleed overlay: center it in the list
// viewport and cap its width so long hints wrap instead of stretching.
void centerEmptyHint(QWidget *hint, QWidget *viewport)
{
    if (!hint || !viewport)
        return;
    hint->adjustSize();
    const int width = qBound(280, qMin(viewport->width(), 620), viewport->width());
    hint->resize(width, hint->height());
    const int x = (viewport->width() - width) / 2;
    const int y = qMax(0, (viewport->height() - hint->height()) / 2);
    hint->move(x, y);
}

// Search scope values come from the settings file as plain ints.
QString scopeLabel(int scope)
{
    switch (static_cast<FilterSpec::SearchScope>(scope)) {
    case FilterSpec::SearchScope::Preview:
        return MainWindow::tr("Preview");
    case FilterSpec::SearchScope::FullText:
        return MainWindow::tr("Full text");
    case FilterSpec::SearchScope::Ocr:
        return MainWindow::tr("OCR");
    case FilterSpec::SearchScope::All:
    default:
        return MainWindow::tr("All text");
    }
}

// The history list keeps the standard drag-out to the Groups dock, but hands
// the drag a compact badge instead of the default full-row snapshot.
class HistoryListView : public QListView {
public:
    using QListView::QListView;

protected:
    void startDrag(Qt::DropActions supportedActions) override
    {
        const QModelIndexList indexes = selectedIndexes();
        if (indexes.isEmpty())
            return;
        QMimeData *data = model()->mimeData(indexes);
        if (!data)
            return;
        auto *drag = new QDrag(this);
        drag->setMimeData(data);
        const QPixmap badge = dragBadge(indexes.size());
        drag->setPixmap(badge);
        // The hotspot is in logical pixels; the pixmap may be scaled for HiDPI.
        const QSize logical = badge.deviceIndependentSize().toSize();
        drag->setHotSpot(QPoint(logical.width() / 2, logical.height() / 2));
        drag->exec(supportedActions, Qt::CopyAction);
    }

private:
    QPixmap dragBadge(int count) const
    {
        const int size = DesignTokens::IconRow + 2 * DesignTokens::SpaceS;
        const qreal ratio = devicePixelRatioF();
        QPixmap pixmap(QSize(size, size) * ratio);
        pixmap.setDevicePixelRatio(ratio);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing, true);
        QColor background = palette().color(QPalette::Highlight);
        background.setAlpha(230);
        painter.setPen(Qt::NoPen);
        painter.setBrush(background);
        painter.drawRoundedRect(QRect(0, 0, size, size), DesignTokens::radiusL(),
                                DesignTokens::radiusL());
        painter.setPen(palette().color(QPalette::HighlightedText));
        painter.drawText(QRect(0, 0, size, size), Qt::AlignCenter, QString::number(count));
        return pixmap;
    }
};
} // namespace

MainWindow::MainWindow(ApplicationContext &context, QWidget *parent)
    : QMainWindow(parent)
    , m_ctx(context)
{
    setWindowTitle(tr("Egoboard — Clipboard History"));
    setWindowIcon(QIcon::fromTheme(QStringLiteral("egoboard"),
                                   QIcon(QStringLiteral(":/icons/egoboard.svg"))));
    setAttribute(Qt::WA_QuitOnClose, false); // closing the window keeps the daemon running
    buildUi();
    connectSignals();
    applyCurrentFilter();

    // Session state (both optional): geometry/splitter and the last filter.
    if (m_ctx.settings()->rememberWindowGeometry()) {
        const QByteArray geometry = m_ctx.settings()->windowGeometry();
        if (!geometry.isEmpty())
            restoreGeometry(geometry);
    }
    applyResponsiveMode(width() > 0 ? width() : 900);
    if (m_ctx.settings()->rememberWindowGeometry())
        restoreSplitterForMode();
    if (m_ctx.settings()->restoreLastFilter()) {
        const FilterSpec saved = FilterSpec::fromJsonString(m_ctx.settings()->lastFilter());
        if (!saved.isTrivial())
            applySavedSearch(saved);
    }
}

void MainWindow::buildUi()
{
    auto *central = new QWidget(this);
    m_central = central;
    auto *layout = new QVBoxLayout(central);
    m_centralLayout = layout;
    UiHelpers::setOuterMargins(layout, &DesignTokens::shellMargin);
    UiHelpers::setTokenSpacing(layout, &DesignTokens::shellSectionGap);

    // --- filter bar: search row + collapsible filter row (U2) ----------------
    m_filterWidget = new QWidget(central);
    auto *filterStack = new QVBoxLayout(m_filterWidget);
    filterStack->setContentsMargins(0, 0, 0, 0);
    filterStack->setSpacing(DesignTokens::SpaceS);

    auto *searchRow = new QHBoxLayout();
    searchRow->setContentsMargins(0, 0, 0, 0);
    searchRow->setSpacing(DesignTokens::SpaceS);

    m_search = new QLineEdit(m_filterWidget);
    m_search->setPlaceholderText(tr("Search history…  •  app:firefox  has:ocr  -word  OR  /regex/"));
    m_search->setClearButtonEnabled(true);
    m_search->setAccessibleName(tr("Search history"));
    m_search->setAccessibleDescription(
        tr("Full-text search over previews, stored text and OCR output. Field filters: "
           "app:, type:, tag:, pinned:, sensitive:, has:ocr, before:, after:. Quote phrases; "
           "-term or NOT term excludes; uppercase OR gives alternatives; /pattern/ matches a "
           "regular expression. Enter pastes the first match; Shift+Enter pastes and keeps "
           "this window open."));
    m_search->setToolTip(m_search->accessibleDescription());
    UiHelpers::styleSearchField(m_search);
    m_search->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    searchRow->addWidget(m_search, 3);

    // Trailing actions inside the search field: search scope and recent queries.
    m_searchScope = m_ctx.settings()->searchScope();
    m_scopeAction = m_search->addAction(QIcon::fromTheme(QStringLiteral("edit-find")),
                                        QLineEdit::TrailingPosition);
    m_scopeAction->setToolTip(tr("Search scope: %1").arg(scopeLabel(m_searchScope)));
    connect(m_scopeAction, &QAction::triggered, this, &MainWindow::showScopeMenu);

    m_recentSearchAction = m_search->addAction(QIcon::fromTheme(QStringLiteral("view-history")),
                                               QLineEdit::TrailingPosition);
    m_recentSearchAction->setToolTip(tr("Recent searches"));
    connect(m_recentSearchAction, &QAction::triggered, this, &MainWindow::showRecentSearches);

    // "Filters (n)": search-first header — the combo row stays collapsed at
    // every width until the toggle asks for it. Active filters stay visible
    // as removable chips, so a collapsed row never hides state.
    m_filtersButton = new QToolButton(m_filterWidget);
    m_filtersButton->setText(tr("Filters"));
    m_filtersButton->setIcon(QIcon::fromTheme(QStringLiteral("view-filter")));
    m_filtersButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_filtersButton->setCheckable(true);
    m_filtersButton->setToolTip(tr("Show or hide type, date, source, tag and sort filters"));
    m_filtersButton->setAccessibleName(tr("Filter options"));
    m_filtersButton->setAccessibleDescription(m_filtersButton->toolTip());
    m_filtersButton->setMinimumHeight(DesignTokens::commandBarHeight());
    UiHelpers::stylePillButton(m_filtersButton, false);
    searchRow->addWidget(m_filtersButton);

    // Saved searches ("smart folders"): apply or store the current filter.
    // Icon-only so the header keeps the search field as its single focus; the
    // tooltip and accessible name carry the label.
    m_savedSearchesButton = new QToolButton(m_filterWidget);
    m_savedSearchesButton->setIcon(QIcon::fromTheme(QStringLiteral("folder-saved-search")));
    m_savedSearchesButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_savedSearchesButton->setFixedSize(DesignTokens::commandBarHeight(),
                                        DesignTokens::commandBarHeight());
    UiHelpers::stylePillButton(m_savedSearchesButton, true);
    m_savedSearchesButton->setPopupMode(QToolButton::InstantPopup);
    m_savedSearchesButton->setToolTip(tr("Saved searches — apply one, or save the current filter combination."));
    m_savedSearchesButton->setAccessibleName(tr("Saved searches"));
    m_savedSearchesButton->setAccessibleDescription(m_savedSearchesButton->toolTip());
    QMenu *searchesMenu = new QMenu(m_savedSearchesButton);
    connect(searchesMenu, &QMenu::aboutToShow, this, &MainWindow::buildSavedSearchesMenu);
    m_savedSearchesButton->setMenu(searchesMenu);
    searchRow->addWidget(m_savedSearchesButton);

    filterStack->addLayout(searchRow);

    m_filterRow = new QWidget(m_filterWidget);
    auto *filterRow = new QHBoxLayout(m_filterRow);
    filterRow->setContentsMargins(0, 0, 0, 0);
    filterRow->setSpacing(DesignTokens::SpaceS);

    const auto comboPolicy = [](QComboBox *combo) {
        combo->setSizePolicy(QSizePolicy::MinimumExpanding, QSizePolicy::Fixed);
        combo->setMinimumHeight(DesignTokens::TouchTargetCompact);
        combo->setMinimumContentsLength(8);
        combo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    };

    m_typeCombo = new QComboBox(m_filterRow);
    m_typeCombo->setAccessibleName(tr("Content type filter"));
    m_typeCombo->addItem(tr("All types"), -1);
    m_typeCombo->addItem(tr("Text"), int(ContentType::Text));
    m_typeCombo->addItem(tr("Rich text"), int(ContentType::RichText));
    m_typeCombo->addItem(tr("Images"), int(ContentType::Image));
    m_typeCombo->addItem(tr("Files"), int(ContentType::Files));
    comboPolicy(m_typeCombo);
    filterRow->addWidget(m_typeCombo);

    m_dateCombo = new QComboBox(m_filterRow);
    m_dateCombo->setAccessibleName(tr("Date range filter"));
    m_dateCombo->addItem(tr("Any time"), 0);
    m_dateCombo->addItem(tr("Today"), 1);
    m_dateCombo->addItem(tr("Yesterday"), 2);
    m_dateCombo->addItem(tr("Past week"), 3);
    m_dateCombo->addItem(tr("Past month"), 4);
    m_dateCombo->addItem(tr("Custom range…"), 99);
    comboPolicy(m_dateCombo);
    filterRow->addWidget(m_dateCombo);
    m_appCombo = new QComboBox(m_filterRow);
    // AppFilterWideMinWidth only in Wide; Medium/Narrow let it shrink (updateFilterBarMode).
    m_appCombo->setMinimumWidth(DesignTokens::AppFilterWideMinWidth);
    m_appCombo->setAccessibleName(tr("Source application filter"));
    m_appCombo->addItem(tr("All sources"), QString());
    refreshAppFilter();
    comboPolicy(m_appCombo);
    filterRow->addWidget(m_appCombo, 1);

    m_tagCombo = new QComboBox(m_filterRow);
    m_tagCombo->setToolTip(tr("Filter by tag — an entry matches when it carries the selected tag."));
    m_tagCombo->setAccessibleName(tr("Tag filter"));
    refreshTagFilter();
    comboPolicy(m_tagCombo);
    filterRow->addWidget(m_tagCombo);

    m_sortCombo = new QComboBox(m_filterRow);
    m_sortCombo->setAccessibleName(tr("Sort order"));
    m_sortCombo->addItem(tr("Newest first"), int(FilterSpec::SortMode::Newest));
    m_sortCombo->addItem(tr("Oldest first"), int(FilterSpec::SortMode::Oldest));
    m_sortCombo->addItem(tr("Most used"), int(FilterSpec::SortMode::MostUsed));
    m_sortCombo->setToolTip(tr("Order of the history list. Most used ranks entries by their use count."));
    {
        const int sortIndex = m_sortCombo->findData(m_ctx.settings()->sortMode());
        if (sortIndex >= 0)
            m_sortCombo->setCurrentIndex(sortIndex);
    }
    comboPolicy(m_sortCombo);
    filterRow->addWidget(m_sortCombo);

    filterStack->addWidget(m_filterRow);
    m_filterRow->setVisible(false);
    connect(m_filtersButton, &QToolButton::toggled, m_filterRow, &QWidget::setVisible);
    layout->addWidget(m_filterWidget);

    // Typed field filters (app:, type:, …) and rejected values, mirrored from
    // the search box so the effective query is visible while typing.
    m_queryHint = UiHelpers::makeHint(QString(), central, /*richText=*/false);
    m_queryHint->setVisible(false);
    layout->addWidget(m_queryHint);

    // R2: removable active-filter chips (one per active filter, × clears it).
    m_chipRow = new QWidget(central);
    m_chipLayout = new QHBoxLayout(m_chipRow);
    m_chipLayout->setContentsMargins(0, 0, 0, 0);
    m_chipLayout->setSpacing(DesignTokens::ChipSpacing);
    m_chipLayout->addStretch(1);
    m_chipRow->setVisible(false);
    layout->addWidget(m_chipRow);

    // Timeline strip: 14-day histogram, click to filter by day
    m_timeline = new TimelineStrip(m_ctx.storage(), central);
    m_timeline->setVisible(m_ctx.settings()->timelineEnabled());
    layout->addWidget(m_timeline);

    // U10 narrow-combo variant: while the strip is collapsed the combo keeps
    // day filtering reachable with click-identical toggle semantics.
    m_timelineCombo = new QComboBox(central);
    m_timelineCombo->setAccessibleName(tr("Filter by day"));
    m_timelineCombo->setAccessibleDescription(
        tr("Condensed timeline: pick a day to filter the history"));
    m_timelineCombo->setMinimumHeight(DesignTokens::TouchTargetCompact);
    m_timelineCombo->hide();
    layout->addWidget(m_timelineCombo);
    connect(m_timelineCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int row) {
                if (!m_timeline || !m_timelineCombo || row < 0)
                    return;
                m_timeline->selectDay(m_timelineCombo->itemData(row).toLongLong());
            });

    // R2: bulk-action bar for multi-select (hidden unless >1 row selected).
    // Sits above the list so the actions appear next to the selection instead
    // of under the preview, where a short window can hide them.
    m_bulkBar = UiHelpers::makeSurface(central);
    auto *bulkLayout = new QHBoxLayout(m_bulkBar);
    bulkLayout->setContentsMargins(DesignTokens::SpaceS, DesignTokens::SpaceXs,
                                  DesignTokens::SpaceS, DesignTokens::SpaceXs);
    bulkLayout->setSpacing(DesignTokens::SpaceS);
    m_bulkCount = new QLabel(m_bulkBar);
    m_bulkCount->setAccessibleName(tr("Selected entries count"));
    bulkLayout->addWidget(m_bulkCount);
    const auto addBulk = [&](const QString &text, const QString &icon, auto handler) {
        auto *button = new QPushButton(QIcon::fromTheme(icon), text, m_bulkBar);
        button->setFlat(true);
        button->setMinimumHeight(DesignTokens::commandBarHeight());
        connect(button, &QPushButton::clicked, this, handler);
        bulkLayout->addWidget(button);
    };
    addBulk(tr("Pin"), QStringLiteral("bookmarks"), [this] { bulkPin(true); });
    addBulk(tr("Unpin"), QStringLiteral("bookmarks"), [this] { bulkPin(false); });
    addBulk(tr("Tag…"), QStringLiteral("tag"), [this] { bulkTag(); });
    addBulk(tr("Group…"), QStringLiteral("folder"), [this] { bulkMoveToGroup(); });
    addBulk(tr("Export…"), QStringLiteral("document-save"), [this] { bulkExport(); });
    addBulk(tr("Delete"), QStringLiteral("edit-delete"), [this] { bulkDelete(); });
    auto *clearSelection = new QPushButton(tr("Clear"), m_bulkBar);
    clearSelection->setFlat(true);
    clearSelection->setMinimumHeight(DesignTokens::commandBarHeight());
    connect(clearSelection, &QPushButton::clicked, this,
            [this] { m_list->selectionModel()->clearSelection(); });
    bulkLayout->addWidget(clearSelection);
    bulkLayout->addStretch(1);
    m_bulkBar->setVisible(false);
    layout->addWidget(m_bulkBar);

    // --- list + preview -----------------------------------------------------
    auto *splitter = new QSplitter(Qt::Horizontal, central);

    m_model = new ClipboardListModel(m_ctx.storage(), this);
    m_delegate = new EntryDelegate(m_ctx.bookmarks(), m_ctx.settings(), this);
    m_delegate->setRowPadding(DesignTokens::rowPaddingForDensity(m_ctx.settings()->listDensity()));
    m_delegate->setRowStyle(DesignTokens::rowStyleFromString(m_ctx.settings()->rowStyle()));

    m_list = new HistoryListView(splitter);
    m_list->setModel(m_model);
    m_list->setItemDelegate(m_delegate);
    m_list->setAccessibleName(tr("Clipboard history"));
    m_list->setAccessibleDescription(
        tr("Entries copied recently; Enter pastes the selected one, Ctrl+C copies it"));
    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_list->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    // Rows span the viewport; the delegate's width hint must never open a
    // second, horizontal scrollbar next to the vertical one.
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setUniformItemSizes(true);
    m_list->setAlternatingRowColors(m_ctx.settings()->alternateRowColors());
    m_list->setLayoutMode(QListView::Batched);
    m_list->setBatchSize(50);
    m_list->setDragEnabled(true);
    m_list->setDragDropMode(QAbstractItemView::DragOnly);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    UiHelpers::enableTouchScroll(m_list); // §7 tail: swipe on touchscreens
    splitter->addWidget(m_list);

    // "No entries yet" / "nothing matches this filter", over the empty viewport.
    m_emptyHint = nullptr;
    m_list->viewport()->installEventFilter(this);
    m_list->installEventFilter(this);

    // U11 skeleton rows while the first page is loading.
    m_listSkeleton = new QWidget(m_list->viewport());
    m_listSkeleton->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    auto *skelLayout = new QVBoxLayout(m_listSkeleton);
    skelLayout->setContentsMargins(DesignTokens::SpaceM, DesignTokens::SpaceS,
                                   DesignTokens::SpaceM, DesignTokens::SpaceS);
    skelLayout->setSpacing(DesignTokens::SpaceXs);
    for (int i = 0; i < 6; ++i) {
        auto *row = UiHelpers::makeSkeleton(m_listSkeleton);
        row->setFixedHeight(DesignTokens::IconRow + DesignTokens::SpaceXs);
        skelLayout->addWidget(row);
    }
    skelLayout->addStretch(1);
    m_listSkeleton->hide();

    m_preview = new PreviewPane(splitter);
    if (m_ctx.scripts()) m_preview->setScriptManager(m_ctx.scripts());
    m_preview->setSettingsManager(m_ctx.settings());
    connect(m_preview, &PreviewPane::copyToClipboardRequested, this,
            [this](const QString &text) {
                if (text.isEmpty())
                    return;
                ClipboardRecord record;
                record.textData = text;
                record.preview = text.left(256);
                m_ctx.autoPaster()->copyToClipboard(record);
            });
    connect(m_preview, &PreviewPane::pinRequested, this, [this](qint64 id) {
        ClipboardRecord rec;
        if (id != 0 && m_ctx.storage()->fetchFull(id, &rec))
            m_ctx.storage()->setPinned(id, !rec.pinned);
    });
    connect(m_preview, &PreviewPane::closeRequested, this, [this] {
        if (m_previewDocked && m_previewDock)
            m_previewDock->hide();
    });
    m_preview->setMinimumWidth(0); // mode-aware: Wide keeps breathing room (applyResponsiveMode)
    splitter->addWidget(m_preview);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 2);
    splitter->setSizes({420, 260});
    m_splitter = splitter;
    layout->addWidget(splitter, 1);

    // Medium/Narrow drawer: PreviewPane is reparented here, never recreated.
    m_previewDock = new QDockWidget(tr("Preview"), central);
    m_previewDock->setObjectName(QStringLiteral("previewDock"));
    m_previewDock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable
                               | QDockWidget::DockWidgetFloatable);
    m_previewDock->setAllowedAreas(Qt::BottomDockWidgetArea | Qt::RightDockWidgetArea);
    m_previewDock->hide();

    central->setLayout(layout);
    setCentralWidget(central);

    // --- command bar --------------------------------------------------------
    // One slim bar over the search field: the four primary actions on the left,
    // the list toggles on the right. Actions remain QAction objects (the
    // palette, shortcuts and enabled states share one source); the buttons are
    // a presentation layer over them, so restyling the bar cannot change what
    // the actions do.
    m_commandBar = new QWidget(central);
    m_commandBar->setObjectName(QStringLiteral("commandBar"));
    auto *barLayout = new QHBoxLayout(m_commandBar);
    // Flush with the search field above: both header rows start at the same
    // x, so the search box and the pill buttons read as one aligned column.
    barLayout->setContentsMargins(0, 0, 0, 0);
    barLayout->setSpacing(DesignTokens::SpaceS);

    auto addCommand = [&](QAction *action) {
        auto *button = new QToolButton(m_commandBar);
        button->setDefaultAction(action);
        UiHelpers::styleCommandPillButton(button, m_ctx.settings()->toolbarIconOnly());
        m_commandButtons.append(button);
        barLayout->addWidget(button);
    };

    QAction *pasteNow = new QAction(QIcon::fromTheme(QStringLiteral("edit-paste")),
                                   tr("Paste"), this);
    pasteNow->setToolTip(tr("Paste into the active window (Enter)"));
    connect(pasteNow, &QAction::triggered, this, &MainWindow::pasteCurrent);
    m_pasteAction = pasteNow;
    addCommand(pasteNow);

    QAction *copyOnly = new QAction(QIcon::fromTheme(QStringLiteral("edit-copy")),
                                   tr("Copy"), this);
    copyOnly->setToolTip(tr("Copy to the clipboard and keep this window open"));
    connect(copyOnly, &QAction::triggered, this, &MainWindow::copyCurrent);
    m_copyAction = copyOnly;
    addCommand(copyOnly);

    QAction *pin = new QAction(QIcon::fromTheme(QStringLiteral("bookmarks")), tr("Pin"), this);
    pin->setToolTip(tr("Keep the selected entry at the top"));
    pin->setCheckable(true);
    connect(pin, &QAction::toggled, this, [this](bool) { togglePinSelected(); });
    m_pinAction = pin;
    addCommand(pin);

    QAction *remove = new QAction(QIcon::fromTheme(QStringLiteral("edit-delete")),
                                 tr("Delete"), this);
    remove->setToolTip(tr("Move the selected entries to the trash (undo available)"));
    connect(remove, &QAction::triggered, this, &MainWindow::deleteSelected);
    m_deleteAction = remove;
    addCommand(remove);

    barLayout->addStretch(1);

    m_pinnedOnlyAction = new QAction(QIcon::fromTheme(QStringLiteral("folder-pin")),
                                    tr("Pinned only"), this);
    m_pinnedOnlyAction->setToolTip(tr("Show only pinned entries"));
    m_pinnedOnlyAction->setCheckable(true);
    connect(m_pinnedOnlyAction, &QAction::toggled, this, [this](bool on) {
        FilterSpec filter = m_model->filter();
        filter.pinnedOnly = on;
        m_model->setFilter(filter);
    });
    addCommand(m_pinnedOnlyAction);

    m_groupsAction = new QAction(QIcon::fromTheme(QStringLiteral("view-choose")),
                                tr("Groups"), this);
    m_groupsAction->setToolTip(tr("Show or hide the groups panel"));
    m_groupsAction->setCheckable(true);
    addCommand(m_groupsAction);

    barLayout->addStretch(1);

    // Secondary actions live in the overflow menu at every width: the bar stays
    // short and nothing is hidden by window size. Built once; the actions keep
    // their state and tooltips.
    m_sensitiveAction = new QAction(QIcon::fromTheme(QStringLiteral("security-medium")),
                                 tr("Audit"), this);
    m_sensitiveAction->setCheckable(true);
    m_sensitiveAction->setToolTip(tr("Audit view: only sensitive entries"));
    connect(m_sensitiveAction, &QAction::toggled, this, [this](bool on) {
        m_sensitiveAction->setToolTip(tr("Audit view: only sensitive entries (%1 flagged)")
                                         .arg(m_ctx.storage()->stats().sensitiveCount));
        FilterSpec filter = m_model->filter();
        filter.sensitiveOnly = on;
        m_model->setFilter(filter);
    });

    m_deleteFilteredAction = new QAction(QIcon::fromTheme(QStringLiteral("edit-delete")),
                                        tr("Delete listed"), this);
    m_deleteFilteredAction->setToolTip(
        tr("Delete every entry shown by the current filter (ask first)"));
    connect(m_deleteFilteredAction, &QAction::triggered, this, &MainWindow::deleteFiltered);

    QAction *paletteAction = new QAction(QIcon::fromTheme(QStringLiteral("system-search")),
                                        tr("Palette"), this);
    paletteAction->setToolTip(tr("Command palette (Ctrl+K) — fast search & paste"));
    connect(paletteAction, &QAction::triggered, this, &MainWindow::openPalette);

    QAction *snipAction = new QAction(QIcon::fromTheme(QStringLiteral("document-edit")),
                                     tr("Snippets"), this);
    snipAction->setToolTip(tr("Snippet templates — {{clipboard}}, {{date}} etc. Local only"));
    connect(snipAction, &QAction::triggered, this, &MainWindow::openSnippetDialog);

    QAction *chainAction = new QAction(QIcon::fromTheme(QStringLiteral("view-refresh")),
                                      tr("Chain"), this);
    chainAction->setToolTip(
        tr("Transform chain — combine multiple transforms with live preview"));
    connect(chainAction, &QAction::triggered, this, &MainWindow::openTransformChain);

    QAction *clearAction = new QAction(QIcon::fromTheme(QStringLiteral("edit-clear-all")),
                                      tr("Clear"), this);
    connect(clearAction, &QAction::triggered, this, &MainWindow::clearHistory);

    // U15 first-run tour re-entry: secondary action, in More at every width.
    QAction *tourAction = new QAction(QIcon::fromTheme(QStringLiteral("help-hint")),
                                     tr("Tour"), this);
    tourAction->setToolTip(tr("Show the first-run introduction tour"));
    connect(tourAction, &QAction::triggered, this, &MainWindow::openTour);

    // P2-A usage dashboard lives in Settings ▸ Usage (and on `>dashboard`);
    // the bar stays reserved for history actions.
    m_overflowActions = {m_sensitiveAction, m_deleteFilteredAction, paletteAction,
                         snipAction, chainAction, tourAction, clearAction};

    m_moreButton = new QToolButton(m_commandBar);
    m_moreButton->setText(tr("More"));
    m_moreButton->setIcon(QIcon::fromTheme(QStringLiteral("application-menu")));
    m_moreButton->setPopupMode(QToolButton::InstantPopup);
    // Always show the label: a bare glyph would leave the only entry point to
    // the secondary actions unreadable. Keep its frame and metrics in step with
    // the primary command buttons.
    UiHelpers::styleCommandPillButton(m_moreButton, false);
    m_moreButton->setToolTip(tr("More actions — audit, palette, snippets, transforms, clear"));
    m_moreButton->setAccessibleName(tr("More actions"));
    auto *overflow = new QMenu(m_moreButton);
    for (QAction *action : m_overflowActions)
        overflow->addAction(action);
    m_moreButton->setMenu(overflow);
    barLayout->addWidget(m_moreButton);

    QAction *settingsAction = new QAction(QIcon::fromTheme(QStringLiteral("configure")),
                                         tr("Settings"), this);
    settingsAction->setToolTip(tr("Open settings"));
    connect(settingsAction, &QAction::triggered, this, &MainWindow::openSettings);
    addCommand(settingsAction);

    // Ctrl+K is registered exactly once, on the window: the action lives in a
    // menu now, not in a toolbar, so the shortcut cannot be ambiguous.
    auto *paletteShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+K")), this);
    connect(paletteShortcut, &QShortcut::activated, this, &MainWindow::openPalette);

    // The search field leads; the primary actions sit under it as one quiet
    // rule so the header reads search-first and the bar never competes with
    // the list for the first screen.
    layout->insertWidget(1, m_commandBar);
    m_commandBar->setFixedHeight(DesignTokens::commandBarHeight());

    // Measure the labeled bar once, at its all-labels width: the label→icon
    // collapse in updateFilterBarMode compares against this number, so the
    // threshold adapts to the real font size and translated labels rather
    // than a magic pixel constant. Measured while unshown by activating the
    // bar's layout directly; sizeHint (not minimumSizeHint) because the
    // button minimums below deliberately no longer carry the label width.
    {
        for (QToolButton *button : m_commandButtons)
            button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        if (auto *barLayout = m_commandBar->layout()) {
            barLayout->activate();
            m_commandBarLabeledMinWidth = m_commandBar->sizeHint().width();
        }
        const bool preferIcons = m_ctx.settings()->toolbarIconOnly();
        for (QToolButton *button : m_commandButtons)
            button->setToolButtonStyle(preferIcons ? Qt::ToolButtonIconOnly
                                                  : Qt::ToolButtonTextBesideIcon);
        // The labeled bar must not hold the window's minimum at its full
        // width: floor each primary button at its icon-only width so a saved
        // narrow window restores in one shot (a single resize otherwise gets
        // clamped once before the collapse engages). Labels never render
        // squeezed: updateFilterBarMode drops them to icons exactly when the
        // bar stops fitting.
        const int iconFloor = DesignTokens::IconM + 2 * DesignTokens::PillPaddingH;
        for (QToolButton *button : m_commandButtons)
            button->setMinimumWidth(iconFloor);
    }

    // --- groups dock --------------------------------------------------------
    m_groupsDock = new GroupsDock(m_ctx.bookmarks(), this, m_ctx.storage());
    addDockWidget(Qt::LeftDockWidgetArea, m_groupsDock);
    m_groupsDock->hide();
    if (auto *groupsTree = m_groupsDock->findChild<QTreeView *>()) {
        groupsTree->installEventFilter(this);
        if (groupsTree->viewport())
            groupsTree->viewport()->installEventFilter(this);
    }
    connect(m_groupsAction, &QAction::toggled, m_groupsDock, &QDockWidget::setVisible);
    connect(m_groupsDock, &GroupsDock::groupSelected, this, [this](qint64 groupId) {
        m_groupFilter = groupId;
        applyCurrentFilter();
    });
    connect(m_groupsDock, &GroupsDock::entriesDropped, this,
            [this](const QList<qint64> &entryIds, qint64 groupId) {
                for (const qint64 id : entryIds)
                    m_ctx.bookmarks()->assignEntry(id, groupId);
                m_delegate->clearGroupCache();
            });
    connect(m_ctx.bookmarks(), &BookmarkManager::membershipChanged, m_delegate,
            &EntryDelegate::clearGroupCache);
    connect(m_ctx.bookmarks(), &BookmarkManager::groupsChanged, this, [this] {
        m_delegate->clearGroupCache();
        if (m_groupFilter != 0) {
            bool stillExists = false;
            for (const BookmarkGroup &group : m_ctx.bookmarks()->groups()) {
                if (group.id == m_groupFilter) {
                    stillExists = true;
                    break;
                }
            }
            if (!stillExists) {
                m_groupFilter = 0;
                applyCurrentFilter();
            }
        }
    });

    // --- status bar -----------------------------------------------------------
    // Always present, like any KDE main window: the keyboard model of the
    // window (search, commands, shortcuts) is stated where it can be found,
    // and the entry count answers "how much is here" without opening Usage.
    auto *status = statusBar();
    status->setSizeGripEnabled(false);
    status->setAccessibleName(tr("Status bar"));
    auto *hints = new QWidget(status);
    auto *hintLayout = new QHBoxLayout(hints);
    hintLayout->setContentsMargins(0, 0, 0, 0);
    hintLayout->setSpacing(DesignTokens::SpaceM);
    // Only keys this window really handles (see keyPressEvent and the
    // shortcuts registered in connectSignals); the cheatsheet lists the rest.
    hintLayout->addWidget(UiHelpers::makeKeyHint(QStringLiteral("Enter"), tr("Paste"), hints));
    hintLayout->addWidget(UiHelpers::makeKeyHint(QStringLiteral("Ctrl+C"), tr("Copy"), hints));
    hintLayout->addWidget(UiHelpers::makeKeyHint(QStringLiteral("Ctrl+K"), tr("Commands"), hints));
    hintLayout->addWidget(UiHelpers::makeKeyHint(QStringLiteral("/"), tr("Search"), hints));
    hintLayout->addWidget(UiHelpers::makeKeyHint(QStringLiteral("?"), tr("Shortcuts"), hints));
    hints->setFocusPolicy(Qt::NoFocus);
    status->addWidget(hints);

    m_statusCount = new QLabel(status);
    m_statusCount->setTextFormat(Qt::PlainText);
    m_statusCount->setAccessibleName(tr("Entry count"));
    status->addPermanentWidget(m_statusCount);
    updateStatusCount();

    // A two-pane window wants side-by-side real estate; 1100 crosses the
    // Wide breakpoint so the preview starts beside the list, not in a drawer.
    resize(1100, 720);
    updateActionStates();
    applyTabOrder();
}

void MainWindow::updateStatusCount()
{
    if (!m_statusCount || !m_model)
        return;
    const int rows = m_model->rowCount();
    const int selected = m_list && m_list->selectionModel()
        ? m_list->selectionModel()->selectedIndexes().size() : 0;
    // The list model pages history in, so the number is what the current
    // filter shows, phrased as "listed" rather than as a total.
    QString text = tr("%n entrie(s) listed", "", rows);
    if (selected > 1)
        text = tr("%n entrie(s) listed, %1 selected", "", rows).arg(selected);
    m_statusCount->setText(text);
}

void MainWindow::applyTabOrder()
{
    // The command bar and the chip row are built after the list they sit
    // above, so the default construction-order focus chain put them at the
    // far end of the Tab sequence. Splice one explicit chain that matches
    // the visual stack: search row, filter combos (skipped while collapsed),
    // command bar, filter chips (re-run when they rebuild), timeline, bulk
    // bar (skipped while hidden), list. Hidden widgets are skipped by focus
    // navigation, so the chain works at every responsive width.
    QWidget *previous = m_search;
    const auto chain = [&](QWidget *next) {
        if (previous && next)
            setTabOrder(previous, next);
        if (next)
            previous = next;
    };
    chain(m_filtersButton);
    chain(m_savedSearchesButton);
    chain(m_typeCombo);
    chain(m_dateCombo);
    chain(m_appCombo);
    chain(m_tagCombo);
    chain(m_sortCombo);
    // Command bar: walk the bar layout, not the button vector, so the chain
    // keeps the visual order (More sits between Groups and Settings).
    if (m_commandBar && m_commandBar->layout()) {
        const auto *barLayout = m_commandBar->layout();
        for (int i = 0; i < barLayout->count(); ++i) {
            if (QWidget *widget = barLayout->itemAt(i)->widget())
                chain(widget);
        }
    }
    // Filter chips are rebuilt dynamically: splice whatever is present.
    for (int i = 0; m_chipLayout && i < m_chipLayout->count(); ++i) {
        if (QWidget *widget = m_chipLayout->itemAt(i)->widget())
            chain(widget);
    }
    chain(m_timeline);
    if (m_bulkBar && m_bulkBar->layout()) {
        const auto *bulkLayout = m_bulkBar->layout();
        for (int i = 0; i < bulkLayout->count(); ++i) {
            if (QWidget *widget = bulkLayout->itemAt(i)->widget())
                chain(widget);
        }
    }
    chain(m_list);
}

void MainWindow::connectSignals()
{
    m_searchDebounce = new QTimer(this);
    m_searchDebounce->setSingleShot(true);
    m_searchDebounce->setInterval(200);
    connect(m_searchDebounce, &QTimer::timeout, this, &MainWindow::applyCurrentFilter);
    // Ctrl+K is registered exactly once, on the toolbar palette action; extra
    // QShortcut/keyPressEvent registrations made the sequence ambiguous.
    // Ctrl+1…9: paste the first nine entries of the current filter, mirroring
    // the number keys in the quick-paste popup.
    for (int i = 1; i <= 9; ++i) {
        auto *numberKey = new QShortcut(QKeySequence(QStringLiteral("Ctrl+%1").arg(i)), this);
        connect(numberKey, &QShortcut::activated, this, [this, i] {
            const QModelIndex index = m_model->index(i - 1, 0);
            if (index.isValid())
                pasteEntry(index.data(ClipboardListModel::IdRole).toLongLong());
        });
    }
    connect(m_search, &QLineEdit::textChanged, this,
            [this] { m_searchDebounce->start(); });
    connect(m_search, &QLineEdit::returnPressed, this, [this] {
        commitCurrentSearch();
        applyCurrentFilter();
        // Enter in the search field is the fast path: filter, land on the
        // first match, paste it. Shift keeps the window open so a second
        // paste does not require reopening history.
        const bool keepOpen = QApplication::keyboardModifiers().testFlag(Qt::ShiftModifier);
        pasteFirstOrSelected(keepOpen);
    });

    connect(m_typeCombo, &QComboBox::currentIndexChanged, this, &MainWindow::applyCurrentFilter);
    if (m_timeline) {
        connect(m_timeline, &TimelineStrip::countsChanged, this, &MainWindow::updateTimelineCombo);
        connect(m_timeline, &TimelineStrip::daySelected, this, [this](qint64 from, qint64 to){
            // The timeline picked the day itself: set the range without going
            // through the combo's "Custom range…" entry, which would open the
            // date dialog for a click that already answered it.
            const QSignalBlocker blocker(m_dateCombo);
            if (from == 0 && to == 0) {
                m_lastRange = DateRange{};
                m_dateCombo->setCurrentIndex(0);
            } else {
                m_lastRange = DateRange{true, from, to};
                const int customIdx = m_dateCombo->findData(99);
                if (customIdx >= 0) m_dateCombo->setCurrentIndex(customIdx);
            }
            applyCurrentFilter();
        });
    }
    connect(m_dateCombo, &QComboBox::currentIndexChanged, this, [this](int) {
        if (m_dateCombo->currentData().toInt() == 99) {
            ExportImportDialogs::DateRangeDialog dialog(this);
            if (dialog.exec() == QDialog::Accepted) {
                m_lastRange = dialog.range();
                if (m_timeline)
                    m_timeline->clearSelection(); // a typed range, not a clicked day
                if (!m_lastRange.isValid)
                    m_dateCombo->setCurrentIndex(0);
                else
                    applyCurrentFilter();
            } else {
                m_dateCombo->setCurrentIndex(0); // revert
            }
        } else {
            if (m_timeline)
                m_timeline->clearSelection();
            applyCurrentFilter();
        }
    });
    connect(m_appCombo, &QComboBox::currentIndexChanged, this, &MainWindow::applyCurrentFilter);
    connect(m_tagCombo, &QComboBox::currentIndexChanged, this, &MainWindow::applyCurrentFilter);
    connect(m_sortCombo, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index >= 0)
            m_ctx.settings()->setSortMode(m_sortCombo->itemData(index).toInt());
        applyCurrentFilter();
    });

    auto selectionModel = m_list->selectionModel();
    connect(selectionModel, &QItemSelectionModel::selectionChanged, this,
            &MainWindow::onSelectionChanged);
    connect(m_list, &QListView::activated, this, &MainWindow::onActivated);
    connect(m_list, &QListView::customContextMenuRequested, this, &MainWindow::showContextMenu);

    connect(m_ctx.storage(), &StorageManager::entryAdded, this,
            [this] { refreshAppFilter(); });
    // Empty-list states: the model reports when the first page landed, the
    // plain model signals cover every later change.
    connect(m_model, &ClipboardListModel::initialPageLoaded, this,
            [this](bool) { hideListSkeleton(); updateEmptyState(); });
    connect(m_model, &ClipboardListModel::regexIncompleteChanged, this,
            [this](bool) { updateEmptyState(); });
    connect(m_model, &QAbstractItemModel::rowsInserted, this,
            [this](const QModelIndex &, int first, int) {
                updateEmptyState();
                // The first page (or a capture that lands on an empty list)
                // arrives after construction. Select the newest row so the
                // preview is ready; a later insert at the top leaves an
                // existing selection alone.
                if (first == 0 && isVisible())
                    selectFirstListedEntry();
            });
    connect(m_model, &QAbstractItemModel::rowsRemoved, this, [this] { updateEmptyState(); });
    connect(m_model, &QAbstractItemModel::modelReset, this, [this] { updateEmptyState(); });
    connect(m_ctx.storage(), &StorageManager::storageReset, this, [this] {
        refreshAppFilter();
        refreshTagFilter();
        m_preview->showEmpty();
    });
    // Live appearance changes (theme is applied globally in ApplicationContext;
    // here we restyle the toolbar button mode and the timeline visibility).
    connect(m_ctx.settings(), &SettingsManager::changed, this, [this] {
        if (m_timeline)
            m_timeline->setVisible(m_ctx.settings()->timelineEnabled()
                                   && width() >= DesignTokens::TimelineCollapseWidth);
        if (m_timelineCombo)
            m_timelineCombo->setVisible(m_ctx.settings()->timelineEnabled()
                                        && width() < DesignTokens::TimelineCollapseWidth);
        if (m_delegate) {
            m_delegate->setRowPadding(
                DesignTokens::rowPaddingForDensity(m_ctx.settings()->listDensity()));
            const DesignTokens::RowStyle rowStyle =
                DesignTokens::rowStyleFromString(m_ctx.settings()->rowStyle());
            const bool layoutChanged = rowStyle != m_delegate->rowStyle();
            m_delegate->setRowStyle(rowStyle);
            if (layoutChanged)
                m_list->doItemsLayout(); // the rows are a different height now
            m_list->viewport()->update();
        }
        if (m_list)
            m_list->setAlternatingRowColors(m_ctx.settings()->alternateRowColors());
        if (m_filtersButton)
            m_filtersButton->setMinimumHeight(DesignTokens::commandBarHeight());
        if (m_savedSearchesButton)
            m_savedSearchesButton->setFixedSize(DesignTokens::commandBarHeight(),
                                                DesignTokens::commandBarHeight());
        if (m_commandBar)
            m_commandBar->setFixedHeight(DesignTokens::commandBarHeight());
        for (QToolButton *button : m_commandButtons)
            button->setMinimumHeight(DesignTokens::commandBarHeight());
        if (m_bulkBar) {
            for (QPushButton *button : m_bulkBar->findChildren<QPushButton *>())
                button->setMinimumHeight(DesignTokens::commandBarHeight());
        }
        if (!m_commandBar)
            return;
        // Narrow screens drop the labels: every action keeps its icon, tooltip
        // and accessible name, while the More button stays readable. Wide and
        // Medium follow the toolbar setting.
        const bool iconOnly = m_shellMode == DesignTokens::ShellMode::Narrow
                             || m_ctx.settings()->toolbarIconOnly();
        for (QToolButton *button : m_commandButtons)
            button->setToolButtonStyle(iconOnly ? Qt::ToolButtonIconOnly
                                               : Qt::ToolButtonTextBesideIcon);
        m_moreButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    });
}

void MainWindow::refreshAppFilter()
{
    const QString current = m_appCombo->currentData().toString();
    m_appCombo->blockSignals(true);
    m_appCombo->clear();
    m_appCombo->addItem(tr("All sources"), QString());
    const QStringList apps = m_ctx.storage()->sourceApps();
    for (const QString &app : apps)
        m_appCombo->addItem(app, app);
    const int index = m_appCombo->findData(current);
    if (index >= 0)
        m_appCombo->setCurrentIndex(index);
    m_appCombo->blockSignals(false);
}

void MainWindow::refreshTagFilter()
{
    const QString current = m_tagCombo->currentData().toString();
    m_tagCombo->blockSignals(true);
    m_tagCombo->clear();
    m_tagCombo->addItem(tr("All tags"), QString());
    const QStringList tags = m_ctx.storage()->allTags();
    for (const QString &tag : tags)
        m_tagCombo->addItem(tag, tag);
    m_tagCombo->setEnabled(tags.size() > 0);
    const int index = m_tagCombo->findData(current);
    if (index >= 0)
        m_tagCombo->setCurrentIndex(index);
    m_tagCombo->blockSignals(false);
}

void MainWindow::applySavedSearch(const FilterSpec &filter)
{
    // Mirror the saved filter onto the widgets so the UI stays the source of
    // truth; anything not representable in the presets lands in "Custom range…".
    // has:ocr, /regex/ and -exclusions have no widget, so they go back into the
    // search box in query syntax — dropping them would change the search.
    QString queryText = filter.searchText;
    if (filter.hasOcrOnly)
        queryText += QStringLiteral(" has:ocr");
    if (!filter.regexText.isEmpty())
        queryText += QStringLiteral(" /%1/").arg(filter.regexText);
    if (!filter.excludeText.isEmpty())
        queryText += QLatin1Char(' ') + SearchEngine::negatedTerms(filter.excludeText);
    m_search->setText(queryText.trimmed());
    m_searchScope = int(filter.searchScope);
    if (m_scopeAction)
        m_scopeAction->setToolTip(tr("Search scope: %1").arg(scopeLabel(m_searchScope)));
    const int typeIndex = m_typeCombo->findData(filter.contentType);
    m_typeCombo->setCurrentIndex(typeIndex >= 0 ? typeIndex : 0);
    const int appIndex = m_appCombo->findData(filter.sourceApp);
    m_appCombo->setCurrentIndex(appIndex >= 0 ? appIndex : 0);
    const QString tag = filter.tags.isEmpty() ? QString() : filter.tags.first();
    const int tagIndex = m_tagCombo->findData(tag);
    m_tagCombo->setCurrentIndex(tagIndex >= 0 ? tagIndex : 0);
    const int sortIndex = m_sortCombo->findData(int(filter.sortMode));
    m_sortCombo->setCurrentIndex(sortIndex >= 0 ? sortIndex : 0);
    m_groupFilter = filter.groupId.value_or(0);
    if (m_pinnedOnlyAction)
        m_pinnedOnlyAction->setChecked(filter.pinnedOnly);
    if (m_sensitiveAction)
        m_sensitiveAction->setChecked(filter.sensitiveOnly);
    if (filter.fromMs > 0 || filter.toMs > 0) {
        m_lastRange = DateRange{true, filter.fromMs, filter.toMs};
        const int customIndex = m_dateCombo->findData(99);
        if (customIndex >= 0) {
            // Mirrored, not chosen: without the blocker the combo's handler
            // would pop the "Custom range…" dialog at the user.
            const QSignalBlocker blocker(m_dateCombo);
            m_dateCombo->setCurrentIndex(customIndex);
        }
    } else {
        m_lastRange = DateRange{};
        const QSignalBlocker blocker(m_dateCombo);
        m_dateCombo->setCurrentIndex(0);
    }
    applyCurrentFilter();
}

void MainWindow::buildSavedSearchesMenu()
{
    QMenu *menu = m_savedSearchesButton->menu();
    if (!menu)
        return;
    menu->clear();

    QAction *saveCurrent = menu->addAction(QIcon::fromTheme(QStringLiteral("document-save")),
                                           tr("Save current filter…"));
    connect(saveCurrent, &QAction::triggered, this, [this] {
        const FilterSpec current = m_model->filter();
        bool ok = false;
        const QString name = QInputDialog::getText(this, tr("Save search"),
                                                   tr("Name for this search:"),
                                                   QLineEdit::Normal,
                                                   current.searchText.isEmpty()
                                                       ? QString()
                                                       : current.searchText,
                                                   &ok);
        if (!ok || name.trimmed().isEmpty())
            return;
        if (m_ctx.storage()->addSavedSearch(name, current) == 0)
            QMessageBox::warning(this, tr("Save search"), tr("Could not save the search."));
    });
    menu->addSeparator();

    const auto searches = m_ctx.storage()->savedSearches();
    if (searches.isEmpty()) {
        QAction *empty = menu->addAction(tr("(no saved searches yet)"));
        empty->setEnabled(false);
        return;
    }
    for (const SavedSearch &search : searches) {
        QAction *apply = menu->addAction(QIcon::fromTheme(QStringLiteral("folder-saved-search")),
                                         search.name);
        connect(apply, &QAction::triggered, this,
                [this, filter = search.filter] { applySavedSearch(filter); });
    }
    menu->addSeparator();
    QAction *remove = menu->addAction(QIcon::fromTheme(QStringLiteral("list-remove")),
                                      tr("Delete saved search…"));
    remove->setEnabled(true);
    connect(remove, &QAction::triggered, this, [this] {
        const auto searches = m_ctx.storage()->savedSearches();
        if (searches.isEmpty())
            return;
        QStringList names;
        for (const SavedSearch &search : searches)
            names << search.name;
        bool ok = false;
        const QString chosen = QInputDialog::getItem(this, tr("Delete saved search"),
                                                     tr("Search to delete:"), names, 0, false,
                                                     &ok);
        if (!ok)
            return;
        for (const SavedSearch &search : searches) {
            if (search.name == chosen) {
                m_ctx.storage()->removeSavedSearch(search.id);
                return;
            }
        }
    });
}

void MainWindow::applyCurrentFilter()
{
    FilterSpec base;
    base.contentType = m_typeCombo->currentData().toInt();
    if (m_groupFilter != 0)
        base.groupId = m_groupFilter;
    if (m_sensitiveAction && m_sensitiveAction->isChecked())
        base.sensitiveOnly = true;
    if (m_pinnedOnlyAction && m_pinnedOnlyAction->isChecked())
        base.pinnedOnly = true;
    const QString tagFilter = m_tagCombo ? m_tagCombo->currentData().toString() : QString();
    if (!tagFilter.isEmpty())
        base.tags << tagFilter;
    if (m_sortCombo)
        base.sortMode = static_cast<FilterSpec::SortMode>(m_sortCombo->currentData().toInt());

    const int datePreset = m_dateCombo->currentData().toInt();
    const QDateTime now = QDateTime::currentDateTime();
    const QDateTime startOfToday(now.date(), QTime(0, 0));
    switch (datePreset) {
    case 1:
        base.fromMs = startOfToday.toMSecsSinceEpoch();
        break;
    case 2: {
        const QDateTime startOfYesterday(startOfToday.date().addDays(-1), QTime(0, 0));
        base.fromMs = startOfYesterday.toMSecsSinceEpoch();
        base.toMs = startOfToday.toMSecsSinceEpoch() - 1;
        break;
    }
    case 3:
        base.fromMs = now.addDays(-7).toMSecsSinceEpoch();
        break;
    case 4:
        base.fromMs = now.addMonths(-1).toMSecsSinceEpoch();
        break;
    case 99:
        if (m_lastRange.isValid) {
            base.fromMs = m_lastRange.fromMs;
            base.toMs = m_lastRange.toMs;
        }
        break;
    default:
        break;
    }
    base.sourceApp = m_appCombo->currentData().toString();
    base.searchScope = static_cast<FilterSpec::SearchScope>(m_searchScope);

    // The search box carries free text plus field filters (app:, type:, …);
    // typed fields override the matching toolbar presets.
    const SearchEngine::ParsedQuery parsed = SearchEngine::parseQuery(m_search->text(), base);
    const FilterSpec filter = parsed.filter;
    showListSkeleton();
    m_model->setFilter(filter);
    if (m_timeline) m_timeline->setFilter(filter);
    updateTimelineCombo(); // day bins recomputed above: refresh the narrow rows

    // Mark the searched words in the list rows and the text preview. Operators
    // (AND/OR/NOT) and quotes are dropped; two-letter terms are too noisy.
    QStringList terms;
    for (const QString &word : SearchEngine::textTerms(parsed.text)) {
        if (word.size() >= 2 && !terms.contains(word, Qt::CaseInsensitive))
            terms << word;
    }
    m_delegate->setSearchTerms(terms);
    m_preview->setSearchTerms(terms);
    m_list->viewport()->update();

    if (m_queryHint) {
        QString hint;
        if (!parsed.applied.isEmpty())
            hint = tr("Filtering by %1").arg(parsed.applied.join(QStringLiteral(" · ")));
        if (!parsed.problems.isEmpty()) {
            if (!hint.isEmpty())
                hint += QStringLiteral("  •  ");
            hint += parsed.problems.join(QStringLiteral(" · "));
        }
        m_queryHint->setText(hint);
        m_queryHint->setVisible(!hint.isEmpty());
    }
    rebuildFilterChips();
    updateFilterBarMode();
    updateActionStates();
    // A filter reload clears the previous selection. Land on the first match
    // so the preview is useful immediately and Enter has a target. An
    // explicit Clear on the bulk bar does not go through this path, so a
    // deliberate empty selection stays empty.
    selectFirstListedEntry();
}

// The list says "no entries yet" and "nothing matches this filter" are two
// different situations; which one shows comes from the active filter.
void MainWindow::updateEmptyState()
{
    updateStatusCount(); // rows came, went or were re-filtered
    if (!m_model)
        return;
    const bool empty = m_model->rowCount() == 0;
    if (m_emptyHint) {
        m_emptyHint->deleteLater();
        m_emptyHint = nullptr;
    }
    if (!empty)
        return;
    const bool trivial = m_model->filter().isTrivial();
    const bool incomplete = m_model->regexIncomplete();
    m_emptyHint = UiHelpers::makeEmptyState(
        incomplete ? QStringLiteral("view-filter")
                   : (trivial ? QStringLiteral("edit-paste") : QStringLiteral("view-filter")),
        incomplete ? tr("Results may be incomplete")
                   : (trivial ? tr("No entries yet") : tr("Nothing matches this filter")),
        incomplete ? tr("The search scanned only part of the history. Refine the pattern or filters.")
                   : (trivial ? tr("Copy something and it will show up here. Shortcuts: Meta+V quick paste, "
                                    "Ctrl+K commands.")
                              : tr("Try clearing some filters.")),
        m_list->viewport(),
        (trivial && !incomplete) ? QString() : tr("Clear filters"),
        (trivial && !incomplete) ? std::function<void()>() : [this] { clearAllFilters(); }
    );
    m_emptyHint->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    centerEmptyHint(m_emptyHint, m_list->viewport());
    m_emptyHint->show();
}

void MainWindow::showListSkeleton()
{
    if (!m_listSkeleton || !m_list)
        return;
    m_listSkeleton->setGeometry(m_list->viewport()->rect());
    m_listSkeleton->raise();
    m_listSkeleton->show();
}

void MainWindow::hideListSkeleton()
{
    if (m_listSkeleton)
        m_listSkeleton->hide();
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (m_emptyHint && watched == m_list->viewport() && event->type() == QEvent::Resize) {
        centerEmptyHint(m_emptyHint, m_list->viewport());
        if (m_listSkeleton)
            m_listSkeleton->setGeometry(m_list->viewport()->rect());
    }
    // Item views consume printable keys for incremental search before the
    // window key handler sees them, so `?` and `/` must be caught here to keep
    // the window-wide cheatsheet and search shortcuts working from the list and
    // the group tree.
    if (event->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Question
            && !(key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
            openCheatsheet();
            return true;
        }
        if (key->key() == Qt::Key_Slash && key->modifiers() == Qt::NoModifier && m_search) {
            m_search->setFocus();
            m_search->selectAll();
            return true;
        }
        const bool listTarget = m_list && (watched == m_list || watched == m_list->viewport());
        if (listTarget && key->matches(QKeySequence::Copy)) {
            copyCurrent();
            return true;
        }
        if (listTarget
            && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)
            && key->modifiers() == Qt::ShiftModifier) {
            pasteFirstOrSelected(true);
            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::onSelectionChanged()
{
    updateStatusCount();
    const QModelIndexList selected = m_list->selectionModel()->selectedIndexes();
    if (selected.isEmpty()) {
        m_selectedId = 0;
        m_preview->showEmpty();
        // Medium: no selection means the drawer has nothing to show.
        if (m_previewDocked && m_previewDock
            && m_shellMode == DesignTokens::ShellMode::Medium)
            m_previewDock->hide();
    } else {
        m_selectedId = selected.first().data(ClipboardListModel::IdRole).toLongLong();
        ClipboardRecord full;
        if (m_ctx.storage()->fetchFull(m_selectedId, &full)) {
            m_preview->showRecord(full);
            // Medium: selecting reveals the bottom drawer (Wide/Narrow unaffected).
            if (m_previewDocked && m_previewDock
                && m_shellMode == DesignTokens::ShellMode::Medium) {
                m_previewDock->show();
                layoutPreviewDock();
                UiHelpers::animate(m_previewDock, UiHelpers::MotionKind::SlideSide);
            }
        } else {
            // Stale selection (removed concurrently from DB): never leave the
            // previous entry's preview visible under a missing record.
            m_selectedId = 0;
            m_preview->showEmpty();
            if (m_previewDocked && m_previewDock
                && m_shellMode == DesignTokens::ShellMode::Medium)
                m_previewDock->hide();
        }
    }
    updateActionStates();
    // Reflect pin state in the toolbar toggle.
    if (m_pinAction) {
        QSignalBlocker blocker(m_pinAction);
        m_pinAction->setChecked(m_selectedId != 0 && selected.size() == 1
                                && selected.first().data(ClipboardListModel::PinnedRole).toBool());
    }
}

void MainWindow::onActivated(const QModelIndex &index)
{
    if (index.isValid())
        pasteEntry(index.data(ClipboardListModel::IdRole).toLongLong());
}

void MainWindow::pasteEntry(qint64 entryId)
{
    pasteListedEntry(entryId, false);
}

void MainWindow::pasteListedEntry(qint64 entryId, bool keepWindowOpen)
{
    ClipboardRecord summary;
    if (!m_ctx.storage()->fetchSummary(entryId, &summary)) {
        // Stale row: reload the window instead of committing a dead search.
        m_model->refresh();
        onSelectionChanged();
        return;
    }
    // A paste while a search is active means the query was useful: remember it.
    commitCurrentSearch();
    m_ctx.pasteEntry(entryId, ApplicationContext::PasteVariant::Normal, keepWindowOpen);
}

void MainWindow::selectFirstListedEntry()
{
    if (!m_list || !m_model || m_model->rowCount() <= 0 || !m_list->selectionModel())
        return;
    if (m_list->selectionModel()->hasSelection())
        return;
    const QModelIndex first = m_model->index(0, 0);
    m_list->selectionModel()->setCurrentIndex(
        first, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
}

void MainWindow::pasteFirstOrSelected(bool keepWindowOpen)
{
    selectFirstListedEntry();
    if (m_selectedId != 0)
        pasteListedEntry(m_selectedId, keepWindowOpen);
}

void MainWindow::pasteCurrent()
{
    if (m_selectedId != 0)
        pasteEntry(m_selectedId);
}

void MainWindow::commitCurrentSearch()
{
    const QString text = m_search->text().trimmed();
    if (!text.isEmpty())
        m_ctx.settings()->addRecentSearch(text);
}

void MainWindow::showScopeMenu()
{
    QMenu menu(this);
    const int scopes[] = {int(FilterSpec::SearchScope::All), int(FilterSpec::SearchScope::Preview),
                          int(FilterSpec::SearchScope::FullText), int(FilterSpec::SearchScope::Ocr)};
    for (const int scope : scopes) {
        QAction *action = menu.addAction(scopeLabel(scope));
        action->setCheckable(true);
        action->setChecked(scope == m_searchScope);
        connect(action, &QAction::triggered, this, [this, scope] {
            m_searchScope = scope;
            m_ctx.settings()->setSearchScope(scope);
            m_scopeAction->setToolTip(tr("Search scope: %1").arg(scopeLabel(scope)));
            applyCurrentFilter();
        });
    }
    menu.exec(m_search->mapToGlobal(QPoint(0, m_search->height())));
}

void MainWindow::showRecentSearches()
{
    QMenu menu(this);
    const QStringList recents = m_ctx.settings()->recentSearches();
    if (recents.isEmpty()) {
        QAction *empty = menu.addAction(tr("No recent searches yet"));
        empty->setEnabled(false);
    } else {
        for (const QString &query : recents) {
            QAction *action = menu.addAction(query);
            connect(action, &QAction::triggered, this, [this, query] {
                m_search->setText(query);
                commitCurrentSearch(); // selecting moves it to the front
                applyCurrentFilter();
            });
        }
        menu.addSeparator();
        QAction *clear = menu.addAction(QIcon::fromTheme(QStringLiteral("edit-clear-history")),
                                        tr("Clear recent searches"));
        connect(clear, &QAction::triggered, this,
                [this] { m_ctx.settings()->clearRecentSearches(); });
    }
    menu.exec(m_search->mapToGlobal(QPoint(0, m_search->height())));
}

void MainWindow::copyCurrent()
{
    if (m_selectedId == 0)
        return;
    ClipboardRecord record;
    if (!m_ctx.storage()->fetchFull(m_selectedId, &record))
        return;
    m_ctx.autoPaster()->copyToClipboard(record);
}

void MainWindow::deleteSelected()
{
    const QModelIndexList selected = m_list->selectionModel()->selectedIndexes();
    QList<qint64> ids;
    for (const QModelIndex &index : selected)
        ids.append(index.data(ClipboardListModel::IdRole).toLongLong());
    if (ids.isEmpty())
        return;
    // U11 trash: no payload snapshots — ids are preserved for an exact Undo.
    const QList<qint64> trashed = m_ctx.storage()->softDeleteEntries(ids);
    if (trashed.isEmpty())
        return;
    showUndoToast(tr("%n entry(ies) deleted", nullptr, trashed.size()),
                  [this, trashed] { m_ctx.storage()->restoreTrashEntries(trashed); });
}

void MainWindow::deleteFiltered()
{
    const FilterSpec filter = m_model->filter();
    const auto all = m_ctx.storage()->fetchAll(filter);
    if (all.isEmpty())
        return;
    QMessageBox box(this);
    box.setWindowTitle(tr("Delete listed entries"));
    box.setText(tr("Delete the %n entry/entries shown by the current filter?", "", all.size()));
    box.setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Cancel);
    if (box.exec() != QMessageBox::Yes)
        return;
    QList<qint64> ids;
    ids.reserve(all.size());
    for (const ClipboardRecord &record : all)
        ids.append(record.id);
    const QList<qint64> trashed = m_ctx.storage()->softDeleteEntries(ids);
    if (trashed.isEmpty())
        return;
    showUndoToast(tr("%n entry(ies) deleted", nullptr, trashed.size()),
                  [this, trashed] { m_ctx.storage()->restoreTrashEntries(trashed); });
}

void MainWindow::togglePinSelected()
{
    const QModelIndexList selected = m_list->selectionModel()->selectedIndexes();
    if (selected.size() != 1)
        return;
    const qint64 id = selected.first().data(ClipboardListModel::IdRole).toLongLong();
    const bool pinned = selected.first().data(ClipboardListModel::PinnedRole).toBool();
    m_ctx.storage()->setPinned(id, !pinned);
    QSignalBlocker blocker(m_pinAction);
    m_pinAction->setChecked(!pinned);
}

void MainWindow::showContextMenu(const QPoint &pos)
{
    const QModelIndex index = m_list->indexAt(pos);
    if (!index.isValid())
        return;
    m_list->selectionModel()->setCurrentIndex(index, QItemSelectionModel::ClearAndSelect);

    QMenu menu(this);
    QAction *paste = menu.addAction(tr("Paste to window"));
    connect(paste, &QAction::triggered, this, &MainWindow::pasteCurrent);
    QAction *copy = menu.addAction(tr("Copy to clipboard"));
    connect(copy, &QAction::triggered, this, &MainWindow::copyCurrent);

    // "Paste as" variants reshape the payload; the stored entry is untouched.
    {
        const qint64 entryId = index.data(ClipboardListModel::IdRole).toLongLong();
        const int type = index.data(ClipboardListModel::TypeRole).toInt();
        const bool isText = type == int(ContentType::Text) || type == int(ContentType::RichText);
        const bool isImage = type == int(ContentType::Image);
        if (isText || isImage) {
            QMenu *pasteAs = menu.addMenu(tr("Paste as"));
            const auto addVariant = [this, pasteAs, entryId](
                                        const QString &label,
                                        ApplicationContext::PasteVariant variant, bool enabled) {
                QAction *a = pasteAs->addAction(label);
                a->setEnabled(enabled);
                connect(a, &QAction::triggered, this,
                        [this, entryId, variant] { m_ctx.pasteEntry(entryId, variant); });
            };
            addVariant(tr("Plain text"), ApplicationContext::PasteVariant::PlainText, isText);
            addVariant(tr("UPPERCASE"), ApplicationContext::PasteVariant::UpperCase, isText);
            addVariant(tr("lowercase"), ApplicationContext::PasteVariant::LowerCase, isText);
            addVariant(tr("With timestamp"), ApplicationContext::PasteVariant::WithTimestamp,
                       isText);
            addVariant(tr("Image → PNG file"), ApplicationContext::PasteVariant::ImageAsPngFile,
                       isImage);
        }
    }

    // Tags submenu: check the tags the entry carries; toggling adds/removes.
    {
        const qint64 entryId = index.data(ClipboardListModel::IdRole).toLongLong();
        const QStringList entryTags = m_ctx.storage()->tagsForEntry(entryId);
        const QStringList availableTags = m_ctx.storage()->allTags();
        QMenu *tagsMenu = menu.addMenu(tr("Tags"));
        for (const QString &tag : availableTags) {
            QAction *a = tagsMenu->addAction(tag);
            a->setCheckable(true);
            a->setChecked(entryTags.contains(tag));
            connect(a, &QAction::toggled, this, [this, entryId, tag](bool checked) {
                if (checked)
                    m_ctx.storage()->addTag(entryId, tag);
                else
                    m_ctx.storage()->removeTag(entryId, tag);
                refreshTagFilter();
                // Re-run the filter only when the list is tag-filtered, so
                // casual tagging never jumps the scroll position.
                if (!m_tagCombo->currentData().toString().isEmpty())
                    applyCurrentFilter();
            });
        }
        tagsMenu->addSeparator();
        QAction *newTag = tagsMenu->addAction(QIcon::fromTheme(QStringLiteral("list-add")),
                                              tr("New tag…"));
        connect(newTag, &QAction::triggered, this, [this, entryId] {
            bool ok = false;
            const QString tag = QInputDialog::getText(this, tr("New tag"), tr("Tag name:"),
                                                      QLineEdit::Normal, {}, &ok);
            if (!ok || tag.trimmed().isEmpty())
                return;
            m_ctx.storage()->addTag(entryId, tag);
            refreshTagFilter();
            applyCurrentFilter();
        });
    }

    const bool pinned = index.data(ClipboardListModel::PinnedRole).toBool();
    QAction *pin = menu.addAction(pinned ? tr("Unpin") : tr("Pin"));
    connect(pin, &QAction::triggered, this, &MainWindow::togglePinSelected);

    // Phase 3: Transform submenu (single-step) + chain
    {
        QMenu *tMenu = menu.addMenu(tr("Transform"));
        for (const auto &d : TransformEngine::allDescriptors()) {
            QAction *a = tMenu->addAction(d.label);
            a->setToolTip(d.description);
            connect(a, &QAction::triggered, this, [this, id = d.id, entryId = index.data(ClipboardListModel::IdRole).toLongLong()]{
                ClipboardRecord rec;
                if (!m_ctx.storage()->fetchFull(entryId, &rec)) return;
                QString input = rec.textData.isEmpty() ? rec.preview : rec.textData;
                auto r = TransformEngine::apply(id, input);
                if (!r.ok) {
                    QMessageBox::warning(this, tr("Transform"), r.error);
                    return;
                }
                QGuiApplication::clipboard()->setText(r.output);
                QMessageBox::information(this, tr("Transform"), tr("Applied %1 — copied to clipboard.").arg(TransformEngine::labelForId(id)));
            });
        }
        tMenu->addSeparator();
        if (m_ctx.scripts()) {
            for (const auto &sa : m_ctx.scripts()->actions()) {
                QAction *a = tMenu->addAction(tr("[JS] %1").arg(sa.label));
                connect(a, &QAction::triggered, this, [this, sid = sa.id, entryId = index.data(ClipboardListModel::IdRole).toLongLong()]{
                    ClipboardRecord rec;
                    if (!m_ctx.storage()->fetchFull(entryId, &rec)) return;
                    QString input = rec.textData.isEmpty() ? rec.preview : rec.textData;
                    auto r = m_ctx.scripts()->apply(sid, input);
                    if (!r.ok) {
                        QMessageBox::warning(this, tr("Script"), r.error);
                        return;
                    }
                    QGuiApplication::clipboard()->setText(r.output);
                });
            }
        }
        QAction *chain = tMenu->addAction(tr("Chain…"));
        connect(chain, &QAction::triggered, this, &MainWindow::openTransformChain);
    }

    // Phase 3: Snippets submenu — expand with this entry's text
    {
        QMenu *sMenu = menu.addMenu(tr("Insert Snippet"));
        const auto snippets = m_ctx.snippets() ? m_ctx.snippets()->snippets() : QVector<Snippet>{};
        if (snippets.isEmpty()) {
            QAction *a = sMenu->addAction(tr("(no snippets)"));
            a->setEnabled(false);
        } else {
            for (const auto &s : snippets) {
                QAction *a = sMenu->addAction(s.name);
                a->setToolTip(s.templateText);
                connect(a, &QAction::triggered, this, [this, s, entryId = index.data(ClipboardListModel::IdRole).toLongLong()]{
                    ClipboardRecord rec;
                    QString clip;
                    if (m_ctx.storage()->fetchFull(entryId, &rec)) clip = rec.textData.isEmpty() ? rec.preview : rec.textData;
                    const QString out = SnippetManager::expand(s.templateText, clip);
                    QGuiApplication::clipboard()->setText(out);
                });
            }
        }
        sMenu->addSeparator();
        QAction *manage = sMenu->addAction(tr("Manage Snippets…"));
        connect(manage, &QAction::triggered, this, &MainWindow::openSnippetDialog);
    }

    QMenu *groupsMenu = menu.addMenu(tr("Move to group"));
    for (const BookmarkGroup &group : m_ctx.bookmarks()->groups()) {
        QAction *action = groupsMenu->addAction(group.name);
        connect(action, &QAction::triggered, this, [this, id = index.data(ClipboardListModel::IdRole).toLongLong(), groupId = group.id] {
            m_ctx.bookmarks()->assignEntry(id, groupId);
        });
    }
    QAction *unassign = menu.addAction(tr("Remove from all groups"));
    connect(unassign, &QAction::triggered, this, [this, id = index.data(ClipboardListModel::IdRole).toLongLong()] {
        for (const qint64 gid : m_ctx.bookmarks()->groupIdsForEntry(id))
            m_ctx.bookmarks()->removeFromGroup(id, gid);
    });

    menu.addSeparator();
    QAction *remove = menu.addAction(QIcon::fromTheme(QStringLiteral("edit-delete")), tr("Delete"));
    connect(remove, &QAction::triggered, this, &MainWindow::deleteSelected);

    menu.exec(m_list->viewport()->mapToGlobal(pos));
}

void MainWindow::openSettings()
{
    const QPointer<QWidget> returnFocus = focusWidget();
    SettingsDialog dialog(m_ctx, this);
    dialog.exec();
    m_delegate->clearGroupCache();
    if (isVisible() && returnFocus && isAncestorOf(returnFocus))
        returnFocus->setFocus(Qt::OtherFocusReason);
}

void MainWindow::clearHistory()
{
    QMessageBox box(this);
    box.setWindowTitle(tr("Clear history"));
    box.setText(tr("Delete the clipboard history?"));
    box.setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Cancel);
    QCheckBox *includePinned = new QCheckBox(tr("Also delete pinned entries"), &box);
    box.setCheckBox(includePinned);
    if (box.exec() != QMessageBox::Yes)
        return;
    // U11 trash: exact-ID restore replaces the full-payload snapshot (which
    // spiked memory on large histories).
    const QList<qint64> trashed = m_ctx.storage()->softClearHistory(includePinned->isChecked());
    if (trashed.isEmpty())
        return;
    showUndoToast(tr("%n entry(ies) deleted", nullptr, trashed.size()),
                  [this, trashed] { m_ctx.storage()->restoreTrashEntries(trashed); });
}

void MainWindow::updateActionStates()
{
    const bool hasSelection = m_selectedId != 0;
    m_pasteAction->setEnabled(hasSelection);
    m_copyAction->setEnabled(hasSelection);
    if (m_pinAction) {
        const int count = m_list && m_list->selectionModel()
            ? m_list->selectionModel()->selectedIndexes().size()
            : 0;
        m_pinAction->setEnabled(hasSelection && count == 1);
    }
    m_deleteAction->setEnabled(hasSelection);
    updateBulkBar();
}

void MainWindow::updateBulkBar()
{
    if (!m_bulkBar || !m_list)
        return;
    const int count = m_list->selectionModel()
        ? m_list->selectionModel()->selectedIndexes().size()
        : 0;
    m_bulkBar->setVisible(count > 1);
    if (m_bulkCount)
        m_bulkCount->setText(tr("%n selected", nullptr, count));
}

QList<qint64> bulkSelectedIds(QListView *list)
{
    QList<qint64> ids;
    if (!list || !list->selectionModel())
        return ids;
    for (const QModelIndex &index : list->selectionModel()->selectedIndexes())
        ids.append(index.data(ClipboardListModel::IdRole).toLongLong());
    return ids;
}

void MainWindow::bulkPin(bool pinned)
{
    const QList<qint64> ids = bulkSelectedIds(m_list);
    if (ids.isEmpty())
        return;
    m_ctx.storage()->beginBulk();
    for (const qint64 id : ids)
        m_ctx.storage()->setPinned(id, pinned);
    m_ctx.storage()->endBulk();
}

void MainWindow::bulkTag()
{
    const QList<qint64> ids = bulkSelectedIds(m_list);
    if (ids.isEmpty())
        return;
    bool ok = false;
    const QString tag = QInputDialog::getText(this, tr("Tag selection"), tr("Tag name:"),
                                              QLineEdit::Normal, QString(), &ok);
    const QString name = tag.trimmed();
    if (!ok || name.isEmpty())
        return;
    m_ctx.storage()->beginBulk();
    for (const qint64 id : ids)
        m_ctx.storage()->addTag(id, name);
    m_ctx.storage()->endBulk();
    refreshTagFilter();
}

void MainWindow::bulkMoveToGroup()
{
    const QList<qint64> ids = bulkSelectedIds(m_list);
    if (ids.isEmpty())
        return;
    QStringList names;
    QHash<QString, qint64> byName;
    for (const BookmarkGroup &group : m_ctx.bookmarks()->groups()) {
        names.append(group.name);
        byName.insert(group.name, group.id);
    }
    bool ok = false;
    const QString chosen = QInputDialog::getItem(this, tr("Move to group"), tr("Group:"),
                                                 names, 0, true, &ok);
    const QString name = chosen.trimmed();
    if (!ok || name.isEmpty())
        return;
    qint64 groupId = byName.value(name, 0);
    if (groupId == 0) {
        groupId = m_ctx.bookmarks()->createGroup(name);
        if (groupId == 0)
            return;
    }
    for (const qint64 id : ids)
        m_ctx.bookmarks()->assignEntry(id, groupId);
    m_delegate->clearGroupCache();
}

void MainWindow::bulkExport()
{
    const QList<qint64> ids = bulkSelectedIds(m_list);
    if (ids.isEmpty())
        return;
    // Image-only bulk export (U17): the dialog opens on the selection, other
    // scopes (filter/all/pinned/group) are one click away inside it.
    runImageExport(ExportImportManager::ImageExportRequest::Scope::Selection, ids);
}

void MainWindow::runImageExport(ExportImportManager::ImageExportRequest::Scope initialScope,
                                const QList<qint64> &selectedIds)
{
    const FilterSpec currentFilter = m_model ? m_model->filter() : FilterSpec{};
    ExportImportDialogs::ImageExportDialog dialog(m_ctx.bookmarks(), selectedIds, currentFilter,
                                                  !currentFilter.isTrivial(), this);
    dialog.setScope(initialScope);
    if (dialog.exec() != QDialog::Accepted)
        return;

    ExportImportManager::ImageExportRequest request;
    request.scope = dialog.scope();
    request.entryIds = selectedIds;
    request.filter = currentFilter;
    request.groupId = dialog.groupId();
    request.dir = dialog.folder();
    request.fileFormat = dialog.fileFormat();
    request.jpegQuality = dialog.jpegQuality();
    request.includeSensitive = dialog.includeSensitive();
    request.includeText = dialog.includeText();
    if (request.dir.isEmpty()) {
        QMessageBox::warning(this, tr("Export images"), tr("Choose a target folder first."));
        return;
    }
    // JPEG conversion needs QImage, which core must not depend on: the dialog
    // supplies the format, this layer supplies the encoder behind core's hook.
    ExportImportManager::ImageEncoder encoder;
    if (request.fileFormat == ExportImportManager::ImageExportRequest::ImageFileFormat::Jpeg) {
        const int quality = request.jpegQuality;
        encoder = [quality](const QByteArray &storedPng, qint64 entryId, QString *extension,
                            QString *error) {
            return ExportImportDialogs::encodeImageForExport(storedPng, entryId, quality,
                                                             extension, error);
        };
    }

    // Chunked synchronous run on the GUI thread (same thread as the storage
    // connection): the progress callback pumps the event loop between batches
    // so Cancel takes effect promptly without any worker-thread SQL.
    std::atomic<bool> cancel{false};
    QProgressDialog progress(tr("Exporting images…"), tr("Cancel"), 0, 0, this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    progress.setLabelText(tr("Exporting images…"));
    connect(&progress, &QProgressDialog::canceled, this, [&cancel] {
        cancel.store(true, std::memory_order_relaxed);
    });
    progress.show();
    const auto result = m_ctx.io()->exportImages(
        request, &cancel,
        [&](int exported, int skipped, qint64 bytes) {
            progress.setLabelText(
                tr("Exporting images… %1 written, %2 skipped (%3)")
                    .arg(exported)
                    .arg(skipped)
                    .arg(UiHelpers::humanSize(bytes)));
            QApplication::processEvents();
        },
        encoder);
    progress.close();

    if (result.canceled) {
        QMessageBox::information(this, tr("Export images"), result.error);
        return;
    }
    if (!result.ok) {
        QMessageBox::warning(this, tr("Export images"), result.error);
        return;
    }
    QString message = result.exported == 0
        ? tr("No image entries found in this scope.")
        : tr("%n image(s) written as %2 to %1.", nullptr, result.exported)
              .arg(request.dir)
              .arg(ExportImportManager::ImageExportRequest::imageFileFormatName(
                       request.fileFormat)
                       .toUpper());
    const int skipped = result.skippedNoBlob + result.skippedNonImage + result.skippedSensitive;
    if (skipped > 0) {
        message += QLatin1Char('\n')
            + tr("Skipped: %1 without a stored image, %2 of another type, %3 sensitive.")
                  .arg(result.skippedNoBlob)
                  .arg(result.skippedNonImage)
                  .arg(result.skippedSensitive);
        if (result.skippedSensitive > 0 && !request.includeSensitive)
            message += QLatin1Char(' ')
                + tr("Tick “Include entries flagged sensitive” to export those too.");
    }
    if (!result.manifestPath.isEmpty())
        message += QLatin1Char('\n') + tr("Manifest: %1.").arg(result.manifestPath);
    QMessageBox::information(this, tr("Export images"), message);
}

void MainWindow::bulkDelete()
{
    const QList<qint64> ids = bulkSelectedIds(m_list);
    if (ids.isEmpty())
        return;
    QMessageBox box(this);
    box.setWindowTitle(tr("Delete selection"));
    box.setText(tr("Delete the %n selected entry/entries?", nullptr, ids.size()));
    box.setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Cancel);
    if (box.exec() != QMessageBox::Yes)
        return;
    const QList<qint64> trashed = m_ctx.storage()->softDeleteEntries(ids);
    if (trashed.isEmpty())
        return;
    showUndoToast(tr("%n entry(ies) deleted", nullptr, trashed.size()),
                  [this, trashed] { m_ctx.storage()->restoreTrashEntries(trashed); });
}

void MainWindow::showUndoToast(const QString &message, const std::function<void()> &onUndo)
{
    QWidget *toast = UiHelpers::makeToast(message, this, tr("Undo"), [this, onUndo] {
        if (onUndo)
            onUndo();
    });
    toast->setAttribute(Qt::WA_DeleteOnClose, false); // makeToast owns lifetime
    const QPoint at(width() / 2 - toast->sizeHint().width() / 2,
                    height() - toast->sizeHint().height() - DesignTokens::ToastMargin * 3);
    toast->move(mapToGlobal(at));
    UiHelpers::animate(toast, UiHelpers::MotionKind::SlideUp);
    toast->show();
}

void MainWindow::showExpiredToast(int count, const QList<qint64> &trashedIds)
{
    if (count <= 0 || trashedIds.isEmpty())
        return;
    showUndoToast(tr("%n entry(ies) expired", nullptr, count),
                  [this, trashedIds] { m_ctx.storage()->restoreTrashEntries(trashedIds); });
}

void MainWindow::toggleVisibility()
{
    if (isVisible()) {
        hide();
    } else {
        repositionCenteredOnActiveScreen();
        show();
        raise();
        activateWindow();
        m_search->setFocus();
        m_search->selectAll();
    }
}

void MainWindow::openCheatsheet()
{
    const QPointer<QWidget> returnFocus = focusWidget();
    ShortcutCheatsheet dialog(ShortcutCheatsheet::defaultSections(), this);
    dialog.exec();
    if (isVisible() && returnFocus && isAncestorOf(returnFocus))
        returnFocus->setFocus(Qt::OtherFocusReason);
}

void MainWindow::openTour()
{
    const QPointer<QWidget> returnFocus = focusWidget();
    FirstRunTour dialog(FirstRunTour::defaultSteps(), this);
    dialog.exec();
    // Shown is shown: finished, skipped or closed via the window frame, the
    // tour never auto-shows again (re-open from the Tour button or `>tour`).
    m_ctx.settings()->setTourSeen(true);
    if (isVisible() && returnFocus && isAncestorOf(returnFocus))
        returnFocus->setFocus(Qt::OtherFocusReason);
}

void MainWindow::openDashboard()
{
    const QPointer<QWidget> returnFocus = focusWidget();
    DashboardDialog dialog(m_ctx.storage(), this);
    dialog.exec();
    if (isVisible() && returnFocus && isAncestorOf(returnFocus))
        returnFocus->setFocus(Qt::OtherFocusReason);
}

void MainWindow::setScreencastActive(bool active)
{
    if (m_preview)
        m_preview->setScreencastActive(active);
    // Lazily built indicator: no status-bar chrome until the first share.
    if (active && !m_shareDot) {
        auto *dot = new QWidget(statusBar());
        auto *row = new QHBoxLayout(dot);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(DesignTokens::SpaceS);
        auto *icon = new QLabel(dot);
        icon->setPixmap(QIcon::fromTheme(QStringLiteral("media-record")).pixmap(16, 16));
        icon->setAccessibleName(tr("Recording indicator icon"));
        row->addWidget(icon);
        auto *text = new QLabel(tr("Sharing"), dot);
        text->setAccessibleName(tr("Screen sharing active"));
        row->addWidget(text);
        dot->setToolTip(
            tr("Screen sharing detected — previews are blurred until hovered."));
        dot->setAccessibleName(tr("Screen sharing active"));
        dot->setAccessibleDescription(
            tr("Screen sharing detected — previews are blurred until hovered."));
        statusBar()->addPermanentWidget(dot);
        m_shareDot = dot;
    }
    if (!m_shareDot)
        return; // never shared: nothing to show yet
    m_shareDot->setVisible(active); // the status bar itself stays for the hints
}

void MainWindow::maybeShowFirstRunTour()
{
    if (m_tourChecked)
        return;
    m_tourChecked = true;
    if (!FirstRunTour::shouldShow(m_ctx.settings()->tourSeen()))
        return;
    // Deferred past the show event so the window paints first; the guard
    // above keeps it to one offer per run.
    QTimer::singleShot(0, this, &MainWindow::openTour);
}

void MainWindow::focusArea(int index)
{
    switch (index) {
    case 0:
        if (m_search)
            m_search->setFocus();
        break;
    case 1:
        if (m_list)
            m_list->setFocus();
        break;
    case 2:
        if (m_previewDock && m_previewDocked && !m_previewDock->isVisible())
            m_previewDock->show();
        if (m_preview)
            m_preview->setFocus();
        break;
    case 3:
        if (m_groupsDock) {
            if (!m_groupsDock->isVisible())
                m_groupsDock->setVisible(true);
            m_groupsDock->focusTree();
        }
        break;
    case 4:
        if (m_timeline && m_timeline->isVisible())
            m_timeline->setFocus();
        else if (m_timelineCombo && m_timelineCombo->isVisible())
            m_timelineCombo->setFocus();
        break;
    default:
        break;
    }
}

void MainWindow::openPalette()
{
    m_paletteReturnFocus = focusWidget();
    if (!m_palette) {
        m_palette = new CommandPalette(m_ctx.storage(), this);
        m_palette->setSnippetManager(m_ctx.snippets());
        m_palette->setScriptManager(m_ctx.scripts());
        connect(m_palette, &QDialog::finished, this, [this] {
            if (isVisible()) {
                activateWindow();
                if (m_paletteReturnFocus && isAncestorOf(m_paletteReturnFocus))
                    m_paletteReturnFocus->setFocus(Qt::OtherFocusReason);
            }
            m_paletteReturnFocus = nullptr;
        });
        connect(m_palette, &CommandPalette::pasteRequested, this, &MainWindow::pasteEntry);
        connect(m_palette, &CommandPalette::copyRequested, this, [this](qint64 id){
            if (id == 0) id = m_selectedId; // ">copy": the main window's selection
            ClipboardRecord rec;
            if (id != 0 && m_ctx.storage()->fetchFull(id, &rec))
                m_ctx.autoPaster()->copyToClipboard(rec);
        });
        connect(m_palette, &CommandPalette::pinRequested, this, [this](qint64 id){
            if (id == 0) id = m_selectedId; // ">pin": the main window's selection
            if (id == 0) return;
            ClipboardRecord rec;
            if (!m_ctx.storage()->fetchFull(id, &rec)) return;
            if (m_ctx.storage()->setPinned(id, !rec.pinned)) {
                QSignalBlocker blocker(m_pinAction);
                m_pinAction->setChecked(!rec.pinned);
            }
        });
        // Whole-command palette entries act on the main window's selection.
        connect(m_palette, &CommandPalette::deleteRequested, this, &MainWindow::deleteSelected);
        connect(m_palette, &CommandPalette::tagRequested, this, [this](const QString &tag){
            const QString name = tag.trimmed();
            if (name.isEmpty() || m_selectedId == 0)
                return;
            if (m_ctx.storage()->addTag(m_selectedId, name)) {
                refreshTagFilter();
                if (!m_tagCombo->currentData().toString().isEmpty())
                    applyCurrentFilter(); // only when the list is tag-filtered
            }
        });
        connect(m_palette, &CommandPalette::groupRequested, this, [this](const QString &group){
            const QString name = group.trimmed();
            if (name.isEmpty() || m_selectedId == 0)
                return;
            qint64 groupId = 0;
            for (const BookmarkGroup &existing : m_ctx.bookmarks()->groups()) {
                if (existing.name.compare(name, Qt::CaseInsensitive) == 0) {
                    groupId = existing.id;
                    break;
                }
            }
            if (groupId == 0)
                groupId = m_ctx.bookmarks()->createGroup(name);
            if (groupId != 0 && m_ctx.bookmarks()->assignEntry(m_selectedId, groupId))
                m_delegate->clearGroupCache(); // signals may not fire for a group we just created
        });
        connect(m_palette, &CommandPalette::exportRequested, this,
                &MainWindow::exportHistoryToFormat);
        connect(m_palette, &CommandPalette::togglePauseRequested, this, [this]{
            m_ctx.setCapturePaused(!m_ctx.isCapturePaused());
        });
        connect(m_palette, &CommandPalette::settingsRequested, this, &MainWindow::openSettings);
        connect(m_palette, &CommandPalette::tourRequested, this, &MainWindow::openTour);
        connect(m_palette, &CommandPalette::dashboardRequested, this, &MainWindow::openDashboard);
        connect(m_palette, &CommandPalette::profileRequested, this,
                &MainWindow::applyProfileByName);
        connect(m_palette, &CommandPalette::clearHistoryRequested, this, &MainWindow::clearHistory);
        connect(m_palette, &CommandPalette::commandExecuted, this, [this](const QString &id){
            m_ctx.settings()->addRecentPaletteCommand(id);
        });
        connect(m_palette, &CommandPalette::transformRequested, this, [this](const QString &name, qint64 entryId){
            // Resolve transform name -> apply
            ClipboardRecord rec;
            QString input;
            if (entryId != 0 && m_ctx.storage()->fetchFull(entryId, &rec))
                input = rec.textData.isEmpty() ? rec.preview : rec.textData;
            else if (m_selectedId != 0 && m_ctx.storage()->fetchFull(m_selectedId, &rec))
                input = rec.textData.isEmpty() ? rec.preview : rec.textData;
            else
                input = QGuiApplication::clipboard()->text();
            if (input.isEmpty()) return;
            // Try builtin first
            if (auto bid = TransformEngine::idForName(name)) {
                auto r = TransformEngine::apply(*bid, input);
                if (r.ok) QGuiApplication::clipboard()->setText(r.output);
                else QMessageBox::warning(this, tr("Transform"), r.error);
                return;
            }
            // Try script
            if (m_ctx.scripts() && m_ctx.scripts()->hasAction(name)) {
                auto r = m_ctx.scripts()->apply(name, input);
                if (r.ok) QGuiApplication::clipboard()->setText(r.output);
                else QMessageBox::warning(this, tr("Script"), r.error);
                return;
            }
            QMessageBox::warning(this, tr("Transform"), tr("Unknown transform: %1").arg(name));
        });
        connect(m_palette, &CommandPalette::snippetRequested, this, [this](qint64 snippetId, qint64 entryId){
            auto s = m_ctx.snippets()->snippet(snippetId);
            if (!s.has_value()) return;
            ClipboardRecord rec;
            QString clip;
            if (entryId != 0 && m_ctx.storage()->fetchFull(entryId, &rec))
                clip = rec.textData.isEmpty() ? rec.preview : rec.textData;
            else if (m_selectedId != 0 && m_ctx.storage()->fetchFull(m_selectedId, &rec))
                clip = rec.textData.isEmpty() ? rec.preview : rec.textData;
            else
                clip = QGuiApplication::clipboard()->text();
            const QString out = SnippetManager::expand(s->templateText, clip);
            QGuiApplication::clipboard()->setText(out);
        });
    }
    // Argument completion works on the current tags/groups, so refresh them
    // right before the palette is shown.
    m_palette->setTagCandidates(m_ctx.storage()->allTags());
    QStringList groupNames;
    for (const BookmarkGroup &group : m_ctx.bookmarks()->groups())
        groupNames.append(group.name);
    groupNames.sort(Qt::CaseInsensitive);
    m_palette->setGroupCandidates(groupNames);
    m_palette->setRecentCommands(m_ctx.settings()->recentPaletteCommands());
    m_palette->setRecentSearches(m_ctx.settings()->recentSearches());
    m_palette->setProfileCandidates(m_ctx.settings()->profileNames());
    m_palette->openPalette();
}

// ">export [format]": with a format the export runs straight away, without one
// the regular export dialog opens (preselected when a format was given).
// "images" opens the image-only folder flow instead of a file export.
void MainWindow::exportHistoryToFormat(const QString &format)
{
    if (format.trimmed().compare(QStringLiteral("images"), Qt::CaseInsensitive) == 0) {
        runImageExport(ExportImportManager::ImageExportRequest::Scope::CurrentFilter,
                       bulkSelectedIds(m_list));
        return;
    }
    ExportImportDialogs::ExportDialog dialog(m_ctx.bookmarks(), this);
    if (!format.trimmed().isEmpty()) {
        const QString wanted = format.trimmed().toLower();
        const QVector<ExportImportManager::ExportFormat> formats = {
            ExportImportManager::ExportFormat::Json, ExportImportManager::ExportFormat::Markdown,
            ExportImportManager::ExportFormat::Csv, ExportImportManager::ExportFormat::Html};
        for (ExportImportManager::ExportFormat candidate : formats) {
            if (ExportImportManager::formatId(candidate) == wanted) {
                dialog.setFormat(candidate);
                break;
            }
        }
    }
    if (dialog.exec() != QDialog::Accepted)
        return;

    ExportImportManager::ExportRequest request;
    request.path = dialog.filePath();
    request.format = dialog.format();
    request.includeSensitive = dialog.includeSensitive();
    switch (dialog.scope()) {
    case ExportImportDialogs::ExportDialog::Everything:
        request.scope = ExportImportManager::Scope::Everything;
        break;
    case ExportImportDialogs::ExportDialog::PinnedOnly:
        request.scope = ExportImportManager::Scope::PinnedOnly;
        break;
    case ExportImportDialogs::ExportDialog::GroupSubtree:
        request.scope = ExportImportManager::Scope::GroupSubtree;
        request.groupId = dialog.groupId();
        break;
    }
    QString error;
    // Chunked synchronous run on the GUI thread (same thread as the storage
    // connection): the progress callback pumps the event loop between batches
    // so Cancel takes effect promptly without any worker-thread SQL.
    std::atomic<bool> cancel{false};
    QProgressDialog progressDialog(tr("Exporting…"), tr("Cancel"), 0, 0, this);
    progressDialog.setWindowModality(Qt::WindowModal);
    progressDialog.setMinimumDuration(0);
    progressDialog.setLabelText(tr("Exporting…"));
    connect(&progressDialog, &QProgressDialog::canceled, this, [&cancel] {
        cancel.store(true, std::memory_order_relaxed);
    });
    progressDialog.show();
    int skippedSensitive = 0;
    const bool exported = m_ctx.io()->exportToFile(
        request, &error, &cancel, [&](int done, int total) {
            if (total > 0) {
                progressDialog.setMaximum(total);
                progressDialog.setValue(done);
            }
            progressDialog.setLabelText(tr("Exporting… %1 of %2 entries").arg(done).arg(total));
            QApplication::processEvents();
        }, &skippedSensitive);
    progressDialog.close();
    if (!exported)
        QMessageBox::warning(this, tr("Export failed"), error);
    else if (skippedSensitive > 0 && !request.includeSensitive)
        QMessageBox::information(this, tr("Export finished"),
                                 tr("History exported to %1.\n%2 sensitive %3 skipped.")
                                     .arg(request.path)
                                     .arg(skippedSensitive)
                                     .arg(skippedSensitive == 1 ? tr("entry was")
                                                                : tr("entries were")));
    else
        QMessageBox::information(this, tr("Export finished"),
                                 tr("History exported to %1.").arg(request.path));
}

// ">profile <name>": switches the whole setting set to a saved profile.
// The palette already accepted itself; unknown names warn with the profiles
// that do exist (saved in Settings ▸ Storage).
void MainWindow::applyProfileByName(const QString &name)
{
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty())
        return;
    QString error;
    if (!m_ctx.settings()->applyProfile(trimmed, &error)) {
        const QStringList profiles = m_ctx.settings()->profileNames();
        QMessageBox::warning(
            this, tr("Switch profile"),
            profiles.isEmpty()
                ? tr("%1 Save one in Settings ▸ Storage first.").arg(error)
                : tr("%1 Available: %2.").arg(error, profiles.join(QStringLiteral(", "))));
        return;
    }
    QMessageBox::information(this, tr("Switch profile"),
                             tr("Switched to profile “%1”.")
                                 .arg(m_ctx.settings()->activeProfile()));
}

void MainWindow::openSnippetDialog()
{
    const QPointer<QWidget> returnFocus = focusWidget();
    QString clip;
    if (m_selectedId != 0) {
        ClipboardRecord rec;
        if (m_ctx.storage()->fetchFull(m_selectedId, &rec))
            clip = rec.textData.isEmpty() ? rec.preview : rec.textData;
    }
    if (clip.isEmpty()) clip = QGuiApplication::clipboard()->text();
    SnippetDialog dlg(m_ctx.snippets(), clip, this);
    connect(&dlg, &SnippetDialog::insertRequested, this, [this](const QString &expanded){
        QGuiApplication::clipboard()->setText(expanded);
        QMessageBox::information(this, tr("Snippet"), tr("Expanded snippet copied to clipboard."));
    });
    dlg.exec();
    if (isVisible() && returnFocus && isAncestorOf(returnFocus))
        returnFocus->setFocus(Qt::OtherFocusReason);
}

void MainWindow::openTransformChain()
{
    const QPointer<QWidget> returnFocus = focusWidget();
    QString input;
    if (m_selectedId != 0) {
        ClipboardRecord rec;
        if (m_ctx.storage()->fetchFull(m_selectedId, &rec))
            input = rec.textData.isEmpty() ? rec.preview : rec.textData;
    }
    if (input.isEmpty()) input = QGuiApplication::clipboard()->text();
    if (input.isEmpty()) {
        QMessageBox::information(this, tr("Transform"), tr("Select an entry or copy text first."));
        return;
    }
    TransformChainDialog dlg(input, m_ctx.scripts(), this);
    if (dlg.exec() == QDialog::Accepted) {
        const QString out = dlg.resultText();
        if (!out.isEmpty()) {
            QGuiApplication::clipboard()->setText(out);
            QMessageBox::information(this, tr("Transform"), tr("Chain result copied to clipboard (%1 chars).").arg(out.size()));
        }
    }
    if (isVisible() && returnFocus && isAncestorOf(returnFocus))
        returnFocus->setFocus(Qt::OtherFocusReason);
}

void MainWindow::repositionCenteredOnActiveScreen()
{
    QScreen *screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    if (!screen)
        return;
    const QRect available = screen->availableGeometry();
    move(available.center() - QPoint(width() / 2, height() / 2));
}

void MainWindow::keyPressEvent(QKeyEvent *event)
{
    // Delete removes the selected entries, but only while the list owns the
    // focus: in the search field or the preview it keeps its usual meaning.
    if (event->key() == Qt::Key_Delete && event->modifiers() == Qt::NoModifier && m_list
        && (m_list->hasFocus() || m_list->viewport()->hasFocus())) {
        deleteSelected();
        event->accept();
        return;
    }
    if (event->matches(QKeySequence::Copy) && m_list
        && (m_list->hasFocus() || m_list->viewport()->hasFocus())) {
        copyCurrent();
        event->accept();
        return;
    }
    // Printable keys only reach here when no editor took them (line edits and
    // text views accept them first), so `/` and `?` are safe to grab here.
    if (event->key() == Qt::Key_Slash && !event->modifiers() && m_search) {
        m_search->setFocus();
        m_search->selectAll();
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Question
        && !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
        openCheatsheet();
        event->accept();
        return;
    }
    // Alt+1…5: §7 focus areas (search, list, preview, groups, timeline).
    if (event->modifiers() == Qt::AltModifier && event->key() >= Qt::Key_1
        && event->key() <= Qt::Key_5) {
        focusArea(event->key() - Qt::Key_1);
        event->accept();
        return;
    }
    switch (event->key()) {
    case Qt::Key_Escape:
        // Esc unwinds in reverse: search text, then filter chips, then close.
        if (m_search && !m_search->text().isEmpty()) {
            m_search->clear();
            event->accept();
            return;
        }
        if (activeFilterCount() > 0) {
            clearAllFilters();
            event->accept();
            return;
        }
        hide();
        event->accept();
        return;
    case Qt::Key_F: {
        if (event->modifiers() == Qt::ControlModifier) {
            m_search->setFocus();
            m_search->selectAll();
            event->accept();
            return;
        }
        break;
    }
    default:
        break;
    }
    // Numeric shortcuts 1-9: paste the Nth visible entry.
    if (event->key() >= Qt::Key_1 && event->key() <= Qt::Key_9 && !event->modifiers()) {
        const int row = event->key() - Qt::Key_1;
        if (row < m_model->rowCount()) {
            const qint64 id = m_model->data(m_model->index(row, 0),
                                            ClipboardListModel::IdRole).toLongLong();
            if (id != 0) {
                pasteEntry(id);
                event->accept();
                return;
            }
        }
    }
    QMainWindow::keyPressEvent(event);
}

void MainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    // Optional popup-like behaviour: hide when the window loses activation.
    if (event->type() == QEvent::ActivationChange && isActiveWindow() == false
        && m_ctx.settings()->hideOnFocusOut() && isVisible()) {
        // Don't hide while a modal dialog we spawned is working.
        if (QApplication::activeModalWidget() == nullptr
            && QApplication::activePopupWidget() == nullptr)
            hide();
    }
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    if (event && event->size().width() != event->oldSize().width())
        applyResponsiveMode(event->size().width());
}

void MainWindow::showEvent(QShowEvent *event)
{
    QMainWindow::showEvent(event);
    maybeShowFirstRunTour();
    // Opening history lands on the newest listed entry so Enter and the
    // preview have a target. An explicit Clear while the window stays open
    // is left empty until the next open or filter change.
    selectFirstListedEntry();
}

void MainWindow::applyResponsiveMode(int width)
{
    const DesignTokens::ShellMode mode = DesignTokens::shellModeForWidth(width);
    const bool modeChanged = mode != m_shellMode;
    if (modeChanged)
        saveSplitterForMode();
    m_shellMode = mode;

    // Preview: Wide = side-by-side splitter, Medium = bottom drawer,
    // Narrow = floating drawer (groups overlay stays as-is).
    if (m_preview && m_splitter && m_previewDock) {
        if (mode == DesignTokens::ShellMode::Wide) {
            if (m_previewDocked) {
                m_previewDock->hide();
                m_previewDock->setWidget(nullptr);
                m_splitter->addWidget(m_preview);
                m_preview->setMinimumWidth(DesignTokens::PreviewMinWidth);
                m_preview->show();
                m_previewDocked = false;
            } else {
                m_preview->setMinimumWidth(DesignTokens::PreviewMinWidth);
            }
            if (modeChanged)
                restoreSplitterForMode();
            else if (m_splitter->sizes().isEmpty() || m_splitter->sizes().at(0) <= 0)
                m_splitter->setSizes({420, DesignTokens::PreviewMinWidth});
        } else {
            if (!m_previewDocked) {
                m_preview->setMinimumWidth(0);
                m_previewDock->setWidget(m_preview);
                m_preview->show();
                m_previewDocked = true;
            }
            const bool wantDockVisible =
                mode == DesignTokens::ShellMode::Medium && m_selectedId != 0;
            removeDockWidget(m_previewDock);
            addDockWidget(mode == DesignTokens::ShellMode::Medium ? Qt::BottomDockWidgetArea
                                                                  : Qt::RightDockWidgetArea,
                          m_previewDock);
            m_previewDock->setFloating(mode == DesignTokens::ShellMode::Narrow);
            m_previewDock->setVisible(wantDockVisible);
            if (wantDockVisible)
                layoutPreviewDock();
            else
                m_previewDock->setMaximumHeight(QWIDGETSIZE_MAX);
        }
    }

    updateFilterBarMode();
    if (m_timeline)
        m_timeline->setVisible(m_ctx.settings()->timelineEnabled()
                               && width >= DesignTokens::TimelineCollapseWidth);
    // U10 groups overlay: under Wide the dock stays put; off Wide it floats
    // as a drawer instead of squeezing the list.
    if (m_groupsDock)
        m_groupsDock->setOverlayMode(mode != DesignTokens::ShellMode::Wide);
    // U10 narrow combo: visible exactly while the strip is collapsed.
    if (m_timelineCombo)
        m_timelineCombo->setVisible(m_ctx.settings()->timelineEnabled()
                                    && width < DesignTokens::TimelineCollapseWidth);
    updateTimelineCombo();
}

void MainWindow::layoutPreviewDock()
{
    if (!m_previewDock || m_shellMode == DesignTokens::ShellMode::Wide)
        return;
    // The preview's content sizeHint (the text document) is taller than the
    // drawer we want; cap the dock so the list keeps its rows instead of being
    // squeezed to one. The cap also doubles as the user's maximum drawer
    // height, which is a sensible ceiling for a preview.
    const int drawerHeight = qBound(
        200, int(height() * DesignTokens::PreviewDrawerHeightFraction),
        DesignTokens::PreviewDrawerMaxHeight);
    m_previewDock->setMaximumHeight(drawerHeight);
    m_previewDock->resize(width(), drawerHeight);
}

void MainWindow::updateTimelineCombo()
{
    if (!m_timeline || !m_timelineCombo)
        return;
    const QSignalBlocker blocker(m_timelineCombo);
    m_timelineCombo->clear();
    m_timelineCombo->addItem(tr("All days"), qint64(0));
    for (const auto &option : m_timeline->dayOptions()) {
        m_timelineCombo->addItem(tr("%1 (%n entrie(s))", nullptr, option.count).arg(option.label),
                                 option.fromMs);
    }
    // Sync with the strip's active bar (presets and Esc clear it → All days).
    const qint64 active = m_timeline->barDayStart(m_timeline->selectedBar());
    int row = 0;
    if (active != 0) {
        for (int i = 0; i < m_timelineCombo->count(); ++i) {
            if (m_timelineCombo->itemData(i).toLongLong() == active) {
                row = i;
                break;
            }
        }
    }
    m_timelineCombo->setCurrentIndex(row);
}

void MainWindow::saveSplitterForMode()
{
    if (!m_ctx.settings()->rememberWindowGeometry() || !m_splitter || m_previewDocked)
        return;
    m_ctx.settings()->setSplitterStateForMode(shellModeIndex(), m_splitter->saveState());
}

void MainWindow::restoreSplitterForMode()
{
    if (!m_splitter || m_previewDocked)
        return;
    const QByteArray state = m_ctx.settings()->splitterStateForMode(shellModeIndex());
    if (!state.isEmpty())
        m_splitter->restoreState(state);
    else if (m_splitter->sizes().isEmpty() || m_splitter->sizes().at(0) <= 0)
        m_splitter->setSizes({420, DesignTokens::PreviewMinWidth});
}

void MainWindow::updateFilterBarMode()
{
    // Search-first header: the button is always there, the combo row follows
    // its checked state (no width-dependent collapsing any more).
    const bool expanded = m_filtersButton && m_filtersButton->isChecked();
    if (m_filterRow)
        m_filterRow->setVisible(expanded);
    if (m_filtersButton) {
        const int count = activeFilterCount();
        m_filtersButton->setText(count > 0 ? tr("Filters (%1)").arg(count) : tr("Filters"));
    }
    // Keep the command bar inside a narrow window: labels give way to icons
    // before the bar can force the window's minimum above the narrow
    // breakpoint (the all-labels bar is the widest row in the window — with
    // it clamped the 720 px Narrow shell was unreachable by resizing, which
    // is why the threshold is measured, not a constant). "More" keeps its
    // label at every width: it is the only entry point to the secondary
    // actions. The 2 × SpaceS slack keeps a bar that merely exactly fits
    // from flipping between the two styles at one width.
    if (!m_commandButtons.isEmpty()) {
        const int available = qMax(0, width() - 2 * DesignTokens::shellMargin());
        const bool labelsFit = m_commandBarLabeledMinWidth > 0
            && m_commandBarLabeledMinWidth + 2 * DesignTokens::SpaceS <= available;
        const bool iconOnly = m_ctx.settings()->toolbarIconOnly() || !labelsFit;
        for (QToolButton *button : m_commandButtons)
            button->setToolButtonStyle(iconOnly ? Qt::ToolButtonIconOnly
                                               : Qt::ToolButtonTextBesideIcon);
    }
    // The app combo keeps its AppFilterWideMinWidth floor only while the row is expanded;
    // collapsed it may shrink again.
    if (m_appCombo)
        m_appCombo->setMinimumWidth(expanded ? DesignTokens::AppFilterWideMinWidth : 0);
}

QVector<MainWindow::FilterChip> MainWindow::currentFilterChips()
{
    // R2: one removable chip per active filter; × calls clear.
    QVector<FilterChip> chips;
    if (m_typeCombo && m_typeCombo->currentData().toInt() >= 0)
        chips.append({tr("Type: %1").arg(m_typeCombo->currentText()), tr("Type filter"),
                      [this] { clearTypeFilter(); }});
    if (m_dateCombo && m_dateCombo->currentData().toInt() != 0)
        chips.append({tr("Date: %1").arg(m_dateCombo->currentText()), tr("Date filter"),
                      [this] { clearDateFilter(); }});
    if (m_appCombo && !m_appCombo->currentData().toString().isEmpty())
        chips.append({tr("App: %1").arg(m_appCombo->currentText()), tr("Source app filter"),
                      [this] { clearAppFilter(); }});
    if (m_tagCombo && !m_tagCombo->currentData().toString().isEmpty())
        chips.append({tr("Tag: %1").arg(m_tagCombo->currentText()), tr("Tag filter"),
                      [this] { clearTagFilter(); }});
    if (m_groupFilter != 0) {
        QString name = tr("Group #%1").arg(m_groupFilter);
        for (const BookmarkGroup &group : m_ctx.bookmarks()->groups()) {
            if (group.id == m_groupFilter) {
                name = group.name;
                break;
            }
        }
        chips.append({tr("Group: %1").arg(name), tr("Group filter"),
                      [this] { clearGroupFilter(); }});
    }
    if (m_pinnedOnlyAction && m_pinnedOnlyAction->isChecked())
        chips.append({tr("Pinned only"), tr("Pinned filter"), [this] { clearPinnedFilter(); }});
    if (m_sensitiveAction && m_sensitiveAction->isChecked())
        chips.append({tr("Audit"), tr("Sensitive filter"), [this] { clearSensitiveFilter(); }});
    if (m_search && !m_search->text().trimmed().isEmpty())
        chips.append({tr("Search: %1").arg(m_search->text().trimmed().left(24)),
                      tr("Search filter"), [this] { clearSearchFilter(); }});
    return chips;
}

void MainWindow::rebuildFilterChips()
{
    if (!m_chipRow || !m_chipLayout)
        return;
    // Drop old chips (keep the trailing stretch).
    QList<QWidget *> old;
    for (int i = 0; i < m_chipLayout->count(); ++i) {
        if (QWidget *widget = m_chipLayout->itemAt(i)->widget())
            old.append(widget);
    }
    for (QWidget *widget : old) {
        m_chipLayout->removeWidget(widget);
        widget->deleteLater();
    }
    const QVector<FilterChip> chips = currentFilterChips();
    for (const FilterChip &chip : chips) {
        QWidget *widget = UiHelpers::makeChip(chip.label, chip.accessibleName, m_chipRow,
                                              chip.clear);
        m_chipLayout->insertWidget(m_chipLayout->count() - 1, widget);
        UiHelpers::animate(widget, UiHelpers::MotionKind::Chip);
    }
    // Two or more filters: one click clears the whole stack instead of one
    // chip at a time. Rebuilt with the chips, so it never goes stale.
    if (chips.size() >= 2) {
        auto *clearAll = new QPushButton(tr("Clear all"), m_chipRow);
        clearAll->setFlat(true);
        clearAll->setCursor(Qt::PointingHandCursor);
        clearAll->setMinimumHeight(DesignTokens::TouchTargetCompact);
        clearAll->setToolTip(tr("Remove every active filter"));
        clearAll->setAccessibleName(tr("Clear all filters"));
        clearAll->setAccessibleDescription(clearAll->toolTip());
        connect(clearAll, &QPushButton::clicked, this, &MainWindow::clearAllFilters);
        m_chipLayout->insertWidget(m_chipLayout->count() - 1, clearAll);
    }
    m_chipRow->setVisible(!chips.isEmpty());
    // New chips are created after the window: put them back into the visual
    // Tab position (between the command bar and the timeline).
    applyTabOrder();
}

void MainWindow::clearTypeFilter()
{
    if (m_typeCombo)
        m_typeCombo->setCurrentIndex(0);
}

void MainWindow::clearDateFilter()
{
    if (m_dateCombo)
        m_dateCombo->setCurrentIndex(0);
}

void MainWindow::clearAppFilter()
{
    if (m_appCombo)
        m_appCombo->setCurrentIndex(0);
}

void MainWindow::clearTagFilter()
{
    if (m_tagCombo)
        m_tagCombo->setCurrentIndex(0);
}

void MainWindow::clearGroupFilter()
{
    m_groupFilter = 0;
    applyCurrentFilter();
}

void MainWindow::clearPinnedFilter()
{
    if (m_pinnedOnlyAction)
        m_pinnedOnlyAction->setChecked(false);
}

void MainWindow::clearSensitiveFilter()
{
    if (m_sensitiveAction)
        m_sensitiveAction->setChecked(false);
}

void MainWindow::clearSearchFilter()
{
    if (m_search) {
        m_search->clear();
        applyCurrentFilter();
    }
}

void MainWindow::clearAllFilters()
{
    // One refresh for the whole reset: block the per-control signals (each
    // combo/toggle otherwise re-runs the filter on its own), then apply once.
    // Sort is not a filter and is left alone.
    const QSignalBlocker typeBlocker(m_typeCombo);
    const QSignalBlocker dateBlocker(m_dateCombo);
    const QSignalBlocker appBlocker(m_appCombo);
    const QSignalBlocker tagBlocker(m_tagCombo);
    const QSignalBlocker pinnedBlocker(m_pinnedOnlyAction);
    const QSignalBlocker sensitiveBlocker(m_sensitiveAction);
    const QSignalBlocker timelineBlocker(m_timeline);
    if (m_typeCombo)
        m_typeCombo->setCurrentIndex(0);
    if (m_dateCombo)
        m_dateCombo->setCurrentIndex(0);
    if (m_appCombo)
        m_appCombo->setCurrentIndex(0);
    if (m_tagCombo)
        m_tagCombo->setCurrentIndex(0);
    m_groupFilter = 0;
    if (m_pinnedOnlyAction)
        m_pinnedOnlyAction->setChecked(false);
    if (m_sensitiveAction)
        m_sensitiveAction->setChecked(false);
    if (m_timeline)
        m_timeline->clearSelection();
    if (m_search)
        m_search->clear();
    applyCurrentFilter();
}

int MainWindow::activeFilterCount() const
{
    int count = 0;
    if (m_typeCombo && m_typeCombo->currentData().toInt() >= 0)
        ++count;
    if (m_dateCombo && m_dateCombo->currentData().toInt() != 0)
        ++count;
    if (m_appCombo && !m_appCombo->currentData().toString().isEmpty())
        ++count;
    if (m_tagCombo && !m_tagCombo->currentData().toString().isEmpty())
        ++count;
    if (m_groupFilter != 0)
        ++count;
    if (m_pinnedOnlyAction && m_pinnedOnlyAction->isChecked())
        ++count;
    if (m_sensitiveAction && m_sensitiveAction->isChecked())
        ++count;
    if (m_search && !m_search->text().trimmed().isEmpty())
        ++count;
    return count;
}

void MainWindow::hideEvent(QHideEvent *event)
{
    QMainWindow::hideEvent(event);
    // Persist the session state while hidden: the next start restores it.
    if (m_ctx.settings()->rememberWindowGeometry()) {
        m_ctx.settings()->setWindowGeometry(saveGeometry());
        saveSplitterForMode();
        if (!m_previewDocked && m_splitter)
            m_ctx.settings()->setSplitterState(m_splitter->saveState());
    }
    if (m_ctx.settings()->restoreLastFilter() && m_model)
        m_ctx.settings()->setLastFilter(m_model->filter().toJsonString());
}
