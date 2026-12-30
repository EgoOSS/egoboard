#include "QuickPasteMenu.h"

#include "ClipboardListModel.h"
#include "ClipboardRecord.h"
#include "ContentType.h"
#include "DesignTokens.h"
#include "SearchEngine.h"
#include "StorageManager.h"
#include "UiHelpers.h"
#include "../KWinCursorTracker.h"
#include "../LayerShellHelper.h"
#include "../SettingsManager.h"

#include <QApplication>
#include <QDateTime>
#include <QFrame>
#include <QGuiApplication>
#include <QFont>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPalette>
#include <QScreen>
#include <QStyledItemDelegate>
#include <QStyle>
#include <QStyleOptionViewItem>
#include <QTimer>
#include <QVBoxLayout>

namespace {

// One quick-paste row: number chip, type icon in a tile, title and meta.
// The number and icon stay apart so the row scans as "1 · text · …" at a
// glance; the selected row carries the same accent bar as the history list.
class QuickPasteDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const QFont titleFont = DesignTokens::semibold(option.font, DesignTokens::TypeTitleOffset);
        const QFontMetrics titleMetrics(titleFont);
        const bool hasMeta = index.data(Qt::DisplayRole).toString().contains(QLatin1Char('\n'));
        int textHeight = titleMetrics.height();
        if (hasMeta) {
            textHeight += DesignTokens::SpaceXs
                + QFontMetrics(DesignTokens::captionFont(option.font)).height();
        }
        const int contentHeight = qMax(DesignTokens::IconTileSize, textHeight);
        return QSize(option.rect.width(),
                     contentHeight + 2 * DesignTokens::QuickPasteRowPaddingV);
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        opt.text.clear();
        opt.icon = QIcon();
        QStyle *style = opt.widget ? opt.widget->style() : QApplication::style();
        const bool selected = option.state & QStyle::State_Selected;
        const bool active = option.state & QStyle::State_Active;
        // Selected rows use the palette-driven item surface. Unselected rows
        // stay transparent so the themed card shows through; drawing the
        // native item background here can reintroduce the platform palette.
        if (selected)
            style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);
        if (selected) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(DesignTokens::rowAccent(option.palette, active));
            painter->drawRoundedRect(
                QRect(option.rect.left(), option.rect.top() + DesignTokens::SpaceS,
                      DesignTokens::RowAccentWidth,
                      option.rect.height() - 2 * DesignTokens::SpaceS),
                DesignTokens::radiusS(), DesignTokens::radiusS());
        }
        const int left = option.rect.left() + DesignTokens::SpaceS;
        const int top = option.rect.top();
        const int height = option.rect.height();
        const QFontMetrics metrics(option.font);
        const QFont titleFont = DesignTokens::semibold(option.font, DesignTokens::TypeTitleOffset);
        const QFontMetrics titleMetrics(titleFont);
        const bool hasMeta = index.data(Qt::DisplayRole).toString().contains(QLatin1Char('\n'));
        const QFont metaFont = DesignTokens::captionFont(option.font);
        const QFontMetrics metaMetrics(metaFont);
        const int textBlockHeight = titleMetrics.height()
            + (hasMeta ? DesignTokens::SpaceXs + metaMetrics.height() : 0);
        const int textBlockTop = top + (height - textBlockHeight) / 2;
        const QString number = QString::number(index.row() + 1);
        // The index is a quiet cue, not a heading: one point down and semibold.
        QFont numberFont = option.font;
        numberFont.setWeight(QFont::DemiBold);
        painter->setPen(DesignTokens::metaTextColor(option.palette, selected, true, active));
        painter->setFont(numberFont);
        const int numberWidth = metrics.horizontalAdvance(number) + 2 * DesignTokens::SpaceXs;
        const QRect numberRect(left, top + (height - metrics.height()) / 2, numberWidth,
                               metrics.height());
        painter->drawText(numberRect, Qt::AlignCenter, number);
        const QRect tile(left + numberWidth + DesignTokens::SpaceXs,
                         top + (height - DesignTokens::IconTileSize) / 2,
                         DesignTokens::IconTileSize, DesignTokens::IconTileSize);
        painter->setPen(Qt::NoPen);
        painter->setBrush(DesignTokens::iconTileFill(option.palette, selected));
        painter->drawRoundedRect(tile, DesignTokens::radiusL(), DesignTokens::radiusL());
        const QIcon icon = index.data(Qt::DecorationRole).value<QIcon>();
        if (!icon.isNull())
            icon.paint(painter,
                       QRect(tile.center().x() - DesignTokens::IconM / 2,
                             tile.center().y() - DesignTokens::IconM / 2, DesignTokens::IconM,
                             DesignTokens::IconM),
                       Qt::AlignCenter);
        const QString title = index.data(Qt::DisplayRole).toString();
        const QStringList lines = title.split(QLatin1Char('\n'));
        const QString firstLine = lines.isEmpty() ? QString() : lines.first();
        const int textLeft = tile.right() + DesignTokens::SpaceS;
        const int textWidth = option.rect.right() - DesignTokens::SpaceS - textLeft;
        painter->setFont(titleFont);
        painter->setPen(DesignTokens::previewTextColor(option.palette, selected, true, active));
        painter->drawText(QRect(textLeft, textBlockTop, textWidth, titleMetrics.height()),
                          Qt::AlignVCenter | Qt::AlignLeft,
                          titleMetrics.elidedText(firstLine, Qt::ElideRight,
                                                  qMax(0, textWidth)));
        if (lines.size() > 1) {
            painter->setFont(metaFont);
            painter->setPen(DesignTokens::metaTextColor(option.palette, selected, true, active));
            painter->drawText(QRect(textLeft, textBlockTop + titleMetrics.height()
                                               + DesignTokens::SpaceXs,
                                    textWidth, metaMetrics.height()),
                              Qt::AlignVCenter | Qt::AlignLeft,
                              metaMetrics.elidedText(lines.at(1), Qt::ElideRight,
                                                     qMax(0, textWidth)));
        }
        painter->restore();
    }
};

QString typeIconName(ContentType type)
{
    switch (type) {
    case ContentType::Image:
        return QStringLiteral("image-x-generic");
    case ContentType::RichText:
        return QStringLiteral("text-html");
    case ContentType::Files:
        return QStringLiteral("folder");
    case ContentType::Text:
    default:
        return QStringLiteral("text-x-generic");
    }
}

} // namespace

QuickPasteMenu::QuickPasteMenu(StorageManager *storage, int itemCount, QWidget *parent)
    : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint)
    , m_storage(storage)
    , m_itemCount(qBound(1, itemCount, 9))
{
    setAttribute(Qt::WA_ShowWithoutActivating, false);
    // Frameless and rounded: the card below carries the frame, the margin
    // around it holds the shadow.
    setAttribute(Qt::WA_TranslucentBackground, true);
    setFocusPolicy(Qt::StrongFocus);
    setAccessibleName(tr("Quick paste"));
    setAccessibleDescription(tr("Filter and paste recent clipboard entries."));

    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(DesignTokens::QuickPasteOuterMargin,
                              DesignTokens::QuickPasteOuterMargin,
                              DesignTokens::QuickPasteOuterMargin,
                              DesignTokens::QuickPasteOuterMargin);

    auto *card = UiHelpers::makePopupPanel(this);
    card->setObjectName(QStringLiteral("quickPasteCard"));
    outer->addWidget(card);

    auto *layout = new QVBoxLayout(card);
    layout->setContentsMargins(DesignTokens::QuickPasteCardPaddingH,
                               DesignTokens::QuickPasteCardPaddingV,
                               DesignTokens::QuickPasteCardPaddingH,
                               DesignTokens::QuickPasteCardPaddingV);
    layout->setSpacing(DesignTokens::QuickPasteSpacing);

    // Minimal popup: no title row — the search field is the header and the
    // list is the content. Focus starts in the field.
    m_search = new QLineEdit(card);
    m_search->setPlaceholderText(tr("Quick paste — type to filter…  •  type: app:"));
    m_search->setClearButtonEnabled(true);
    m_search->setAccessibleName(tr("Filter quick paste entries"));
    UiHelpers::styleSearchField(m_search);
    m_search->setMinimumHeight(DesignTokens::QuickPasteSearchHeight);
    layout->addWidget(m_search);

    m_list = new QListWidget(card);
    m_list->setWordWrap(false);
    m_list->setUniformItemSizes(true);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setAccessibleName(tr("Quick paste entries"));
    m_list->setAccessibleDescription(
        tr("Recent entries; click, press 1-9, or Enter to paste; Ctrl+C copies without pasting"));
    m_list->setItemDelegate(new QuickPasteDelegate(m_list));
    UiHelpers::styleItemList(m_list);
    layout->addWidget(m_list, 1);

    // R3: an empty result is a state, not a blank box.
    m_emptyHint = UiHelpers::makeHint(tr("No matching entries — try another word."), card,
                                      /*richText=*/false);
    m_emptyHint->setObjectName(QStringLiteral("quickPasteEmptyHint"));
    m_emptyHint->setAlignment(Qt::AlignCenter);
    m_emptyHint->setAccessibleName(tr("No matching entries"));
    m_emptyHint->setFont(DesignTokens::bodyFont(m_emptyHint->font()));
    m_emptyHint->hide();
    layout->addWidget(m_emptyHint);

    // The footer is a rule plus one quiet line, not a second toolbar: it
    // marks the edge of the popup without adding chrome.
    m_footerHint = UiHelpers::makeHint(
        tr("Click to paste · type to filter · 1–9 paste · Ctrl+C copy · ↑↓ move · Esc close"), card,
        /*richText=*/false);
    UiHelpers::styleFooterHint(m_footerHint, DesignTokens::SpaceXs);
    layout->addWidget(m_footerHint);

    m_autoHide = new QTimer(this);
    m_autoHide->setSingleShot(true);
    m_autoHide->setInterval(20000);
    connect(m_autoHide, &QTimer::timeout, this, &QuickPasteMenu::hide);

    connect(m_list, &QListWidget::itemActivated, this,
            [this](QListWidgetItem *item) { activateRow(m_list->row(item)); });
    connect(m_list, &QListWidget::itemClicked, this,
            [this](QListWidgetItem *item) { activateRow(m_list->row(item)); });
    connect(m_search, &QLineEdit::textChanged, this, [this] { refreshList(); });
    // ↑↓ in the search field move the selection; Enter pastes it; 1–9 paste
    // directly while the search is empty (or anytime with Ctrl+1..9 / on list).
    m_search->installEventFilter(this);
    m_list->installEventFilter(this);

    applyPanelFonts();
    refresh();
}

void QuickPasteMenu::setItemCount(int count)
{
    const int clamped = qBound(1, count, 9);
    if (clamped == m_itemCount)
        return;
    m_itemCount = clamped;
    if (isVisible())
        refresh();
}

void QuickPasteMenu::setTwoLine(bool twoLine)
{
    if (twoLine == m_twoLine)
        return;
    m_twoLine = twoLine;
    m_list->setUniformItemSizes(!twoLine); // two-line rows vary in height
    if (isVisible())
        refreshList();
    else
        adjustSize();
}

QString QuickPasteMenu::metaLine(const ClipboardRecord &record)
{
    QStringList parts;
    switch (record.type) {
    case ContentType::Image:
        parts << QuickPasteMenu::tr("image");
        break;
    case ContentType::RichText:
        parts << QuickPasteMenu::tr("rich text");
        break;
    case ContentType::Files:
        parts << QuickPasteMenu::tr("files");
        break;
    case ContentType::Text:
    default:
        parts << QuickPasteMenu::tr("text");
        break;
    }
    if (!record.sourceApp.isEmpty())
        parts << record.sourceApp;
    const qint64 secs = QDateTime::fromMSecsSinceEpoch(record.timestamp).secsTo(
        QDateTime::currentDateTime());
    if (secs < 50)
        parts << QuickPasteMenu::tr("just now");
    else if (secs < 90 * 60)
        parts << QuickPasteMenu::tr("%1 min ago").arg(qRound(secs / 60.0));
    else if (secs < 24 * 3600)
        parts << QuickPasteMenu::tr("%1 h ago").arg(qRound(secs / 3600.0));
    else
        parts << QuickPasteMenu::tr("%1 d ago").arg(qRound(secs / 86400.0));
    return parts.join(QStringLiteral(" · "));
}

QString QuickPasteMenu::screenNameFor(const QPoint &cursorPos)
{
    if (QScreen *screen = QGuiApplication::screenAt(cursorPos))
        return screen->name();
    if (QScreen *primary = QGuiApplication::primaryScreen())
        return primary->name();
    return QString();
}

void QuickPasteMenu::refresh()
{
    if (m_search)
        m_search->clear();
    refreshList();
}

void QuickPasteMenu::refreshList()
{
    if (!m_list || !m_storage)
        return;
    // R3: search-as-you-type over a bounded recent window. The popup only ever
    // shows m_itemCount rows; filtering 200 recents in memory keeps typing
    // instant even at 50k entries without a per-keystroke SQL query.
    const QString query = m_search ? m_search->text().trimmed() : QString();
    const SearchEngine::ParsedQuery parsed = SearchEngine::parseQuery(query);
    QVector<ClipboardRecord> recents = m_storage->fetchPage(FilterSpec{}, {}, 200);

    m_rows.clear();
    const QString needle = parsed.text.trimmed().toLower();
    const QString typeNeedle = parsed.filter.contentType >= 0
        ? QString::number(parsed.filter.contentType)
        : QString();
    for (const ClipboardRecord &record : recents) {
        if (!needle.isEmpty()
            && !record.preview.toLower().contains(needle)
            && !record.textData.toLower().contains(needle)
            && !record.sourceApp.toLower().contains(needle))
            continue;
        if (parsed.filter.contentType >= 0 && int(record.type) != parsed.filter.contentType)
            continue;
        if (!parsed.filter.sourceApp.isEmpty()
            && !record.sourceApp.contains(parsed.filter.sourceApp, Qt::CaseInsensitive))
            continue;
        if (!parsed.filter.tags.isEmpty())
            continue; // tags need a DB join; popup stays fast without them
        m_rows.append(record);
        if (m_rows.size() >= m_itemCount && needle.isEmpty() && typeNeedle.isEmpty()
            && parsed.filter.sourceApp.isEmpty())
            break;
        if (m_rows.size() >= m_itemCount * 4)
            break; // filtered: scan a wider window, still bounded
    }
    if (!needle.isEmpty() || !typeNeedle.isEmpty() || !parsed.filter.sourceApp.isEmpty()) {
        while (m_rows.size() > m_itemCount)
            m_rows.removeLast();
    }

    m_list->clear();
    const QFontMetrics metrics(m_list->font());
    for (int i = 0; i < m_rows.size(); ++i) {
        const ClipboardRecord &record = m_rows.at(i);
        auto *item = new QListWidgetItem(m_list);
        // The delegate paints the number and the tile, so the item text stays
        // the plain preview (accessible) instead of a "1  text" prefix.
        item->setIcon(QIcon::fromTheme(typeIconName(record.type)));
        const QString preview = record.preview.isEmpty() ? tr("—") : record.preview;
        QString title = preview;
        const QString meta = metaLine(record);
        if (m_twoLine) {
            title = metrics.elidedText(title, Qt::ElideRight, 420);
            item->setText(title + QLatin1Char('\n') + meta);
        } else {
            item->setText(metrics.elidedText(title, Qt::ElideRight, 460));
        }
        item->setData(Qt::AccessibleDescriptionRole, meta);
        item->setData(Qt::UserRole, record.id);
        // Tooltips auto-detect rich text: wrap explicitly so escaped metadata
        // renders as literal text, never as markup.
        item->setToolTip(QStringLiteral("<qt>%1</qt>").arg(meta.toHtmlEscaped()));
    }
    if (m_list->count() > 0)
        m_list->setCurrentRow(0);
    m_list->setVisible(!m_rows.isEmpty());
    if (m_emptyHint) {
        if (m_rows.isEmpty()) {
            const bool emptyHistory = query.isEmpty();
            const QString message = emptyHistory
                ? tr("No entries yet — copy something first.")
                : tr("No matching entries — try another word.");
            m_emptyHint->setText(message);
            m_emptyHint->setAccessibleName(emptyHistory ? tr("No clipboard entries")
                                                        : tr("No matching entries"));
            m_emptyHint->setAccessibleDescription(message);
            m_emptyHint->show();
        } else {
            m_emptyHint->hide();
        }
    }
    adjustSize();
}

void QuickPasteMenu::popupAtCursor()
{
    applyPanelFonts();
    refresh();
    // Size drives LayerShellQt's desiredSize — compute before attaching.
    adjustSize();

    const auto showAt = [this](const QPoint &cursorPos) {
        QScreen *screen = QGuiApplication::screenAt(cursorPos);
        if (!screen)
            screen = QGuiApplication::primaryScreen();

        // R3: per-screen placement memory — reuse the last position on this
        // screen when it still fits, otherwise anchor at the cursor.
        m_lastScreen = screenNameFor(cursorPos);
        m_lastCursor = cursorPos;
        QPoint pos = cursorPos + QPoint(12, 12);
        if (m_settings && !m_lastScreen.isEmpty()) {
            const QPoint remembered = m_settings->quickPastePos(m_lastScreen);
            if (!remembered.isNull() && remembered.x() >= 0 && screen
                && screen->availableGeometry().contains(
                       QRect(remembered, QSize(64, 64)), /*proper=*/true))
                pos = remembered;
        }
        if (screen) {
            // Cursor-anchored position, clamped inside the screen (multi-monitor safe).
            const QRect available = screen->availableGeometry();
            pos.setX(qMin(pos.x(), available.right() - width() - 8));
            pos.setY(qMin(pos.y(), available.bottom() - height() - 8));
            pos.setX(qMax(pos.x(), available.left() + 8));
            pos.setY(qMax(pos.y(), available.top() + 8));
        }

        const QSize desired = size();
        const bool useLayerShell = LayerShellHelper::isAvailable() && screen;

        if (useLayerShell) {
            // LayerShellQt requires a native QWindow before configuring.
            // windowHandle() is null until the widget has a native window;
            // WA_NativeWindow + winId() forces creation without yet showing.
            if (!windowHandle()) {
                setAttribute(Qt::WA_NativeWindow, true);
                // Ensure the window handle exists before configuring layer-shell.
                // winId() creates it; createWindowContainer is not needed.
                (void)winId();
            }
            if (QWindow *win = windowHandle()) {
                LayerShellHelper::configureForQuickPaste(win, screen, desired, pos);
                m_layerShellConfigured = true;
            } else {
                // Should not happen — fallback to cursor move.
                if (screen) move(pos);
                m_layerShellConfigured = false;
            }
        } else {
            // X11 / offscreen / no LayerShellQt — classic cursor popup.
            if (screen)
                move(pos);
            m_layerShellConfigured = false;
        }

        UiHelpers::fadeIn(this); // capped, skippable (Settings ▸ Appearance)
        show();
        raise();
        activateWindow();
        m_autoHide->start();
    };

    // Wayland hides the global pointer position from clients: QCursor::pos()
    // only knows where the pointer last touched OUR windows, so a hotkey
    // triggered over another app would anchor to a stale spot. Ask KWin for
    // the real position (X11 and non-KWin sessions fall back to QCursor).
    KWinCursorTracker::queryGlobal([this, showAt](const QPoint &pos) { showAt(pos); });
}

void QuickPasteMenu::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    applyPanelFonts();
    adjustSize();
    m_activated = false;
    // R3: focus starts in the search field so typing filters immediately.
    if (m_search) {
        m_search->setFocus();
        m_search->selectAll();
    } else {
        setFocus();
    }
}

void QuickPasteMenu::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    // Keep flag for diagnostics; LayerShellQt cleans its layer surface on hide.
    // Don't reset m_layerShellConfigured here — it reflects last popup mode.
    Q_UNUSED(event)
}

void QuickPasteMenu::applyPanelFonts()
{
    const QFont applicationFont = QApplication::font();
    if (m_search)
        m_search->setFont(DesignTokens::fontWithOffset(
            applicationFont, DesignTokens::QuickPasteTitleFontOffset));
    if (m_list)
        m_list->setFont(DesignTokens::fontWithOffset(
            applicationFont, DesignTokens::QuickPasteBodyFontOffset));
    if (m_emptyHint)
        m_emptyHint->setFont(DesignTokens::fontWithOffset(
            applicationFont, DesignTokens::QuickPasteBodyFontOffset));
    if (m_footerHint)
        m_footerHint->setFont(DesignTokens::fontWithOffset(
            applicationFont, DesignTokens::QuickPasteBodyFontOffset));
}

bool QuickPasteMenu::eventFilter(QObject *watched, QEvent *event)
{
    // R3: ↑↓ in the search field move the selection, Enter pastes it —
    // the list never takes focus away from typing.
    if ((watched == m_search || watched == m_list) && event->type() == QEvent::KeyPress) {
        auto *keyEvent = static_cast<QKeyEvent *>(event);
        const int key = keyEvent->key();
        if (key >= Qt::Key_1 && key <= Qt::Key_9) {
            const bool direct = keyEvent->modifiers() == Qt::ControlModifier
                || (keyEvent->modifiers() == Qt::NoModifier
                    && (watched == m_list || (m_search && m_search->text().isEmpty())));
            const int row = key - Qt::Key_1;
            if (direct && m_list && row < m_list->count()) {
                activateRow(row);
                return true;
            }
        }
    }
    if (watched == m_search && event->type() == QEvent::KeyPress) {
        auto *keyEvent = static_cast<QKeyEvent *>(event);
        switch (keyEvent->key()) {
        case Qt::Key_Up:
            moveSelection(-1);
            return true;
        case Qt::Key_Down:
            moveSelection(1);
            return true;
        // PageUp/PageDown jump to the first/last row — the palette pages
        // through long result sets, but quick paste never holds more than
        // nine rows, so the ends are the useful target.
        case Qt::Key_PageUp:
            if (m_list)
                m_list->setCurrentRow(0);
            return true;
        case Qt::Key_PageDown:
            if (m_list)
                m_list->setCurrentRow(m_list->count() - 1);
            return true;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            activateRow(m_list ? m_list->currentRow() : 0);
            return true;
        case Qt::Key_C:
            // Empty filter: Ctrl+C copies the highlighted entry. With a query
            // typed, the line edit keeps Ctrl+C for the selected search text.
            if (keyEvent->modifiers() == Qt::ControlModifier
                && m_search && m_search->text().isEmpty()
                && !m_search->hasSelectedText()) {
                copyRow(m_list ? m_list->currentRow() : 0);
                return true;
            }
            break;
        case Qt::Key_Escape:
            hide();
            return true;
        default:
            break;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void QuickPasteMenu::moveSelection(int delta)
{
    if (!m_list || m_list->count() == 0)
        return;
    const int next = qBound(0, m_list->currentRow() + delta, m_list->count() - 1);
    m_list->setCurrentRow(next);
}

void QuickPasteMenu::keyPressEvent(QKeyEvent *event)
{
    const int key = event->key();
    if (key == Qt::Key_Escape) {
        hide();
        return;
    }
    if (key == Qt::Key_Up) {
        moveSelection(-1);
        return;
    }
    if (key == Qt::Key_Down) {
        moveSelection(1);
        return;
    }
    if (key == Qt::Key_PageUp) {
        m_list->setCurrentRow(0);
        return;
    }
    if (key == Qt::Key_PageDown) {
        m_list->setCurrentRow(m_list->count() - 1);
        return;
    }
    if (key >= Qt::Key_1 && key <= Qt::Key_9) {
        // The same gating as the search-field filter: Ctrl+1..9 always pastes
        // the row; bare digits only while the filter is empty (otherwise they
        // belong to the typed query).
        const bool direct = event->modifiers() == Qt::ControlModifier
            || (event->modifiers() == Qt::NoModifier
                && (m_search && m_search->text().isEmpty()));
        const int row = key - Qt::Key_1;
        if (direct && row < m_list->count()) {
            activateRow(row);
            return;
        }
    }
    if (key == Qt::Key_C && event->modifiers() == Qt::ControlModifier
        && m_search && m_search->text().isEmpty() && !m_search->hasSelectedText()) {
        copyRow(m_list ? m_list->currentRow() : 0);
        return;
    }
    QWidget::keyPressEvent(event);
}

void QuickPasteMenu::focusOutEvent(QFocusEvent *event)
{
    QWidget::focusOutEvent(event);
    if (isVisible())
        hide(); // the user clicked somewhere else
}

void QuickPasteMenu::activateRow(int row)
{
    if (m_activated)
        return;
    QListWidgetItem *item = m_list->item(row);
    if (!item)
        return;
    m_activated = true;
    const qint64 id = item->data(Qt::UserRole).toLongLong();
    hide();
    if (id != 0)
        emit pasteRequested(id);
}

void QuickPasteMenu::copyRow(int row)
{
    if (m_activated)
        return;
    QListWidgetItem *item = m_list ? m_list->item(row) : nullptr;
    if (!item)
        return;
    m_activated = true;
    const qint64 id = item->data(Qt::UserRole).toLongLong();
    hide();
    if (id != 0)
        emit copyRequested(id);
}

void QuickPasteMenu::hide()
{
    // R3: remember where the popup was on this screen for next time.
    if (m_settings && !m_lastScreen.isEmpty() && !pos().isNull())
        m_settings->setQuickPastePos(m_lastScreen, pos());
    m_lastScreen.clear();
    m_autoHide->stop();
    QWidget::hide();
    emit hidden();
}
