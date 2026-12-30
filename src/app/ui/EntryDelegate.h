#pragma once

#include "DesignTokens.h"

#include <QFontMetrics>
#include <QHash>
#include <QStyledItemDelegate>

class BookmarkManager;
class SettingsManager;

// Paints one history row: type icon, preview line, meta line (relative time,
// source app, size), pin marker, sensitive-data shield and group color dots.
class EntryDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    // A group the entry belongs to: the color dot in the list, the name in the
    // badge tooltip.
    struct GroupBadge {
        QString name;
        QColor color;
    };

    explicit EntryDelegate(BookmarkManager *bookmarks, SettingsManager *settings,
                           QObject *parent = nullptr);

    // Vertical breathing room per row in pixels (list density).
    void setRowPadding(int padding) { m_rowPadding = padding; }
    // Row layout (SettingsManager::rowStyle): single line with the details
    // inline, the classic two-line row, or a two-line preview plus details.
    // The row height changes with it, so the view must re-layout afterwards.
    void setRowStyle(DesignTokens::RowStyle style) { m_rowStyle = style; }
    DesignTokens::RowStyle rowStyle() const { return m_rowStyle; }

    // Words/phrases from the active search, highlighted in the preview line.
    // Match checking runs per painted row, so the lowercased needles are
    // baked here instead of re-lowering every term on every paint.
    void setSearchTerms(const QStringList &terms)
    {
        m_searchTerms = terms;
        m_searchLowerTerms.clear();
        m_searchLowerTerms.reserve(terms.size());
        for (const QString &term : terms)
            m_searchLowerTerms.append(term.toLower());
    }
    // Row extras (R2, all default off): 1-based entry index prefix, use-count
    // badge in the meta line, sticky day-header rows handled by the view.
    void setShowEntryIndex(bool show) { m_showEntryIndex = show; }
    void setShowUseCountBadge(bool show) { m_showUseCountBadge = show; }
    bool showEntryIndex() const { return m_showEntryIndex; }
    bool showUseCountBadge() const { return m_showUseCountBadge; }
    void setShowSourceApp(bool show) { m_showSourceApp = show; }
    void setShowPayloadSize(bool show) { m_showPayloadSize = show; }
    bool showSourceApp() const { return m_showSourceApp; }
    bool showPayloadSize() const { return m_showPayloadSize; }
    // Compact one-line header text for group-by-day mode ("Monday, Sep 20").
    static QString dayHeaderText(qint64 timestampMs);

    // Row height for a given density and row layout; shared with the settings
    // preview and the metrics test so the sample cannot drift from the list.
    static QSize rowSizeHint(const QFontMetrics &metrics, int rowPadding,
                             DesignTokens::RowStyle style, int width);

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option,
                   const QModelIndex &index) const override;
    // Tooltips for the painted badges (pin, sensitive shield, group dots).
    bool helpEvent(QHelpEvent *event, QAbstractItemView *view,
                   const QStyleOptionViewItem &option, const QModelIndex &index) override;

public slots:
    void clearGroupCache();

private:
    // Timestamp style / clock format, cached from SettingsManager.
    void refreshTimeFormats();
    void refreshGroupMetadata() const;

    QVector<GroupBadge> groupBadges(qint64 entryId) const;
    // Draws one text line, marking every search-term match with the palette's
    // highlight color. Falls back to a plain draw when nothing matches.
    void drawHighlightedText(QPainter *painter, const QRect &rect, const QString &text,
                             const QPalette &palette, const QColor &textColor,
                             bool selected) const;
    // One preview line: elided to its rect, with the search matches marked.
    void drawPreviewLine(QPainter *painter, const QRect &rect, const QString &text,
                         const QPalette &palette, const QColor &textColor, bool selected) const;

    BookmarkManager *m_bookmarks = nullptr;
    SettingsManager *m_settings = nullptr;
    mutable QHash<qint64, GroupBadge> m_groupMetadata;
    mutable bool m_groupMetadataDirty = true;
    mutable QHash<qint64, QVector<GroupBadge>> m_groupCache; // per visible entry
    QStringList m_searchTerms;
    QStringList m_searchLowerTerms;
    QString m_dateTimeFormat = QStringLiteral("yyyy-MM-dd HH:mm");
    bool m_showEntryIndex = false;
    bool m_showUseCountBadge = false;
    bool m_showSourceApp = true;
    bool m_showPayloadSize = true;
    int m_rowPadding = 8;
    DesignTokens::RowStyle m_rowStyle = DesignTokens::RowStyle::Double;
    bool m_absoluteTimestamps = false;
    bool m_ampmClock = false;
};
