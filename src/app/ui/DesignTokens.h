#pragma once

#include "TextAppearance.h"

#include <QColor>
#include <QFontMetrics>
#include <QPalette>
#include <QPoint>
#include <QSize>
#include <QString>

// One place for the pixel values and the palette-derived colors the UI paints
// with, so a tuning pass touches this header instead of every widget.
//
// Pure values and color math (QtGui only), which keeps the metrics and the
// contrast rules unit-testable without a window: the numbers stay literals in
// the widgets' call sites, only their home changes.
namespace DesignTokens {

// Spacing scale. Small steps stay on a fixed 4 px grid; the roomier chrome
// values (window margins, section gaps, control heights) follow the interface
// density setting through the accessors declared below.
inline constexpr int SpaceXs = 4;
inline constexpr int SpaceS = 8;
inline constexpr int SpaceM = 12;
inline constexpr int SpaceL = 16;

// --- tunable chrome ------------------------------------------------------------
// Two appearance settings move the chrome at runtime: the corner radius (px)
// and the interface density. Both are set only by the shared appearance apply
// path (ApplicationContext → ThemeManager), and read through the accessors
// below, so every window paints from the same values. UiHelpers::restyleAll()
// regenerates the stylesheets and margins that were built from them.

enum class Density { Compact, Comfortable, Spacious };

// "compact" | "comfortable" | "spacious" (the stored setting); anything else
// is Comfortable.
Density densityFromString(const QString &density);
void setDensity(Density density);
Density density();

// Base radius in px (SettingsManager::cornerRadius, 0..12). The smaller steps
// are derived so a single knob keeps the hierarchy: S < M <= L, XL = L (no
// surface grows into a pill).
void setCornerRadius(int px);
int cornerRadius();
int radiusS();
int radiusM();
int radiusL();
int radiusXl();
int searchRadius();

// Outer margin of the main window shell and the gap between its sections.
int shellMargin();
int shellSectionGap();
// Outer margin of a dialog's top layout and the gap between its sections.
int windowMargin();
int sectionSpacing();
// Margin of a scrollable settings page and the gap between its groups.
int pageMargin();
int pageSpacing();
// Padding inside a framed card / empty-state panel.
int cardPadding();
// Header controls: the search field and the command bar share one rhythm.
int searchFieldHeight();
int commandBarHeight();
int sidebarRowHeight();

// Quiet-chrome rhythm: the command bar and search row breathe on the same 4 px
// grid, and the header field is a touch taller than a plain control so search
// reads as the primary action rather than one more button. The concrete
// heights are density-dependent: searchFieldHeight() / commandBarHeight().

// The quick-paste panel keeps its hit targets readable while trimming the
// card's outer whitespace and using compact, font-aware result rows.
inline constexpr int QuickPasteOuterMargin = SpaceXs;
inline constexpr int QuickPasteCardPaddingH = SpaceS;
inline constexpr int QuickPasteCardPaddingV = SpaceXs;
inline constexpr int QuickPasteSpacing = SpaceXs;
inline constexpr int QuickPasteRowPaddingV = SpaceXs;
inline constexpr int QuickPasteSearchHeight = 36;

// Vertical pad on list, tree and sidebar items. 6 px keeps a 32 px row
// without jumping to the next 4 px step, which would grow every nav row.
inline constexpr int ItemPaddingV = 6;
// Horizontal pad on framed command-bar pills.
inline constexpr int PillPaddingH = 10;

// Type scale as point offsets from the application font, so the "Text size"
// accessibility setting moves every level with the UI instead of pinning px.
inline constexpr int TypeDisplayOffset = 4;
inline constexpr int TypeTitleOffset = 1;
inline constexpr int TypeBodyOffset = 0;
inline constexpr int TypeCaptionOffset = -1;
inline constexpr int TypeMicroOffset = -2;
inline constexpr int QuickPasteBodyFontOffset = TypeBodyOffset + 1;
inline constexpr int QuickPasteTitleFontOffset = TypeTitleOffset + 1;

inline QFont fontWithOffset(const QFont &base, int offset)
{
    return TextAppearance::withFontPointDelta(base, offset);
}

inline QFont displayFont(const QFont &base) { return fontWithOffset(base, TypeDisplayOffset); }
inline QFont titleFont(const QFont &base) { return fontWithOffset(base, TypeTitleOffset); }
inline QFont bodyFont(const QFont &base) { return fontWithOffset(base, TypeBodyOffset); }
inline QFont captionFont(const QFont &base) { return fontWithOffset(base, TypeCaptionOffset); }
inline QFont microFont(const QFont &base) { return fontWithOffset(base, TypeMicroOffset); }

inline QFont semibold(const QFont &font, int offset = 0)
{
    QFont result = fontWithOffset(font, offset);
    result.setWeight(QFont::DemiBold);
    return result;
}

// Hairline separators: the Mid role at a partial alpha reads as a rule on any
// scheme without introducing a second color. One rule across chrome and cards.
inline QColor dividerColor(const QPalette &palette)
{
    QColor color = palette.color(QPalette::Mid);
    color.setAlpha(120);
    return color;
}

// A quiet tint behind non-selected surfaces (chips, empty panels). Always
// translucent so the base color stays visible and contrast is untouched.
inline QColor tintFill(const QPalette &palette)
{
    QColor color = palette.color(QPalette::Highlight);
    color.setAlpha(24);
    return color;
}

// Focus ring width (drawn with the Highlight color).
// Keyboard focus ring width (drawn with the Highlight color).
inline constexpr int FocusRingWidth = 2;

// Single-line rows: the largest share (percent) of the text width the inline
// details line may take, so the preview stays the primary text of the row.
inline constexpr int InlineMetaMaxShare = 40;

// History-row accents: the tile behind the type icon and the bar on the
// selected row. The tile is larger than the icon so the glyph sits in a
// calm rounded surface; the bar is narrower than the smallest spacing step.
inline constexpr int IconTileSize = 30;
inline constexpr int RowAccentWidth = 3;
// Hairline between list rows (alpha of the Mid role).
inline constexpr int HeaderRuleAlpha = 28;

// Icon sizes.
inline constexpr int IconS = 16;
inline constexpr int IconM = 20;
inline constexpr int IconL = 28;
inline constexpr int IconXl = 32;
inline constexpr int IconRow = 20;

// Minimum widths and text measure that were previously literals at call sites.
inline constexpr int PreviewMinWidth = 260;
inline constexpr int AppFilterWideMinWidth = 140;
inline constexpr int EmptyStateMaxTextWidth = 420;

// Minimum interactive target (touch/mouse). Compact keeps 32 px, the WCAG
// "pointer target spacing" floor (2.5.8) stays at 24 px, and the full
// touch-friendly target is 44 px.
inline constexpr int TouchTargetCompact = 32;
inline constexpr int TouchTargetMin = 24;
inline constexpr int TouchTargetFull = 44;

// Elevation: shadow blur/offset per card level (popups, drawers, toasts).
inline constexpr int ElevationFlat = 0;
inline constexpr int ElevationCardBlur = 24;
inline constexpr int ElevationCardOffsetY = 4;
inline constexpr int ElevationPopupBlur = 32;
inline constexpr int ElevationPopupOffsetY = 8;
inline constexpr int ShadowAlpha = 140;

// Alpha (0-255) of the fills derived from the palette's selection color.
inline constexpr int SearchHighlightAlpha = 80; // search match on an idle row
inline constexpr int SearchHighlightSelectedAlpha = 120; // ... on the selected row
inline constexpr int HoverAlpha = 40; // mouse-over wash on a row
inline constexpr int DropTargetAlpha = 90; // row under a drag cursor
inline constexpr int TimelineIdleAlpha = 60; // day with no entries
inline constexpr int TimelineBarAlpha = 180; // day with entries

// Animation length. Motion is capped and skippable (Settings ▸ Appearance ▸
// "Reduce motion"). The popup fade is the default; drawer/chip/toast use
// their own shorter values below — no per-widget durations elsewhere.
inline constexpr int MotionDurationMs = 120;
inline constexpr int MotionDrawerMs = 80;
inline constexpr int MotionChipMs = 80;
inline constexpr int MotionToastMs = 120;

// List density (SettingsManager::listDensity()) → row padding.
inline constexpr int RowPaddingCompact = 4;
inline constexpr int RowPaddingComfortable = 8;
inline constexpr int RowPaddingSpacious = 12;

inline int rowPaddingForDensity(const QString &density)
{
    if (density == QLatin1String("compact"))
        return RowPaddingCompact;
    if (density == QLatin1String("spacious"))
        return RowPaddingSpacious;
    return RowPaddingComfortable;
}

inline QString rowPaddingForDensityInverse(int padding)
{
    if (padding <= RowPaddingCompact)
        return QStringLiteral("compact");
    if (padding >= RowPaddingSpacious)
        return QStringLiteral("spacious");
    return QStringLiteral("comfortable");
}

// Minimum row height per density: breathing room must never shrink the hit
// target below the touch floor (U5).
inline int rowMinHeightForDensity(const QString &density)
{
    if (density == QLatin1String("spacious"))
        return 48;
    if (density == QLatin1String("compact"))
        return TouchTargetCompact;
    return 40;
}

// The same floor keyed by the row padding the delegate already holds, so the
// delegate can apply it without knowing the density string.
inline int rowMinHeightForPadding(int padding)
{
    return rowMinHeightForDensity(rowPaddingForDensityInverse(padding));
}

// Responsive breakpoints (U1): window width decides the shell mode.
inline constexpr int BreakpointNarrow = 720;
inline constexpr int BreakpointWide = 1100;
inline constexpr int TimelineCollapseWidth = 560;
inline constexpr int SettingsSidebarCollapseWidth = 640;

// Settings dialog (U14): under this width the icon sidebar becomes a top
// strip, mirroring shellModeForWidth above.
inline bool settingsNarrowLayoutForWidth(int width)
{
    return width < SettingsSidebarCollapseWidth;
}

// Snippet editor (G6): under this width the list/editor splitter stacks
// vertically, so neither pane is squeezed to an unusable width.
inline bool snippetStackedLayoutForWidth(int width)
{
    return width < BreakpointNarrow;
}
enum class ShellMode { Narrow, Medium, Wide };

inline ShellMode shellModeForWidth(int width)
{
    if (width < BreakpointNarrow)
        return ShellMode::Narrow;
    if (width < BreakpointWide)
        return ShellMode::Medium;
    return ShellMode::Wide;
}

// Filter-chip metrics (U6): horizontal pill with a close affordance. The chip
// row height lands on the compact touch target (24 + 2*4 = 32).
inline constexpr int ChipPaddingH = 8;
inline constexpr int ChipPaddingV = 4;
inline constexpr int ChipCloseSize = 24;
inline constexpr int ChipSpacing = 6;

// Toast metrics (U11): bottom-anchored, auto-dismissed, undo-capable.
inline constexpr int ToastDurationMs = 5000;
inline constexpr int ToastMaxWidth = 480;
inline constexpr int ToastMargin = 16;

// Skeleton shimmer base (U11): translucent wash over Base, static when
// "Reduce motion" is on.
inline constexpr int SkeletonAlpha = 60;

// Preview drawer fraction of the window width (U1, Medium mode).
inline constexpr qreal DrawerWidthFraction = 0.45;

// Medium preview drawer height: a drawer that always took 45% of a short
// window left the list one row tall, so the height gets its own fraction and
// a ceiling. The width fraction stays for the floating group drawer.
inline constexpr qreal PreviewDrawerHeightFraction = 0.38;
inline constexpr int PreviewDrawerMaxHeight = 420;

// Groups overlay drawer (U10): the floating dock off Wide. It keeps the same
// width fraction as the preview drawer but is clamped so the tree stays
// readable on a phone-width window and never covers the whole list.
inline constexpr int GroupDrawerMinWidth = 240;
inline constexpr int GroupDrawerMaxWidth = 420;
inline constexpr int GroupDrawerGutter = 24; // list strip left visible

inline int groupDrawerWidth(int parentWidth)
{
    if (parentWidth <= 0)
        return GroupDrawerMinWidth;
    const int ceiling = qMin(GroupDrawerMaxWidth, parentWidth - GroupDrawerGutter);
    return qBound(GroupDrawerMinWidth, int(parentWidth * DrawerWidthFraction),
                  qMax(GroupDrawerMinWidth, ceiling));
}

// History row layout (SettingsManager::rowStyle): how many lines the preview
// takes and where the details line goes. Double is the classic row.
enum class RowStyle { Single, Double, Extended };

// "single" | "double" | "extended" (the stored setting); anything else is Double.
inline RowStyle rowStyleFromString(const QString &style)
{
    if (style == QLatin1String("single"))
        return RowStyle::Single;
    if (style == QLatin1String("extended"))
        return RowStyle::Extended;
    return RowStyle::Double;
}

// Geometry of one history row: shared by the delegate that paints it, the
// settings preview that imitates it and the tests that pin it.
struct RowMetrics {
    int padding = RowPaddingComfortable; // vertical breathing room (density)
    int margin = SpaceM; // horizontal inset of the row content
    int iconSize = IconRow; // content-type glyph inside the fixed icon tile
    int tileSize = IconTileSize; // tile remains wider than its glyph
    int badgeSize = IconS; // pin / sensitive badge
    int badgeSpacing = SpaceXs; // separation between adjacent right-hand badges
    int dotDiameter = 8; // group color dot
    int dotSpacing = SpaceXs; // gap between two dots
    RowStyle style = RowStyle::Double;
    int minHeight = 0; // density touch floor (0 = none)

    int previewLines() const { return style == RowStyle::Extended ? 2 : 1; }
    bool inlineMeta() const { return style == RowStyle::Single; }

    // Group dots and badges are spaced, never overlapped.
    int dotAdvance() const { return dotDiameter + dotSpacing; }
    int badgeAdvance() const { return badgeSize + badgeSpacing; }

    // Left edge of the text block for a row starting at rowLeft.
    int contentLeft(int rowLeft) const { return rowLeft + margin + tileSize + margin; }

    QSize sizeHint(const QFontMetrics &metrics, int width) const
    {
        return QSize(width, sizeHintHeight(metrics.height()));
    }

    // One line for the preview (two when extended), one for the details line
    // unless it shares the preview line, plus the row padding around them.
    int sizeHintHeight(int lineHeight) const
    {
        const int lines = previewLines() + (inlineMeta() ? 0 : 1);
        const int gaps = (lines - 1) * SpaceXs;
        return qMax(lineHeight * lines + 2 * padding + gaps, minHeight);
    }
};

inline RowMetrics rowMetrics(int rowPadding, RowStyle style = RowStyle::Double, int minHeight = 0)
{
    RowMetrics metrics;
    metrics.padding = rowPadding;
    metrics.style = style;
    metrics.minHeight = minHeight;
    return metrics;
}

// Row height with the density touch floor applied (U5): the delegate formula
// above, never below the per-density minimum.
inline int rowHeightForDensity(const QFontMetrics &metrics, const QString &density)
{
    const RowMetrics row = rowMetrics(rowPaddingForDensity(density));
    return qMax(row.sizeHintHeight(metrics.height()), rowMinHeightForDensity(density));
}

// Focus-ring color: the Highlight role, held to the text contrast floor on
// the surface it rings.
inline QColor focusRingColor(const QPalette &palette)
{
    return palette.color(QPalette::Highlight);
}

// Skeleton base color: the Base surface lifted toward the text color, kept
// translucent so rows show through while loading.
inline QColor skeletonBase(const QPalette &palette)
{
    QColor color = palette.color(QPalette::Base);
    color.setAlpha(SkeletonAlpha);
    return color;
}

// Item views keep the option palette on the Active group even when the view is
// not active. The style still paints the Inactive highlight in that state, so
// selected-row colors have to follow State_Active rather than the palette group.
inline QPalette::ColorGroup rowColorGroup(bool enabled, bool active)
{
    if (!enabled)
        return QPalette::Disabled;
    return active ? QPalette::Active : QPalette::Inactive;
}

// Group row count pill (U10): the hover wash keeps the fill quiet on every
// scheme, and the number keeps the text contrast floor on idle and selected
// rows while preserving the scheme's colors whenever they already pass.
inline QColor groupCountFill(const QPalette &palette)
{
    QColor color = palette.color(QPalette::Highlight);
    color.setAlpha(HoverAlpha);
    return color;
}

inline QColor groupCountSurface(const QColor &base, const QColor &fill)
{
    const qreal alpha = fill.alphaF();
    QColor surface;
    surface.setRgbF(fill.redF() * alpha + base.redF() * (1.0 - alpha),
                    fill.greenF() * alpha + base.greenF() * (1.0 - alpha),
                    fill.blueF() * alpha + base.blueF() * (1.0 - alpha));
    return surface;
}

inline QColor groupCountTextColor(const QPalette &palette, bool selected, bool active = true)
{
    if (selected) {
        const QPalette::ColorGroup group = rowColorGroup(true, active);
        return TextAppearance::ensureContrast(
            palette.color(group, QPalette::HighlightedText), palette.color(group, QPalette::Highlight),
            TextAppearance::kTextContrastRatio);
    }

    const QColor fill = groupCountFill(palette);
    QColor text = palette.color(QPalette::Text);
    // The pill overlays Base/AlternateBase with a translucent highlight; hold
    // the text floor against the colors the painter actually composites.
    for (int pass = 0; pass < 2; ++pass) {
        text = TextAppearance::ensureContrast(
            text, groupCountSurface(palette.color(QPalette::Base), fill),
            TextAppearance::kTextContrastRatio);
        text = TextAppearance::ensureContrast(
            text, groupCountSurface(palette.color(QPalette::AlternateBase), fill),
            TextAppearance::kTextContrastRatio);
    }
    return text;
}

// Toast surface: Window color with the card elevation; text uses normal roles.
inline QColor toastBorder(const QPalette &palette)
{
    return palette.color(QPalette::Mid);
}

// Icon tile behind a row's type icon: a quiet raised surface derived from the
// palette, so the icon reads as one unit with the row on every scheme.
inline QColor iconTileFill(const QPalette &palette, bool selected)
{
    if (selected) {
        QColor color = palette.color(QPalette::HighlightedText);
        color.setAlpha(70);
        return color;
    }
    QColor color = palette.color(QPalette::Highlight);
    color.setAlpha(HoverAlpha);
    return color;
}

// Selected-row accent bar: drawn on the highlight fill, so it uses the
// highlighted-text color held to the text contrast floor against that fill
// (the same derivation as selected row text).
inline QColor rowAccent(const QPalette &palette, bool active = true)
{
    const QPalette::ColorGroup group = rowColorGroup(true, active);
    return TextAppearance::ensureContrast(
        palette.color(group, QPalette::HighlightedText), palette.color(group, QPalette::Highlight),
        TextAppearance::kTextContrastRatio);
}

// Timeline strip height follows the UI font (U5) instead of a fixed 48 px.
inline int timelineHeightForFont(const QFontMetrics &metrics)
{
    return qMax(44, qRound(metrics.height() * 2.6));
}

// Dashboard chart floors: the activity chart needs room for the value labels
// over its tallest bar; the type/size charts are shorter two-axis summaries.
// Both stay above the compact touch target so the focusable chart is tappable.
inline constexpr int DashboardActivityMinHeight = 120;
inline constexpr int DashboardChartMinHeight = 110;

// --- row colors --------------------------------------------------------------

inline QColor previewTextColor(const QPalette &palette, bool selected, bool enabled,
                               bool active = true)
{
    const QPalette::ColorGroup group = rowColorGroup(enabled, active);
    const QColor color = palette.color(group, selected ? QPalette::HighlightedText : QPalette::Text);
    if (!selected || !enabled)
        return color;
    return TextAppearance::ensureContrast(color, palette.color(group, QPalette::Highlight),
                                          TextAppearance::kTextContrastRatio);
}

inline QColor metaTextColor(const QPalette &palette, bool selected, bool enabled,
                            bool active = true)
{
    if (selected)
        return previewTextColor(palette, true, enabled, active);
    if (!enabled)
        // Disabled stays exactly as dim as the scheme drew it: dimmed is the point.
        return palette.color(QPalette::Disabled, QPalette::Mid);
    // Secondary line: the subdued role, pushed to the dim-text floor on both
    // row surfaces (Base and AlternateBase). Read from the palette, not from a
    // stylesheet, so the user's text-color override still reaches it.
    const QColor mid = palette.color(QPalette::Mid);
    return TextAppearance::ensureContrast(
        TextAppearance::ensureContrast(mid, palette.color(QPalette::Base),
                                       TextAppearance::kDimTextContrastRatio),
        palette.color(QPalette::AlternateBase), TextAppearance::kDimTextContrastRatio);
}

inline QColor searchHighlightFill(const QPalette &palette, bool selected)
{
    QColor fill = palette.color(QPalette::Highlight);
    fill.setAlpha(selected ? SearchHighlightSelectedAlpha : SearchHighlightAlpha);
    return fill;
}

inline QColor hoverBackground(const QPalette &palette)
{
    QColor color = palette.color(QPalette::Highlight);
    color.setAlpha(HoverAlpha);
    return color;
}

// --- timeline ----------------------------------------------------------------

struct TimelineBarState {
    int count = 0;
    bool today = false;
    bool hovered = false;
    bool selected = false; // the day the list is currently filtered by
    qreal hoverStrength = 1.0; // 0..1 while the hover transition runs
};

inline QColor timelineBarColor(const QPalette &palette, const TimelineBarState &state)
{
    QColor color = palette.color(QPalette::Highlight);
    int alpha = state.count == 0 ? TimelineIdleAlpha : TimelineBarAlpha;
    if (state.today || state.selected)
        alpha = 255;
    color.setAlpha(alpha);
    if (state.hovered)
        color = color.lighter(100 + qRound(30.0 * qBound(0.0, state.hoverStrength, 1.0)));
    return color;
}

inline QColor timelineCaptionColor(const QPalette &palette, bool selected)
{
    if (selected)
        return palette.color(QPalette::Text);
    // Day captions sit on Window (timeline strip) and Base (dashboard panel):
    // hold the subdued role to the dim floor on both surfaces.
    const QColor mid = palette.color(QPalette::Mid);
    return TextAppearance::ensureContrast(
        TextAppearance::ensureContrast(mid, palette.color(QPalette::Window),
                                       TextAppearance::kDimTextContrastRatio),
        palette.color(QPalette::Base), TextAppearance::kDimTextContrastRatio);
}

// Geometry of the 14-day histogram: shared by paintEvent and barIndexAt, so the
// bar a click lands on is always the bar that was drawn there.
struct TimelineGeometry {
    int left = 0; // x of the first bar
    int barWidth = 0;
    int stride = 0; // bar + gap
    int top = 0;
    int barHeight = 0;
    int captionHeight = 0;
};

inline constexpr int TimelineBarGap = SpaceXs;
inline constexpr int TimelineSideMargin = SpaceM;
inline constexpr int TimelineMinBarWidth = 4;

inline TimelineGeometry timelineGeometry(const QSize &size, int barCount, int captionHeight)
{
    TimelineGeometry geometry;
    geometry.captionHeight = captionHeight;
    if (barCount <= 0)
        return geometry;
    geometry.barWidth = qMax(TimelineMinBarWidth,
                             (size.width() - 2 * TimelineSideMargin
                              - (barCount - 1) * TimelineBarGap)
                                 / barCount);
    geometry.stride = geometry.barWidth + TimelineBarGap;
    const int total = barCount * geometry.barWidth + (barCount - 1) * TimelineBarGap;
    geometry.left = (size.width() - total) / 2;
    geometry.top = SpaceM;
    geometry.barHeight = size.height() - geometry.top - captionHeight - SpaceXs;
    return geometry;
}

inline int timelineBarAt(const QSize &size, int barCount, const QPoint &pos)
{
    // Hit-testing only needs the horizontal layout, so the caption strip can be
    // left out of the calculation.
    const TimelineGeometry geometry = timelineGeometry(size, barCount, 0);
    if (barCount <= 0 || geometry.stride <= 0 || pos.x() < geometry.left)
        return -1; // left of the first bar (integer division would round it up to 0)
    const int index = (pos.x() - geometry.left) / geometry.stride;
    return (index < 0 || index >= barCount) ? -1 : index;
}

} // namespace DesignTokens
