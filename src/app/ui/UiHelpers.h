#pragma once

#include "DesignTokens.h"

#include <QColor>
#include <QObject>
#include <QString>

#include <functional>

class QFrame;
class QGraphicsDropShadowEffect;
class QLayout;
class QLineEdit;
class QLabel;
class QListView;
class QListWidget;
class QToolButton;
class QAbstractScrollArea;
class QBoxLayout;
class QDialog;
class QDialogButtonBox;
class QTableWidget;
class QTreeView;
class QWidget;

// Small shared building blocks for the widgets: one look for the muted hint
// labels, one human-readable size, one search-field style, the rich-text colors
// and the capped motion. Everything here is palette- and font-relative, so a
// theme switch or the "Text size" setting moves it along with the rest.
namespace UiHelpers {

// Re-runs every token-derived stylesheet and layout margin the helpers below
// registered. The appearance apply path calls it after the corner radius or the
// interface density changed, so every open window follows the new values at
// once instead of keeping the ones it was built with.
void restyleAll();

// Muted small print (hint under a control, status line, timestamp). With
// richText the argument is HTML, otherwise it is plain text — use plain for
// anything that may contain user or error text.
QLabel *makeHint(const QString &text, QWidget *parent, bool richText = true);

// Muted small print in a bordered box (platform diagnostics, test results).
QLabel *makeStatusPanel(const QString &text, QWidget *parent);

// One human-readable byte size ("512 B", "1.5 kB", "2.0 MB"). Empty for 0.
QString humanSize(qint64 bytes);

// One quiet surface for panels inside the window: Base fill, a hairline
// divider and the shared radius, with no shadow (elevation is reserved for
// popovers, where it actually lifts above the window).
// radiusPx < 0 (the default) follows the corner-radius setting; an explicit
// value is a fixed design decision for that one surface.
QFrame *makeSurface(QWidget *parent, int radiusPx = -1);

// Command-bar button: flat, fixed-height, icon+text (or icon only per the
// toolbar setting). The native style supplies hover/press feedback.
void styleCommandButton(QToolButton *button, bool iconOnly);

// Command-bar button for the main-window actions: the metrics above with the
// flat native look of stylePillButton, keeping the responsive icon-only mode.
void styleCommandPillButton(QToolButton *button, bool iconOnly);

// Flat tool button (Filters, saved searches, command bar): auto-raise, no
// stylesheet, so the platform style — Breeze on Plasma — paints the hover
// tint, the checked fill and the focus ring itself. square sizes it to the
// command-bar height as an icon-only button.
void stylePillButton(QToolButton *button, bool square);

// Preview header / transform / image bars: Base fill and one bottom hairline.
// The widget needs an object name so the sheet cannot leak onto children.
void styleHairlineBar(QWidget *bar);

// Popup footer line (quick-paste, command palette): one top hairline and a
// token pad, so the hint reads as the card edge rather than a second toolbar.
void styleFooterHint(QLabel *label, int paddingTop);

// Groups tree: the same quiet list language as styleItemList, on QTreeView.
void styleQuietTree(QTreeView *tree);

// A title label one point above the UI font, semibold — for empty states and
// dialog section headings that need one clear level of emphasis.
QLabel *makeTitleLabel(const QString &text, QWidget *parent);

// U13: the preview image footer line for OCR state. Pure (tesseract
// availability is passed in) so the unavailable/missing cases stay testable
// offscreen without depending on the machine's PATH.
QString ocrMetaSuffix(bool hasBlob, const QString &ocrText, bool tesseractAvailable);

// Trailing room and a common height, so the main window's search box and the
// palette's input read as the same control.
void styleSearchField(QLineEdit *field);

// Colors for inline rich text, where QPalette roles cannot be used. All are
// checked against the window color at the same contrast floor as ordinary text.
QString positiveStyle(); // accent (highlight), for success markers
QString warningStyle(); // warning/error marker
QColor mutedColor(); // the subdued role, for borders and secondary lines

// One card frame for popups (palette + palette-dialog border, rounded,
// shadowed) — the same panel the settings sidebar and quick-paste use.
QFrame *makeCard(QWidget *parent);
QFrame *makePopupPanel(QWidget *parent);
QGraphicsDropShadowEffect *cardShadow(QObject *parent, bool elevated);

// Shared framed-surface stylesheet for QFrame cards and popup panels, using
// palette roles and the current RadiusL token.
QString cardStyle();
QString cardStyle(int radiusPx);

// Uniform page chrome: page margins and one gap between the groups.
void applyPageMargins(::QLayout *layout);
void setPageSpacing(::QLayout *layout);

// A layout's outer margin / spacing taken from a token accessor and registered
// for restyleAll(), so the interface density reaches every window that is
// already open. Use these for a window's or a card's outer chrome; inner
// paddings on the fixed 4 px grid can keep plain setContentsMargins().
using TokenAccessor = int (*)();
void setOuterMargins(::QLayout *layout, TokenAccessor margin);
void setTokenSpacing(::QLayout *layout, TokenAccessor spacing);

// One sidebar/item list style (settings sidebar, quick-paste rows, palette
// rows): transparent rows, rounded selection, same padding as the tokens.
void styleItemList(QListWidget *list);
void styleItemList(QListView *list);

// Settings navigation: the same quiet list, with a roomier row height and a
// wider gutter so the icon and label read as one unit.
void styleSidebar(QListWidget *sidebar);

// U14 responsive sidebar (Settings dialog): Wide keeps the vertical icon
// sidebar of sidebarWideWidth px; Narrow turns it into a horizontal top strip
// (single row, scrolls when the pages overflow) above the page stack.
// Idempotent: call from resizeEvent, the strip ends stable either way.
void applySidebarMode(QListWidget *sidebar, QBoxLayout *content, bool narrow,
                      int sidebarWideWidth);

// U14 settings search: harvest the visible texts of one settings page
// (labels, buttons, group titles, placeholders, tooltips — HTML stripped) so
// filtering needs no hand-kept keyword table and follows translations.
QStringList collectSettingTexts(const QWidget *page);
// Every whitespace-separated query token must occur somewhere in texts
// (case-insensitive); an empty query matches everything (show all).
bool settingQueryMatches(const QStringList &texts, const QString &query);
// First page index whose texts match, or -1 (empty query: -1, no filtering).
int firstSettingMatchRow(const QList<QStringList> &pages, const QString &query);

// One active-filter chip (U6): horizontal pill with label + close button. The
// close callback fires on click, and on Enter/Space while the chip has
// keyboard focus (one action for mouse and keyboard; the × stays NoFocus so
// each chip is one Tab stop). The chip carries an accessible name.
// Palette- and font-relative, no fixed point size.
QWidget *makeChip(const QString &label, const QString &accessibleName, QWidget *parent,
                  const std::function<void()> &onClose);

// One empty/error state (U13): icon + title + one optional action button, used
// everywhere a view can be empty instead of bare text.
QWidget *makeEmptyState(const QString &iconName, const QString &title, const QString &subtitle,
                        QWidget *parent, const QString &actionText = {},
                        const std::function<void()> &onAction = {});

// One non-modal bottom toast (U11): message + optional action (Undo/copy).
// Auto-dismisses after ToastDurationMs; accessible via a live region.
QWidget *makeToast(const QString &message, QWidget *parent, const QString &actionText = {},
                   const std::function<void()> &onAction = {});

// Minimum interactive height for a widget under a density (U5): never below
// the touch floor so compact rows stay tappable.
void ensureTouchTarget(QWidget *widget, const QString &density);

// Shared dialog polish (main-window pass extended to the dialogs): one outer
// margin and section gap on the dialog's top layout, and the compact touch
// floor on every button in a button box. Behaviour, order and signals stay
// with the caller; these only set geometry.
void styleDialog(QDialog *dialog);
void styleDialogButtons(QDialogButtonBox *buttons);

// One 32 px floor for the controls that sit in dialog rows (combos, spins,
// edits, dates and plain buttons). Keeps the row the same height as the
// main-window header controls.
void ensureControlHeight(QWidget *widget);

// Visible keyboard focus for a control that Qt paints no ring on. The ring
// uses the Highlight role at the token width; a theme switch repaints it
// because the stylesheet reads the palette.
void styleFocusRing(QWidget *widget);

// A keycap chip for showing a fixed shortcut inline in prose: monospace on a
// quiet palette surface, shared padding and radius, text selectable.
void styleKeycap(QLabel *label);

// One keyboard hint for a status bar: keycap ("Ctrl+K") + short label
// ("Commands"). Accessible as one "Ctrl+K: Commands" entry so screen readers
// hear the pair, not two unrelated labels.
QWidget *makeKeyHint(const QString &keys, const QString &label, QWidget *parent);

// One reference-table style (shortcut cheatsheet): alternating row surfaces
// from the palette, no grid lines, token padding, so section titles and
// shortcut rows scan as one sheet on every scheme.
void styleReferenceTable(QTableWidget *table);

// R6 screencast auto-blur: the payload hides while the screen is shared (any
// entry) or, as before, for sensitive entries behind the privacy-blur
// setting. Pure so the truth table stays pinned offscreen.
bool shouldBlurPreview(bool valid, bool privacyBlur, bool sensitive, bool sharingActive);

// Touch scrolling (§7 tail): kinetic swipe on an item-view viewport for
// touchscreens (TouchGesture only — mouse drags keep their DnD meaning).
// Null-safe; harmless without touch hardware.
void enableTouchScroll(QAbstractScrollArea *view);

// Pseudo-long translation probe (§7 tail): German-length expansion of a UI
// string for offscreen layout checks (vowel doubling, ~+30%, bracketed so
// truncation is visible). Test utility; never shown to users.
QString pseudoLong(const QString &text);

// One placeholder row (U11): translucent rounded rect with a pulse shimmer
// when motion is enabled, static when Reduce motion is on. Used for skeleton
// rows in the list and shimmer overlays in the preview while content loads.
QWidget *makeSkeleton(QWidget *parent = nullptr);

// --- motion ------------------------------------------------------------------

// Settings ▸ Appearance ▸ "Reduce motion". Set by ApplicationContext; the
// animations below are skipped while it is on.
bool reduceMotion();
void setReduceMotion(bool reduce);

// Window opacity (Settings ▸ Appearance ▸ "Window opacity", 60..100 %). Set by
// ApplicationContext; applyWindowOpacity() is what every top-level window gets
// when it is shown, and the popup fades below end at it instead of at 1.0.
void setWindowOpacityPercent(int percent);
int windowOpacityPercent();
// No-op for anything but a top-level window.
void applyWindowOpacity(QWidget *window);

// 120 ms fade-in for a popup. Call right before show(): the opacity is dropped
// while the window is still hidden, so nothing flashes at full strength. The
// fade ends at the configured window opacity; while it runs the window carries
// the dynamic property "egoFading" so a show-time opacity apply leaves it be.
void fadeIn(QWidget *window);

// Single entry point for widget motion (U12): popup fade, drawer slide,
// chip fade+scale, toast rise. Honors the Reduce motion switch; durations come
// from DesignTokens, so no caller passes its own. Slide/scale end back on the
// layout geometry, so rows and docks are stable afterwards.
enum class MotionKind { Fade, Chip, SlideUp, SlideSide };
void animate(QWidget *widget, MotionKind kind = MotionKind::Fade);

} // namespace UiHelpers
