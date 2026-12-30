#include "ThemeManager.h"

#include "ColorSchemeIndex.h"
#include "ThemeFileAccess.h"
#include "ui/UiHelpers.h"

#include <KColorScheme>
#include <KSharedConfig>

#include <QApplication>
#include <QFileInfo>
#include <QFont>
#include <QPalette>
#include <QStyle>
#include <QWidget>

namespace {
// The platform's UI font, captured before any delta is applied, so repeated
// applies cannot compound into ever-larger text.
QFont baseApplicationFont()
{
    static const QFont base = QApplication::font();
    return base;
}

QPalette schemePalette(const QString &themeId)
{
    const QString schemePath = ColorSchemeIndex::filePath(themeId);
    if (schemePath.isEmpty()) {
        // Unknown id, or "system" while no scheme is configured: hand the
        // palette back to the style rather than keeping a stale custom one.
        return QApplication::style()->standardPalette();
    }

    // Verified single-open parse (security hardening — theme TOCTOU): the
    // checks in ColorSchemeIndex::filePath() and the parse below used to
    // resolve the path twice; now KColorScheme reads exactly the bytes that
    // passed the fd + fstat + canonical-prefix verification. A file that
    // fails verification restores the style's palette.
    const ThemeFileAccess::VerifiedConfig config =
        ThemeFileAccess::openVerifiedConfig(schemePath, QFileInfo(schemePath).absolutePath());
    if (!config)
        return QApplication::style()->standardPalette();

    // KColorScheme is the reader the KDE platform theme itself uses: it takes
    // the [Colors:Window|View|Button|Selection|Tooltip] groups from the scheme
    // file and derives the remaining shade roles, yielding a complete QPalette.
    // KSharedConfig only parses the file, so the theme asset is never rewritten.
    return KColorScheme::createApplicationPalette(config.config);
}
} // namespace

void ThemeManager::apply(const QString &themeId, const TextAppearance::Overrides &overrides)
{
    // The scheme's palette is only a starting point: TextAppearance replaces the
    // text roles with readable ones (and the user's colors, when set).
    const QPalette palette = TextAppearance::applyOverrides(schemePalette(themeId), overrides);
    QApplication::setPalette(palette);

    // Existing children can retain a palette copied from the system before
    // this theme was applied, even when their top-level parent is updated.
    // Apply the active scheme to every live widget so embedded previews,
    // Quick Paste controls and popup menus all repaint from the same palette.
    const QWidgetList widgets = QApplication::allWidgets();
    for (QWidget *widget : widgets)
        widget->setPalette(palette);

    // Qt stylesheets resolve `palette(role)` colors when they are first
    // polished and retain those values after a widget palette change, and the
    // token-derived values in them (radii, density margins) are baked in as
    // text. Regenerate every registered sheet and margin after the new palette
    // reaches the widgets, so custom surfaces — popups created before the theme
    // switch included — repaint in the active scheme at the current tokens.
    UiHelpers::restyleAll();

    const QFont font =
        TextAppearance::withFontPointDelta(baseApplicationFont(), overrides.fontPointDelta);
    if (font != QApplication::font())
        QApplication::setFont(font);
}
