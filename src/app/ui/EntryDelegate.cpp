#include "EntryDelegate.h"

#include "BookmarkManager.h"
#include "ClipboardListModel.h"
#include "DesignTokens.h"
#include "UiHelpers.h"
#include "../SettingsManager.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QDateTime>
#include <QGuiApplication>
#include <QHelpEvent>
#include <QIcon>
#include <QLocale>
#include <QPainter>
#include <QPen>
#include <QStyle>
#include <QTextLayout>
#include <QTextOption>
#include <QToolTip>

#include <algorithm>

namespace {

QString typeIconName(int typeRole)
{
    switch (static_cast<ContentType>(typeRole)) {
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

// Same baked "date time" format for the absolute style and for relative
// entries older than 7 days, so paint() never rebuilds it per row.
QString relativeTime(qint64 timestampMs, const QString &dateTimeFormat, bool absolute)
{
    if (absolute)
        return QDateTime::fromMSecsSinceEpoch(timestampMs).toString(dateTimeFormat);
    const qint64 seconds = (QDateTime::currentMSecsSinceEpoch() - timestampMs) / 1000;
    if (seconds < 0)
        return EntryDelegate::tr("in the future");
    if (seconds < 50)
        return EntryDelegate::tr("just now");
    if (seconds < 90 * 60)
        return EntryDelegate::tr("%1 min ago").arg((seconds + 30) / 60);
    if (seconds < 24 * 3600)
        return EntryDelegate::tr("%1 h ago").arg((seconds + 1800) / 3600);
    if (seconds < 7 * 24 * 3600)
        return EntryDelegate::tr("%1 d ago").arg((seconds + 43200) / 86400);
    return QDateTime::fromMSecsSinceEpoch(timestampMs).toString(dateTimeFormat);
}

// The preview text broken into at most maxLines word-wrapped lines that fit
// width. A single line is elided; when several are allowed, the last kept line
// carries the ellipsis instead so the reader sees that the text continues.
QStringList layoutPreview(const QFont &font, const QString &text, int width, int maxLines)
{
    const QFontMetrics metrics(font);
    if (width <= 0 || text.isEmpty())
        return {QString()};
    if (maxLines <= 1)
        return {metrics.elidedText(text, Qt::ElideRight, width)};

    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    QTextLayout layout(text, font);
    layout.setTextOption(option);
    layout.beginLayout();
    QVector<QTextLine> lines;
    forever {
        QTextLine line = layout.createLine();
        if (!line.isValid())
            break;
        line.setLineWidth(width);
        lines.append(line);
        if (lines.size() > maxLines)
            break; // one line past the limit is enough to know it overflows
    }
    layout.endLayout();

    QStringList result;
    const int kept = qMin(lines.size(), maxLines);
    for (int i = 0; i < kept; ++i) {
        const QTextLine &line = lines.at(i);
        QString piece = text.mid(line.textStart(), line.textLength());
        if (i == kept - 1 && lines.size() > maxLines) {
            // Elide from the start of the last kept line to the end of the text
            // so the ellipsis stands for everything that no longer fits.
            piece = metrics.elidedText(text.mid(line.textStart()), Qt::ElideRight, width);
        }
        result.append(piece);
    }
    return result;
}

// One painted marker on the right-hand side of a row. The rect is shared by
// paint() and helpEvent(), so a tooltip always lands on the badge it explains.
struct Badge {
    QRect rect;
    QString tooltip;
    QIcon icon; // pin / sensitive shield; null for a group color dot
    QColor dot; // group color; invalid for icons
};

QVector<Badge> badgesFor(const QRect &row, const DesignTokens::RowMetrics &metrics, bool pinned,
                         bool sensitive, const QVector<EntryDelegate::GroupBadge> &groups,
                         bool includeTooltips)
{
    QVector<Badge> badges;
    badges.reserve(int(pinned) + int(sensitive) + qMin(groups.size(), 4));
    int rightEdge = row.left() + row.width() - metrics.margin;
    const int badgeTop = row.top() + (row.height() - metrics.badgeSize) / 2;
    if (pinned) {
        rightEdge -= metrics.badgeAdvance();
        badges.append({QRect(rightEdge, badgeTop, metrics.badgeSize, metrics.badgeSize),
                       includeTooltips ? EntryDelegate::tr("Pinned") : QString(),
                       QIcon::fromTheme(QStringLiteral("bookmarks")), {}});
    }
    if (sensitive) {
        rightEdge -= metrics.badgeAdvance();
        badges.append({QRect(rightEdge, badgeTop, metrics.badgeSize, metrics.badgeSize),
                       includeTooltips ? EntryDelegate::tr("Flagged as sensitive") : QString(),
                       QIcon::fromTheme(QStringLiteral("security-low")), {}});
    }
    for (int i = 0; i < qMin(groups.size(), 4); ++i) {
        // Dots are spaced, never overlapped (DesignTokens::dotAdvance).
        rightEdge -= metrics.dotAdvance();
        const int dotTop = row.top() + (row.height() - metrics.dotDiameter) / 2;
        badges.append({QRect(rightEdge, dotTop, metrics.dotDiameter, metrics.dotDiameter),
                       !includeTooltips || groups.at(i).name.isEmpty()
                           ? QString()
                           : EntryDelegate::tr("Group: %1").arg(groups.at(i).name),
                       {},
                       groups.at(i).color});
    }
    return badges;
}

// How far the text may run before it would touch the badge strip.
int badgesLeftEdge(const QRect &row, const QVector<Badge> &badges,
                   const DesignTokens::RowMetrics &metrics)
{
    int edge = row.right() - metrics.margin;
    for (const Badge &badge : badges)
        edge = qMin(edge, badge.rect.left() - metrics.margin);
    return edge;
}

} // namespace

EntryDelegate::EntryDelegate(BookmarkManager *bookmarks, SettingsManager *settings,
                             QObject *parent)
    : QStyledItemDelegate(parent)
    , m_bookmarks(bookmarks)
    , m_settings(settings)
{
    refreshTimeFormats();
    refreshGroupMetadata();
    if (bookmarks) {
        connect(bookmarks, &BookmarkManager::groupsChanged, this, [this] {
            m_groupMetadataDirty = true;
            clearGroupCache();
        });
    }
    if (settings)
        connect(settings, &SettingsManager::changed, this,
                &EntryDelegate::refreshTimeFormats);
}

void EntryDelegate::refreshTimeFormats()
{
    // Cached once per settings change instead of per painted row.
    m_absoluteTimestamps = m_settings && m_settings->timestampStyle() == QLatin1String("absolute");
    m_ampmClock = m_settings && !m_settings->clock24h();
    const QString timeFormat = m_ampmClock ? QStringLiteral("h:mm AP") : QStringLiteral("HH:mm");
    m_dateTimeFormat = QStringLiteral("yyyy-MM-dd ") + timeFormat;
    m_showEntryIndex = m_settings && m_settings->showEntryIndex();
    m_showUseCountBadge = m_settings && m_settings->showUseCountBadge();
    m_showSourceApp = !m_settings || m_settings->showSourceApp();
    m_showPayloadSize = !m_settings || m_settings->showPayloadSize();
    m_groupCache.clear();
}

QString EntryDelegate::dayHeaderText(qint64 timestampMs)
{
    const QDate date = QDateTime::fromMSecsSinceEpoch(timestampMs).date();
    const QDate today = QDate::currentDate();
    if (date == today)
        return tr("Today");
    if (date == today.addDays(-1))
        return tr("Yesterday");
    return QLocale::system().toString(date, QLocale::LongFormat);
}

void EntryDelegate::clearGroupCache()
{
    m_groupCache.clear();
}

void EntryDelegate::refreshGroupMetadata() const
{
    m_groupMetadata.clear();
    if (!m_bookmarks) {
        m_groupMetadataDirty = false;
        return;
    }
    const QVector<BookmarkGroup> groups = m_bookmarks->groups();
    m_groupMetadata.reserve(groups.size());
    for (const BookmarkGroup &group : groups) {
        if (!group.color.isEmpty())
            m_groupMetadata.insert(group.id, {group.name, QColor(group.color)});
    }
    m_groupMetadataDirty = false;
}

QVector<EntryDelegate::GroupBadge> EntryDelegate::groupBadges(qint64 entryId) const
{
    if (m_groupMetadataDirty)
        refreshGroupMetadata();
    const auto cached = m_groupCache.constFind(entryId);
    if (cached != m_groupCache.constEnd())
        return cached.value();
    QVector<GroupBadge> badges;
    if (m_bookmarks) {
        const QList<qint64> groupIds = m_bookmarks->groupIdsForEntry(entryId);
        for (const qint64 groupId : groupIds) {
            const auto group = m_groupMetadata.constFind(groupId);
            if (group != m_groupMetadata.cend())
                badges.append(group.value());
        }
    }
    m_groupCache.insert(entryId, badges);
    return badges;
}

void EntryDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                          const QModelIndex &index) const
{
    QStyleOptionViewItem opt = option;
    initStyleOption(&opt, index);
    // Let the style draw selection/hover/focus background only.
    opt.text.clear();
    opt.icon = QIcon();
    QStyle *style = opt.widget ? opt.widget->style() : QApplication::style();
    style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);

    const bool selected = option.state & QStyle::State_Selected;
    const bool enabled = option.state & QStyle::State_Enabled;
    const bool active = option.state & QStyle::State_Active;
    const bool hovered = option.state & QStyle::State_MouseOver;

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    // The style paints selection and focus; a palette-derived wash is added on
    // hover so a row answers the pointer before it is clicked.
    if (hovered && !selected && enabled)
        painter->fillRect(option.rect, DesignTokens::hoverBackground(option.palette));

    // Selected row: a slim accent bar on the left edge marks the current
    // entry without relying on the selection fill alone.
    if (selected && enabled) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(DesignTokens::rowAccent(option.palette, active));
        painter->drawRoundedRect(QRect(option.rect.left(), option.rect.top() + DesignTokens::SpaceS,
                                       DesignTokens::RowAccentWidth,
                                       option.rect.height() - 2 * DesignTokens::SpaceS),
                                 DesignTokens::radiusS(), DesignTokens::radiusS());
    }

    DesignTokens::RowMetrics metrics = DesignTokens::rowMetrics(m_rowPadding, m_rowStyle);
    const int left = option.rect.left();
    const int top = option.rect.top();
    // A single-line or compact row is shorter than the default tile; the tile
    // (and its glyph) shrink with it instead of spilling into the next row.
    metrics.tileSize = qMin(metrics.tileSize, option.rect.height() - 2 * DesignTokens::SpaceXs);
    metrics.iconSize = qMin(metrics.iconSize, metrics.tileSize - 2 * DesignTokens::SpaceXs);

    // Type icon, in a quiet tile so the glyph reads as one unit with the row.
    const QIcon icon =
        QIcon::fromTheme(typeIconName(index.data(ClipboardListModel::TypeRole).toInt()));
    const QRect tile(left + metrics.margin,
                     top + (option.rect.height() - metrics.tileSize) / 2,
                     metrics.tileSize, metrics.tileSize);
    painter->setPen(Qt::NoPen);
    painter->setBrush(DesignTokens::iconTileFill(option.palette, selected));
    painter->drawRoundedRect(tile, DesignTokens::radiusL(), DesignTokens::radiusL());
    icon.paint(painter,
               QRect(tile.center().x() - metrics.iconSize / 2,
                     tile.center().y() - metrics.iconSize / 2, metrics.iconSize, metrics.iconSize),
               Qt::AlignCenter, enabled ? QIcon::Normal : QIcon::Disabled);

    // A hairline between rows keeps the ledger scannable without borders
    // around every row; selected rows are one surface and carry none.
    if (!selected && enabled) {
        QColor line = option.palette.color(QPalette::Mid);
        line.setAlpha(DesignTokens::HeaderRuleAlpha);
        painter->setPen(QPen(line, 1));
        painter->drawLine(QPoint(left + metrics.margin, top + option.rect.height() - 1),
                         QPoint(left + option.rect.width() - metrics.margin,
                                top + option.rect.height() - 1));
    }

    // Right-hand badges.
    const QVector<GroupBadge> groups =
        groupBadges(index.data(ClipboardListModel::IdRole).toLongLong());
    const bool pinned = index.data(ClipboardListModel::PinnedRole).toBool();
    const bool sensitive = index.data(ClipboardListModel::SensitiveRole).toBool();
    const QVector<Badge> badges = badgesFor(option.rect, metrics, pinned, sensitive, groups,
                                            false);
    for (const Badge &badge : badges) {
        if (badge.dot.isValid()) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(badge.dot);
            painter->drawEllipse(badge.rect);
        } else {
            badge.icon.paint(painter, badge.rect, Qt::AlignCenter,
                             enabled ? QIcon::Normal : QIcon::Disabled);
        }
    }

    // Text block.
    const int textLeft = metrics.contentLeft(left);
    const int textRight = badgesLeftEdge(option.rect, badges, metrics);
    const int textWidth = qMax(0, textRight - textLeft);
    const QFont originalFont = painter->font();
    // One clear level: the preview is semibold, the metadata line sits one
    // point down so the hierarchy reads without changing the row height.
    QFont previewFont = DesignTokens::semibold(originalFont);
    QString previewSource = index.data().toString();
    // R2 row extra: 1-based entry index prefix ("12 · text…").
    if (m_showEntryIndex)
        previewSource = tr("%1 · %2").arg(index.row() + 1).arg(previewSource);

    const QFont metaFont = DesignTokens::captionFont(originalFont);
    const QFontMetrics metaMetrics(metaFont);
    QStringList metaParts;
    metaParts << relativeTime(index.data(ClipboardListModel::TimestampRole).toLongLong(),
                               m_dateTimeFormat, m_absoluteTimestamps);
    const QString app = index.data(ClipboardListModel::SourceAppRole).toString();
    if (m_showSourceApp && !app.isEmpty())
        metaParts << app;
    const qint64 sizeBytes = index.data(ClipboardListModel::SizeRole).toLongLong();
    const QString sizeText = UiHelpers::humanSize(sizeBytes);
    if (m_showPayloadSize && !sizeText.isEmpty())
        metaParts << sizeText;
    // use_count counts re-copies/pastes after the initial capture, so the
    // badge shows the stored value rather than fudging it by one.
    const int useCount = index.data(ClipboardListModel::UseCountRole).toInt();
    if (useCount > 0)
        metaParts << tr("used %1×").arg(useCount);
    // R2 row extra: explicit use-count badge even at zero ("0 pastes").
    if (m_showUseCountBadge && useCount == 0)
        metaParts << tr("0 pastes");
    const QString meta = metaParts.join(QStringLiteral(" · "));
    const QColor metaColor = DesignTokens::metaTextColor(option.palette, selected, enabled, active);
    const QColor previewColor =
        DesignTokens::previewTextColor(option.palette, selected, enabled, active);

    if (metrics.inlineMeta()) {
        // Single line: the details sit right-aligned on the preview line, and
        // never take more than a share of the row so the preview stays primary.
        const QString inlineMeta = metaMetrics.elidedText(
            meta, Qt::ElideRight, qMax(0, textWidth * DesignTokens::InlineMetaMaxShare / 100));
        const int metaWidth = metaMetrics.horizontalAdvance(inlineMeta);
        const int metaGap = metaWidth > 0 ? DesignTokens::SpaceS : 0;
        const int previewWidth = qMax(0, textWidth - metaWidth - metaGap);
        const QFontMetrics previewMetrics(previewFont);
        const QRect lineRect(textLeft, top + (option.rect.height() - previewMetrics.height()) / 2,
                             previewWidth, previewMetrics.height());
        drawPreviewLine(painter, lineRect, previewSource, option.palette, previewColor, selected);
        if (metaWidth > 0) {
            painter->setFont(metaFont);
            painter->setPen(metaColor);
            painter->drawText(QRect(textRight - metaWidth, lineRect.top(), metaWidth,
                                    lineRect.height()),
                              Qt::AlignVCenter | Qt::AlignRight, inlineMeta);
        }
        painter->restore();
        return;
    }

    painter->setFont(previewFont);
    const int lineHeight = painter->fontMetrics().height();
    // Preview: one elided line, or a word-wrapped pair in the extended row.
    const QStringList previewLines = layoutPreview(
        previewFont, previewSource, textWidth, metrics.previewLines());
    // The block (preview lines + details) is centered in the row, so an
    // extended row whose preview fits on one line has no gap above the
    // details; rows keep one height because the view sizes them uniformly.
    const int blockHeight =
        previewLines.size() * (lineHeight + DesignTokens::SpaceXs) + metaMetrics.height();
    int blockTop = top + (option.rect.height() - blockHeight) / 2;
    blockTop = qMax(blockTop, top + metrics.padding);
    for (int i = 0; i < previewLines.size(); ++i) {
        const QRect lineRect(textLeft, blockTop + i * (lineHeight + DesignTokens::SpaceXs),
                             textWidth, lineHeight);
        drawPreviewLine(painter, lineRect, previewLines.at(i), option.palette, previewColor,
                        selected);
    }
    painter->setFont(metaFont);
    painter->setPen(metaColor);
    const QRect metaRect(textLeft, blockTop + previewLines.size() * (lineHeight + DesignTokens::SpaceXs),
                         textWidth, metaMetrics.height());
    painter->drawText(metaRect, Qt::AlignVCenter | Qt::AlignLeft,
                      metaMetrics.elidedText(meta, Qt::ElideRight, textWidth));

    painter->restore();
}

QSize EntryDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &) const
{
    return rowSizeHint(QFontMetrics(option.font), m_rowPadding, m_rowStyle, option.rect.width());
}

QSize EntryDelegate::rowSizeHint(const QFontMetrics &metrics, int rowPadding,
                                 DesignTokens::RowStyle style, int width)
{
    const DesignTokens::RowMetrics row =
        DesignTokens::rowMetrics(rowPadding, style, DesignTokens::rowMinHeightForPadding(rowPadding));
    return row.sizeHint(metrics, width);
}

bool EntryDelegate::helpEvent(QHelpEvent *event, QAbstractItemView *view,
                              const QStyleOptionViewItem &option, const QModelIndex &index)
{
    if (!event || !view || !index.isValid() || event->type() != QEvent::ToolTip)
        return QStyledItemDelegate::helpEvent(event, view, option, index);

    const DesignTokens::RowMetrics metrics = DesignTokens::rowMetrics(m_rowPadding);
    const QVector<Badge> badges =
        badgesFor(option.rect, metrics, index.data(ClipboardListModel::PinnedRole).toBool(),
                  index.data(ClipboardListModel::SensitiveRole).toBool(),
                  groupBadges(index.data(ClipboardListModel::IdRole).toLongLong()), true);
    const QPoint pos = event->pos();
    for (const Badge &badge : badges) {
        if (badge.tooltip.isEmpty() || !badge.rect.contains(pos))
            continue;
        QToolTip::showText(event->globalPos(), badge.tooltip, view, badge.rect);
        return true;
    }
    return QStyledItemDelegate::helpEvent(event, view, option, index);
}

void EntryDelegate::drawPreviewLine(QPainter *painter, const QRect &rect, const QString &text,
                                   const QPalette &palette, const QColor &textColor,
                                   bool selected) const
{
    if (m_searchTerms.isEmpty()) {
        painter->setPen(textColor);
        painter->drawText(rect, Qt::AlignVCenter | Qt::AlignLeft, text);
        return;
    }
    drawHighlightedText(painter, rect, text, palette, textColor, selected);
}

void EntryDelegate::drawHighlightedText(QPainter *painter, const QRect &rect, const QString &text,
                                        const QPalette &palette, const QColor &textColor,
                                        bool selected) const
{
    // Collect case-insensitive match ranges for every search term; the
    // lowercased needles are cached at setSearchTerms(), not rebuilt per row.
    const QString lower = text.toLower();
    QVector<QPair<int, int>> ranges;
    for (const QString &needle : m_searchLowerTerms) {
        if (needle.isEmpty())
            continue;
        int from = 0;
        while (ranges.size() < 64) {
            const int at = lower.indexOf(needle, from);
            if (at < 0)
                break;
            ranges.append({at, at + needle.size()});
            from = at + needle.size();
        }
    }
    if (ranges.isEmpty()) {
        painter->setPen(textColor);
        painter->drawText(rect, Qt::AlignVCenter | Qt::AlignLeft, text);
        return;
    }
    std::sort(ranges.begin(), ranges.end());
    QVector<QPair<int, int>> merged;
    for (const auto &range : ranges) {
        if (!merged.isEmpty() && range.first <= merged.last().second)
            merged.last().second = qMax(merged.last().second, range.second);
        else
            merged.append(range);
    }

    const QFontMetrics metrics = painter->fontMetrics();
    const QColor fill = DesignTokens::searchHighlightFill(palette, selected);
    const int baseline = rect.top() + (rect.height() + metrics.ascent() - metrics.descent()) / 2;

    int x = rect.left();
    int position = 0;
    const auto drawRun = [&](int from, int to, bool highlight) {
        if (to <= from)
            return;
        const QString piece = text.mid(from, to - from);
        const int width = metrics.horizontalAdvance(piece);
        if (highlight)
            painter->fillRect(QRect(x, baseline - metrics.ascent(), width, metrics.height()), fill);
        painter->setPen(textColor);
        painter->drawText(x, baseline, piece);
        x += width;
    };
    for (const auto &range : merged) {
        drawRun(position, range.first, false);
        drawRun(range.first, range.second, true);
        position = range.second;
    }
    drawRun(position, text.size(), false);
}
