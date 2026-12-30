# Visual Consistency and Theme Integrity (P9-22)

Status: source-grounded inventory, shared-helper consolidation, and automated
offscreen coverage. Plasma Wayland light/dark/high-contrast eye review remains
an open manual row in `docs/release-checklist.md`.

The 2026-12-14–17 UI passes already landed `DesignTokens`, tiles, accents,
dialog polish and command-bar pills (the 2026-12-30 KDE-native overhaul replaced the
stylesheet pills with flat auto-raise tool buttons painted by the widget style, and made the
radius and density values runtime tokens restyled by `UiHelpers::restyleAll()`). This item records the remaining component
and state map, folds leftover duplicate chrome into `UiHelpers`, and keeps
every painted color on `QPalette` / `TextAppearance`. It does not introduce a
new visual language.

Offscreen Qt tests verify contrast floors on every installed KDE scheme, a
synthetic high-contrast palette, shared hairline/footer/tree styles, and
fallback when a stored theme or icon-theme id is missing. They do not
substitute for a compositor-backed Plasma Wayland visual review.

## Shared apply path

Appearance changes (startup, `SettingsManager::changed`, Plasma
`SystemThemeWatcher`) go through `ApplicationContext::applyAppearance`, the single
entry path: it sets the corner-radius and density tokens, then installs the
palette, font and icon theme, and `ThemeManager::apply` ends with
`UiHelpers::restyleAll()` so every token-derived sheet and margin is regenerated.
That path memoizes unchanged color/icon/text/radius/density tuples and
force-reapplies when the scheme files change behind the process.
`ThemeManager::apply` builds the palette from an installed `*.colors` file (or
the style palette when the id resolves to nothing), runs `TextAppearance`, and
repaints live widgets. `IconThemeManager::apply` resolves icons through
`QIcon::fromTheme`. Invalid stored ids collapse to `"system"` in
`SettingsManager`. A missing icon theme falls back to the Plasma default.

No color scheme or icon is bundled. Scheme files are read-only.

## Component and state matrix

| Surface | Idle / empty | Hover / focus | Selected / checked | Disabled / error | Shared chrome | Automated coverage | Open manual checks |
|---|---|---|---|---|---|---|---|
| **History list** (`MainWindow`, `EntryDelegate`) | Base/AlternateBase rows, type-icon tile, meta line | Hover wash from Highlight at `HoverAlpha`; search-match fill | Highlight fill, `HighlightedText`, left accent bar | Disabled text uses the scheme's Disabled group | `DesignTokens` row metrics, tile, accent | `tst_uidesign` (`delegateTextRolesKeepTheirContrastFloor`, `rowTileAndAccentFollowTheTokens`, `hoverWashIsDerivedFromTheSelectionColor`) | Wayland light/dark/high-contrast row paint |
| **Search and chips** | Search field Base + Mid hairline; chips Base + Mid | Search focus uses Highlight border; chip focus ring | Chip close is one Tab stop | Empty query shows all rows | `styleSearchField`, `makeChip` | `tst_uidesign` (`searchFieldMeetsTheTouchFloor`, `filterChipExposesAccessibleButtonAndPressAction`) | Wayland chip wrap at 125%/150% |
| **Preview** (`PreviewPane`) | Empty state; text/HTML/image/files pages | Header actions; blur overlay focus ring | Pin/wrap/formatted checked | Missing payload stays textual; transform errors use `warningStyle` | `styleHairlineBar` on header, transform and image bars | `tst_preview` (`previewBarsShareTheHairlineStyle`, `previewButtonsReachTouchFloor`, `activeThemeReachesExistingPreviewPane`) | Wayland image/OCR footer and blur reveal |
| **Quick Paste** | Empty vs no-match hints | Row hover in the delegate | Same tile + accent as the history list | Single-activation guard | `styleFooterHint`, `styleItemList` | `tst_quickpaste` (`rowsCarryIconTileAndAccent`) | Wayland 125%/150% |
| **Command palette** | Mode/count hint | Arrow selection from the search field | Same tile + accent | Empty results keep the footer hint | `styleFooterHint`, `styleItemList` | `tst_paletteui` (`historyRowsPaintTileAndAccent`) | Wayland completion hint contrast |
| **Timeline** | Idle bars at `TimelineIdleAlpha` | Hover lightens the bar | Today/selected bars full Highlight | Zero-count days stay visible | `timelineBarColor`, caption contrast path | `tst_uidesign` (`timelineCaptionFollowsTheSameFloors`) | High-contrast focus ring |
| **Groups** (`GroupsDock`) | Empty-state card | Toolbar hover Highlight wash | Tree selection Highlight / HighlightedText; count pill | Edit/Delete disable with no current group | `styleQuietTree`; title/toolbar padding from tokens | `tst_uidesign` (`groupsTreeAndDashboardCardUseSharedSurfaces`, `groupCountColorsMeetContrastFloors`) | Narrow drawer count pills |
| **Settings** | Group titles on Window, no filled cards | Live Appearance preview | Sidebar selected row | Warning labels use `warningStyle` | `styleSidebar`, `reflowPage`, `makeSurface` | `tst_uidesign` (`settingsPagesFitWithoutHorizontalScroll`, `appearancePreviewPaintsLiveTileAccentAndRows`) | Wayland 125%/150% |
| **Dashboard** | Empty-state card | Focusable chart bars | N/A (read-only) | Sensitive entries as counts only | Top-apps card is `makeSurface` | `tst_dashboard` (`contrastHoldsOverInstalledSchemes`); `tst_uidesign` (`groupsTreeAndDashboardCardUseSharedSurfaces`) | Wayland chart contrast |
| **Dialogs / tour / cheatsheet** | Shared dialog margins and 32 px buttons | Focus rings from Highlight | Table/list selection Highlight | Transform/snippet errors use `warningStyle` | `styleDialog`, `styleReferenceTable`, `makeHint` | `tst_uidesign` (`dialogHelpersApplySharedSpacingAndHeights`); `tst_cheatsheet`; `tst_tour` | Wayland modal chrome |

## Drift closed in this pass

- Preview header, transform and image bars now share `UiHelpers::styleHairlineBar`.
- Quick Paste and command-palette footers share `UiHelpers::styleFooterHint`.
- The groups tree uses `UiHelpers::styleQuietTree`.
- The dashboard top-apps card uses `UiHelpers::makeSurface`.
- Remaining stylesheet padding literals resolve through `DesignTokens` (`ItemPaddingV`, `PillPaddingH`, spacing steps). `scripts/check-designtokens.sh` now rejects hardcoded stylesheet padding.

## Contrast and fallback

- Body text holds ≥ 4.5:1; dim text and comments hold ≥ 3:1 (`TextAppearance`).
- `tst_uidesign::lightDarkAndHighContrastPalettesKeepContrastFloors` walks every installed scheme, requires at least one light and one dark Base, and checks a synthetic black/white/yellow palette.
- `tst_ui::themePaletteSwitchesAndRestores` restores the style palette for an unknown color-scheme id.
- `tst_ui::missingIconThemeFallsBackToPlasmaDefault` installs the Plasma fallback when the stored icon theme is missing.

## Nested Wayland review (2026-12-29)

KWin 6.8.4 nested Wayland `--virtual --no-lockscreen`, 1280×800, isolated
`XDG_CONFIG_HOME` / `XDG_DATA_HOME`, synthetic clipboard strings only:

- **Light** (`Theme=light` → BreezeLight): history shell, empty preview, command
  pills, timeline and three synthetic rows stayed readable; type-icon tiles and
  the quiet chrome matched the light scheme.
- **Dark** (`Theme=dark` → BreezeDark): same shell with dark Base/Window; the
  selected row used the scheme Highlight and kept readable title/meta text.
- **High contrast**: no high-contrast `*.colors` file is installed on this host,
  so a temporary `HighContrastTest` scheme (black/white/yellow) was placed in
  the isolated data dir. History and quick-paste rendered white-on-black with
  yellow search focus, Today bar and selected-row fill.

Quick-paste opened through the Control D-Bus method on all three themes. The
footer hint wraps onto two lines; `tst_quickpaste::footerHintWrapsInsideTheCard`
pins that wrap. Nested `wtype` could not inject keys (`virtual keyboard`
protocol missing), so the command palette, settings, groups drawer, preview
payload and cheatsheet were not opened in this pass.

This is compositor output on a virtual display, not a physical-display eye
review.

## Open manual acceptance

1. Plasma Wayland eye review of the remaining surfaces (palette, settings,
   groups, preview payload, cheatsheet, tour) with light, dark and high-contrast
   schemes, including a physical display.
2. Confirm missing optional theme resources still degrade to the system default
   on a live session.
3. X11 equivalents stay on P9-31.
