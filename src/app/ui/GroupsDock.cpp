#include "GroupsDock.h"

#include "DesignTokens.h"
#include "GroupTreeModel.h"
#include "UiHelpers.h"

#include <QAction>
#include <QApplication>
#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QIcon>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QToolBar>
#include <QTreeView>
#include <QVBoxLayout>

namespace {

// The empty state is a centered card, not a full-bleed overlay: cap its width
// and center it in the tree viewport so long hints wrap instead of stretching.
void centerEmptyState(QWidget *state, QWidget *viewport)
{
    if (!state || !viewport)
        return;
    state->adjustSize();
    const int width = qBound(220, qMin(viewport->width(), 420), viewport->width());
    state->resize(width, state->height());
    const int x = (viewport->width() - width) / 2;
    const int y = qMax(0, (viewport->height() - state->height()) / 2);
    state->move(x, y);
}

// Group colors default to the scheme's own accent rather than a fixed blue.
QColor defaultGroupColor()
{
    return QApplication::palette().color(QPalette::Highlight);
}

// A short curated list of Breeze icon names suitable for groups; editable.
const char *kIconPresets[] = {
    "folder",       "bookmarks",   "edit-paste",  "favorite",    "starred",
    "view-calendar", "mail-message", "web-browser", "dialog-password", "development",
    "folder-documents", "folder-download", "media-playback-start", "tag", "flag",
};

// Tree view that marks the group the dragged entries would land on, so the
// drop target is visible before the mouse button is released. The hovered
// row also carries the dragged-entry count (U10), in the same Highlight /
// HighlightedText badge language as the list drag pixmap.
class DropTargetTreeView : public QTreeView {
public:
    using QTreeView::QTreeView;

protected:
    void dragMoveEvent(QDragMoveEvent *event) override
    {
        setDropIndex(indexAt(event->position().toPoint()));
        m_dropCount = GroupTreeModel::entryCount(event->mimeData());
        QTreeView::dragMoveEvent(event);
    }

    void dragLeaveEvent(QDragLeaveEvent *event) override
    {
        setDropIndex({});
        m_dropCount = 0;
        QTreeView::dragLeaveEvent(event);
    }

    void dropEvent(QDropEvent *event) override
    {
        setDropIndex({});
        m_dropCount = 0;
        QTreeView::dropEvent(event);
    }

    void drawRow(QPainter *painter, const QStyleOptionViewItem &option,
                 const QModelIndex &index) const override
    {
        if (index == m_dropIndex) {
            QColor wash = palette().color(QPalette::Highlight);
            wash.setAlpha(DesignTokens::DropTargetAlpha);
            painter->fillRect(option.rect, wash);
            if (m_dropCount > 0) {
                const QString text = QString::number(m_dropCount);
                const QFontMetrics metrics(font());
                const int badgeHeight = metrics.height();
                const int badgeWidth =
                    metrics.horizontalAdvance(text) + 2 * DesignTokens::SpaceS;
                const QRect badge(option.rect.right() - badgeWidth - DesignTokens::SpaceS,
                                  option.rect.center().y() - badgeHeight / 2, badgeWidth,
                                  badgeHeight);
                painter->setPen(Qt::NoPen);
                painter->setBrush(palette().color(QPalette::Highlight));
                painter->drawRoundedRect(badge, DesignTokens::radiusM(), DesignTokens::radiusM());
                painter->setPen(palette().color(QPalette::HighlightedText));
                painter->drawText(badge, Qt::AlignCenter, text);
            }
        }
        QTreeView::drawRow(painter, option, index);
    }

private:
    void setDropIndex(const QModelIndex &index)
    {
        if (m_dropIndex == index)
            return;
        m_dropIndex = index;
        viewport()->update();
    }

    QModelIndex m_dropIndex;
    int m_dropCount = 0; // entries carried by the current drag (0 = none/group)
};

// Group rows carry the entry count as a right-aligned pill. The model's
// DisplayRole keeps "Name (count)" for screen readers and tests, but the tree
// paints the two parts apart so a long name elides instead of pushing the
// count out of a narrow drawer.
class GroupCountDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        opt.text.clear(); // painted below, name and count apart
        QStyle *style = opt.widget ? opt.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);

        const QRect textRect =
            style->subElementRect(QStyle::SE_ItemViewItemText, &opt, opt.widget);
        if (!textRect.isValid() || textRect.width() <= 0)
            return;

        const QString countText =
            QString::number(index.data(GroupTreeModel::EntryCountRole).toInt());
        const QFontMetrics metrics(opt.font);
        const int pillWidth =
            qMin(textRect.width(), metrics.horizontalAdvance(countText) + 2 * DesignTokens::SpaceS);
        const int pillHeight = qMin(metrics.height(), textRect.height());
        const QRect pill(textRect.right() - pillWidth + 1,
                         textRect.center().y() - pillHeight / 2 + 1, pillWidth, pillHeight);

        const bool selected = opt.state & QStyle::State_Selected;
        const bool enabled = opt.state & QStyle::State_Enabled;
        const bool active = opt.state & QStyle::State_Active;

        QRect nameRect = textRect;
        nameRect.setRight(pill.left() - DesignTokens::SpaceS);

        painter->save();
        painter->setFont(opt.font);
        painter->setPen(DesignTokens::previewTextColor(opt.palette, selected, enabled, active));
        painter->drawText(
            nameRect, Qt::AlignLeft | Qt::AlignVCenter,
            metrics.elidedText(index.data(GroupTreeModel::NameRole).toString(), Qt::ElideRight,
                               nameRect.width()));
        if (selected)
            painter->setBrush(Qt::NoBrush);
        else
            painter->setBrush(DesignTokens::groupCountFill(opt.palette));
        painter->setPen(Qt::NoPen);
        painter->drawRoundedRect(pill, DesignTokens::radiusL(), DesignTokens::radiusL());
        painter->setPen(DesignTokens::groupCountTextColor(opt.palette, selected, active));
        painter->drawText(pill, Qt::AlignCenter, countText);
        painter->restore();
    }
};

class GroupDialog : public QDialog {
public:
    GroupDialog(QWidget *parent, const QString &title, const QString &name, const QColor &color,
                const QString &icon)
        : QDialog(parent)
    {
        setWindowTitle(title);
        setAccessibleName(title);
        auto *layout = new QVBoxLayout(this);

        auto *nameRow = new QHBoxLayout();
        auto *nameLabel = new QLabel(tr("Name:"), this);
        nameRow->addWidget(nameLabel);
        m_nameEdit = new QLineEdit(name, this);
        m_nameEdit->setAccessibleName(tr("Group name"));
        nameLabel->setBuddy(m_nameEdit);
        UiHelpers::ensureControlHeight(m_nameEdit);
        m_nameEdit->setFocus();
        nameRow->addWidget(m_nameEdit, 1);
        layout->addLayout(nameRow);

        auto *colorRow = new QHBoxLayout();
        auto *colorLabel = new QLabel(tr("Color:"), this);
        colorRow->addWidget(colorLabel);
        auto *colorButton = new QPushButton(tr("Pick…"), this);
        colorButton->setAccessibleName(tr("Pick group color"));
        colorLabel->setBuddy(colorButton);
        UiHelpers::ensureControlHeight(colorButton);
        m_color = color.isValid() ? color : QColor();
        updateColorButton(colorButton);
        connect(colorButton, &QPushButton::clicked, this, [this, colorButton] {
            const QColor picked =
                QColorDialog::getColor(m_color.isValid() ? m_color : defaultGroupColor(),
                                       this, tr("Group color"));
            if (picked.isValid()) {
                m_color = picked;
                updateColorButton(colorButton);
            }
        });
        colorRow->addWidget(colorButton);
        auto *clearColor = new QPushButton(tr("None"), this);
        clearColor->setAccessibleName(tr("Clear group color"));
        UiHelpers::ensureControlHeight(clearColor);
        connect(clearColor, &QPushButton::clicked, this, [this, colorButton] {
            m_color = QColor();
            updateColorButton(colorButton);
        });
        colorRow->addWidget(clearColor);
        colorRow->addStretch(1);
        layout->addLayout(colorRow);

        auto *iconRow = new QHBoxLayout();
        auto *iconLabel = new QLabel(tr("Icon:"), this);
        iconRow->addWidget(iconLabel);
        m_iconCombo = new QComboBox(this);
        m_iconCombo->setAccessibleName(tr("Group icon"));
        iconLabel->setBuddy(m_iconCombo);
        UiHelpers::ensureControlHeight(m_iconCombo);
        m_iconCombo->setEditable(true);
        for (const char *preset : kIconPresets)
            m_iconCombo->addItem(QIcon::fromTheme(QString::fromLatin1(preset)),
                                 QString::fromLatin1(preset));
        m_iconCombo->setCurrentText(icon.isEmpty() ? QStringLiteral("folder") : icon);
        iconRow->addWidget(m_iconCombo, 1);
        layout->addLayout(iconRow);

        auto *buttons =
            new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        UiHelpers::styleDialog(this);
        UiHelpers::styleDialogButtons(buttons);
        layout->addWidget(buttons);

        connect(m_nameEdit, &QLineEdit::textChanged, this, [this, buttons](const QString &text) {
            buttons->button(QDialogButtonBox::Ok)->setEnabled(!text.trimmed().isEmpty());
        });
    }

    QString groupName() const { return m_nameEdit->text().trimmed(); }
    QColor color() const { return m_color; }
    QString iconName() const { return m_iconCombo->currentText().trimmed(); }

private:
    void updateColorButton(QPushButton *button)
    {
        button->setText(m_color.isValid() ? m_color.name() : tr("None"));
    }
    QLineEdit *m_nameEdit = nullptr;
    QColor m_color;
    QComboBox *m_iconCombo = nullptr;
};

} // namespace

GroupsDock::GroupsDock(BookmarkManager *bookmarks, QWidget *parent,
                       IClipboardStorage *storage)
    : QDockWidget(tr("Favorites & Groups"), parent)
    , m_bookmarks(bookmarks)
    , m_host(parent)
{
    setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    setFeatures(DockWidgetMovable | DockWidgetClosable);
    setAccessibleName(tr("Favorites & Groups"));
    setAccessibleDescription(tr("Groups dock"));
    // One quiet title rule and a hairline under the action row; the dock
    // title carries the panel name without a filled header bar.
    setStyleSheet(QStringLiteral(
                      "QDockWidget::title { padding: %1px %2px; font-weight: 600; }"
                      "QToolBar { border: none; border-bottom: 1px solid palette(mid); }")
                      .arg(DesignTokens::SpaceS)
                      .arg(DesignTokens::SpaceM));

    auto *container = new QWidget(this);
    auto *layout = new QVBoxLayout(container);
    UiHelpers::setOuterMargins(layout, &DesignTokens::windowMargin);
    UiHelpers::setTokenSpacing(layout, &DesignTokens::sectionSpacing);

    auto *toolbar = new QToolBar(container);
    toolbar->setMovable(false);
    toolbar->setIconSize(QSize(DesignTokens::IconS, DesignTokens::IconS));
    toolbar->setMinimumHeight(DesignTokens::TouchTargetCompact);
    // A quiet row of flat actions, not a second title bar. Hover/pressed/
    // focus stay with the platform style (Breeze paints the subtle wash);
    // only the chrome (no border, compact padding, shared radius) is set.
    toolbar->setStyleSheet(QStringLiteral(
                               "QToolBar { border: none; background: transparent; padding: 0; }"
                               "QToolButton { padding: %1px %2px; border-radius: %3px; }")
                               .arg(DesignTokens::SpaceXs)
                               .arg(DesignTokens::SpaceS)
                               .arg(DesignTokens::radiusM()));
    QAction *newAction = toolbar->addAction(QIcon::fromTheme(QStringLiteral("list-add")),
                                            tr("New group"));
    connect(newAction, &QAction::triggered, this, &GroupsDock::newGroup);
    m_editAction = toolbar->addAction(QIcon::fromTheme(QStringLiteral("configure")), tr("Edit"));
    m_editAction->setObjectName(QStringLiteral("editGroupAction"));
    connect(m_editAction, &QAction::triggered, this, &GroupsDock::editSelected);
    m_deleteAction = toolbar->addAction(QIcon::fromTheme(QStringLiteral("list-remove")),
                                        tr("Delete"));
    m_deleteAction->setObjectName(QStringLiteral("deleteGroupAction"));
    connect(m_deleteAction, &QAction::triggered, this, &GroupsDock::deleteSelected);
    layout->addWidget(toolbar);

    m_model = new GroupTreeModel(bookmarks, this, storage);
    connect(m_model, &GroupTreeModel::entriesDropped, this, &GroupsDock::entriesDropped);

    m_tree = new DropTargetTreeView(container);
    m_tree->setModel(m_model);
    m_tree->setItemDelegate(new GroupCountDelegate(m_tree));
    m_tree->setAccessibleName(tr("Favorite groups"));
    m_tree->setAccessibleDescription(
        tr("Select a group to filter history. Use the arrow keys to navigate and expand groups."));
    m_defaultTreeIndentation = m_tree->indentation();
    m_tree->setHeaderHidden(true);
    UiHelpers::styleQuietTree(m_tree);
    m_tree->setDragDropMode(QAbstractItemView::DragDrop);
    m_tree->setDragEnabled(true);
    m_tree->setAcceptDrops(true);
    m_tree->setDropIndicatorShown(true);
    m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
    UiHelpers::enableTouchScroll(m_tree);
    connect(m_tree->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            &GroupsDock::onSelectionChanged);
    connect(m_model, &QAbstractItemModel::rowsInserted, this, [this] { updateEmptyState(); });
    connect(m_model, &QAbstractItemModel::rowsRemoved, this, [this] { updateEmptyState(); });
    connect(m_model, &QAbstractItemModel::modelReset, this, [this] { updateEmptyState(); });
    layout->addWidget(m_tree, 1);

    // U13 empty state overlay for the group tree: one short line and one
    // action, so it still fits the floating drawer on a narrow window.
    // Keep mouse events enabled so the embedded "New group" button stays clickable.
    m_emptyState = UiHelpers::makeEmptyState(
        QStringLiteral("folder"), tr("No groups yet"),
        tr("Create a group, then drag entries onto it."), m_tree->viewport(), tr("New group"),
        [this] { newGroup(); });
    m_emptyState->setAccessibleName(tr("Groups empty state"));
    m_emptyState->hide();
    m_tree->viewport()->installEventFilter(this);

    m_showAllButton = new QPushButton(tr("Show all entries"), container);
    UiHelpers::ensureControlHeight(m_showAllButton);
    m_showAllButton->setFlat(true);
    m_showAllButton->setMinimumHeight(DesignTokens::commandBarHeight());
    m_showAllButton->setObjectName(QStringLiteral("showAllEntriesButton"));
    connect(m_showAllButton, &QPushButton::clicked, this, [this] { emit groupSelected(0); });
    layout->addWidget(m_showAllButton);

    setWidget(container);
    updateEmptyState(); // fresh installs start with no groups: show the state now,
                        // not only after the first model signal fires
}

void GroupsDock::newGroup()
{
    // Parent = currently selected group (top level when nothing selected).
    qint64 parentId = 0;
    const QModelIndex current = m_tree->currentIndex();
    if (current.isValid()) {
        const auto parent = m_model->groupForIndex(m_model->parent(current));
        if (parent.has_value())
            parentId = parent->id;
        else {
            const auto group = m_model->groupForIndex(current);
            if (group.has_value())
                parentId = group->id;
        }
    }

    GroupDialog dialog(this, tr("New group"), QString(), QColor(), QString());
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (m_bookmarks->createGroup(dialog.groupName(), parentId,
                                 dialog.color().isValid() ? dialog.color().name() : QString(),
                                 dialog.iconName())
        == 0) {
        QMessageBox::warning(this, tr("New group"),
                             tr("A group named “%1” already exists here.").arg(dialog.groupName()));
    }
}

void GroupsDock::editSelected()
{
    const QModelIndex current = m_tree->currentIndex();
    const auto group = m_model->groupForIndex(current);
    if (!group.has_value())
        return;

    GroupDialog dialog(this, tr("Edit group"), group->name, QColor(group->color), group->icon);
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (!m_bookmarks->updateGroup(group->id, dialog.groupName(),
                                  dialog.color().isValid() ? dialog.color().name() : QString(),
                                  dialog.iconName())) {
        QMessageBox::warning(this, tr("Edit group"),
                             tr("A group named “%1” already exists here.").arg(dialog.groupName()));
    }
}

void GroupsDock::deleteSelected()
{
    const QModelIndex current = m_tree->currentIndex();
    const auto group = m_model->groupForIndex(current);
    if (!group.has_value())
        return;
    const QMessageBox::StandardButton answer = QMessageBox::question(
        this, tr("Delete group"),
        tr("Delete group “%1”?\nIts entries stay in history; child groups move one level up.")
            .arg(group->name),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer == QMessageBox::Yes)
        m_bookmarks->deleteGroup(group->id);
}

void GroupsDock::onSelectionChanged()
{
    const QModelIndex current = m_tree->currentIndex();
    const auto group = m_model->groupForIndex(current);
    updateActionStates();
    emit groupSelected(group.has_value() ? group->id : qint64(0));
}

void GroupsDock::updateActionStates()
{
    // No group under the cursor means Edit and Delete have nothing to act on;
    // disabling them (instead of silently doing nothing) shows that state.
    const bool hasGroup = m_model && m_tree
        && m_model->groupForIndex(m_tree->currentIndex()).has_value();
    if (m_editAction)
        m_editAction->setEnabled(hasGroup);
    if (m_deleteAction)
        m_deleteAction->setEnabled(hasGroup);
}

void GroupsDock::focusTree()
{
    if (m_tree)
        m_tree->setFocus();
}

void GroupsDock::setOverlayMode(bool overlay)
{
    if (overlay == m_overlayMode)
        return;
    m_overlayMode = overlay;
    // The host is captured before setFloating: a floating dock is reparented
    // to its own window, so parentWidget() no longer names the main window.
    QWidget *host = m_host.data();
    if (m_tree) {
        // Save horizontal room for the count pill and elided group name while
        // the tree is in its narrow overlay drawer.
        m_tree->setIndentation(overlay ? DesignTokens::SpaceL : m_defaultTreeIndentation);
    }
    setFloating(overlay);
    if (host) {
        overlay ? host->installEventFilter(this) : host->removeEventFilter(this);
    }
    if (overlay) {
        fitOverlayWidth();
        setAccessibleDescription(tr("Groups overlay drawer"));
    } else {
        setAccessibleDescription(tr("Groups dock"));
    }
}

void GroupsDock::fitOverlayWidth()
{
    const int hostWidth = m_host ? m_host->width() : 0;
    const int target = DesignTokens::groupDrawerWidth(hostWidth);
    if (width() != target)
        resize(target, height());
}

void GroupsDock::updateEmptyState()
{
    if (!m_emptyState || !m_tree)
        return;
    const bool empty = m_model->rowCount() == 0;
    centerEmptyState(m_emptyState, m_tree->viewport());
    m_emptyState->setVisible(empty);
    // Nothing to reset while no group can hold a filter.
    if (m_showAllButton)
        m_showAllButton->setVisible(!empty);
    updateActionStates();
}

bool GroupsDock::eventFilter(QObject *watched, QEvent *event)
{
    if (m_emptyState && watched == m_tree->viewport() && event->type() == QEvent::Resize)
        centerEmptyState(m_emptyState, m_tree->viewport());
    // Floating drawer: the width follows the host window as it narrows/widens.
    if (m_overlayMode && watched == m_host.data() && event->type() == QEvent::Resize)
        fitOverlayWidth();
    return QDockWidget::eventFilter(watched, event);
}
