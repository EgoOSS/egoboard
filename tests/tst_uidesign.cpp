// Design polish (Track M): the two guarantees the visual pass must keep.
//
// 1. Every color the UI derives from a scheme stays readable on that scheme —
//    body text at 4.5:1, dimmed text and comments at 3:1 — including the code
//    highlighter colors and the rich-text accent/warning the settings pages use.
// 2. The pixel geometry (row height per density, timeline bar layout) is pinned,
//    so moving a number into DesignTokens.h cannot silently change it.
//
// Runs offscreen against every KDE color scheme installed on the machine, the
// same way tst_ui and tst_paletteui do.

#include <QtTest>

#include "CodePreviewHighlighter.h"
#include "ColorSchemeIndex.h"
#include "DesignTokens.h"
#include "ClipboardListModel.h"
#include "ContentType.h"
#include "EntryDelegate.h"
#include "FirstRunTour.h"
#include "GroupTreeModel.h"
#include "GroupsDock.h"
#include "SafeHtmlView.h"
#include "SettingsStructure.h"
#include "TextAppearance.h"
#include "TimelineStrip.h"
#include "UiHelpers.h"
#include "AppearancePreview.h"
#include "DashboardDialog.h"
#include "SnippetDialog.h"
#include "SnippetManager.h"
#include "TransformChainDialog.h"

#include <KColorScheme>
#include <KSharedConfig>

#include <QAction>
#include <QApplication>
#include <QAccessible>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QFontMetrics>
#include <QFormLayout>
#include <QGraphicsOpacityEffect>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QImage>
#include <QPainter>
#include <QStandardItemModel>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QPalette>
#include <QPointer>
#include <QPropertyAnimation>
#include <QPushButton>
#include <KKeySequenceWidget>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QScroller>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QThread>
#include <QTreeView>
#include <QTransform>
#include <QVBoxLayout>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFrame>
#include <QToolBar>
#include <QToolButton>
#include <QSpinBox>
#include <QDateEdit>
#include <QVector>
#include <QWidget>
#include <QtConcurrent>

#include <algorithm>

#include "ClipboardRecord.h"
#include "StorageManager.h"
#include "BookmarkManager.h"
#include "ExportImportDialogs.h"

namespace {

struct Scheme {
    QString id;
    QPalette palette; // as the app would install it
};

QVector<Scheme> installedSchemes()
{
    QVector<Scheme> schemes;
    for (const ColorSchemeIndex::Entry &entry : ColorSchemeIndex::scan()) {
        const QPalette raw =
            KColorScheme::createApplicationPalette(KSharedConfig::openConfig(entry.path));
        schemes.append({entry.id, TextAppearance::applyOverrides(raw, {})});
    }
    return schemes;
}

// U19: one history row for the deferred-handoff tests below.
ClipboardRecord makeSettingsProbeRecord(const QByteArray &hash, const QString &text,
                                        const QString &app, qint64 timestamp)
{
    ClipboardRecord record;
    record.type = ContentType::Text;
    record.hash = hash;
    record.textData = text;
    record.preview = text.left(80);
    record.sizeBytes = text.size();
    record.timestamp = timestamp;
    record.sourceApp = app;
    return record;
}

} // namespace

class TestUiDesign : public QObject
{
    Q_OBJECT

private slots:
    void delegateTextRolesKeepTheirContrastFloor();
    void selectedTextColorsRecoverFromLowContrastHighlights();
    void inactiveSelectionKeepsTextReadableOnThePaintedFill();
    void groupCountColorsMeetContrastFloors();
    void paletteHintStaysReadableOnEveryScheme();
    void hintLabelColorComesFromTheContrastCheckedPath();
    void timelineCaptionFollowsTheSameFloors();
    void codeHighlighterColorsAreReadableOnEveryScheme();
    void codeHighlighterFollowsTheScheme();
    void richTextAccentAndWarningStayReadable();
    void hoverWashIsDerivedFromTheSelectionColor();
    void rowHeightFollowsTheDensityScale();
    void rowHeightStaysOnTheDelegateFormula();
    void rowStylesChangeTheRowHeight();
    void timelineGeometryFitsAndHitTests();
    void shellModesFollowTheBreakpoints();
    void snippetEditorStacksUnderNarrowWidth();
    void densityFloorsKeepTouchTargets();
    void modernShellSpacingAndTappableControls();
    void typeScaleAndSurfacesStayCoherent();
    void densityAndRadiusScaleTheChrome();
    void restylePassRegeneratesSheetsAndMarginsAndForgetsDeadOwners();
    void commandButtonMirrorsItsAction();
    void commandPillUsesMoreButtonPresentation();
    void rowTileAndAccentFollowTheTokens();
    void dialogHelpersApplySharedSpacingAndHeights();
    void dialogPolishReachesGroupsSettingsAndPreviewDialogs();
    void polishedDialogsConstructAndPaintOffscreen();
    void appearancePreviewPaintsLiveTileAccentAndRows();
    void referenceTableAndDashboardHeightsFollowTokens();
    void dateRangeDialogSaysSoWhenReversed();
    void filterChipEnterSpaceClearThisFilter();
    void timelineHeightFollowsTheFont();
    void popupElevationAndShadowAreShared();
    void searchFieldMeetsTheTouchFloor();
    void helpersBuildWithoutFixedPixels();
    void motionDurationsFollowDesignTokens();
    void motionReduceSkipsAllKinds();
    void motionChipFadesAndScales();
    void motionToastSlidesUp();
    void motionDrawerSlidesSide();
    void emptyStateActionFiresOnClick();
    void ocrMetaSuffixCoversAvailability();
    void groupsEmptyStateOffersNewGroup();
    void settingQueryMatchingRequiresAllTokens();
    void settingTextHarvestFindsControlTexts();
    void firstSettingMatchRowFindsFirstHit();
    void settingsNarrowLayoutFollowsToken();
    void sidebarModeSwitchesDirectionAndFlow();
    void timelineKeyboardMovesAndActivates();
    void timelineAccessibleNamesBars();
    void timelineCollapsesBelowItsWidth();
    void timelineDayOptionsFeedNarrowCombo();
    void timelineSearchCountsFollowTheListQuery();
    void groupsOverlayDrawerFloats();
    void safeHtmlViewRefusesLocalResources();
    void touchScrollGrabbedOnViewport();
    void pseudoLongExpandsGermanStyle();
    void longTranslationsDoNotClip();
    void screencastBlurPolicy();
    void dayHeaderCoversTodayAndYesterday();
    void delegateRespectsRowExtras();
    void settingsDeferredSnapshotsNeverTouchStorageOffThread();
    void settingsDeferredDeliverySurvivesEarlyClose();
    void settingsRepeatedOpenCloseStressesTheHandoff();
    void settingsDiagnosticsShowEffectiveFlagsAndAvailability();
    void imageJpegEncoderRoundTripsPixels();
    void imageJpegEncoderRejectsUndecodableBlobs();
    void imageExportDialogDefaultsToSelection();
    void settingsSidebarPlanGroupsNormalAndAdvanced();
    void settingsSidebarLabelsStayFullyReadable();
    void settingsSidebarItemsAreLeftAligned();
    void settingsSidebarHeaderIsASectionTitle();
    void settingsSidebarFilterKeepsHeadersWithMatches();
    void settingsPagesFitWithoutHorizontalScroll();
    void settingsPageReflowWrapsAndRestoresOptionText();
    void aboutInfoCarriesVersionCommitLicenseAndLocalNote();
    void filterChipExposesAccessibleButtonAndPressAction();
    void settingsSidebarSkipsHeaderRowOnKeyboardNavigation();
    void appearancePreviewAndDialogsExposeAccessibleMetadata();
    void sharedHairlineBarsFooterHintsAndTreesUsePaletteRoles();
    void lightDarkAndHighContrastPalettesKeepContrastFloors();
    void groupsTreeAndDashboardCardUseSharedSurfaces();
    void canonicalSavePathAppendsOnlyWhenMissing();
};

void TestUiDesign::delegateTextRolesKeepTheirContrastFloor()
{
    const QVector<Scheme> schemes = installedSchemes();
    QVERIFY2(!schemes.isEmpty(), "no KDE color schemes installed to discover");

    for (const Scheme &scheme : schemes) {
        const QColor base = scheme.palette.color(QPalette::Base);
        const QColor alternate = scheme.palette.color(QPalette::AlternateBase);

        const QColor preview = DesignTokens::previewTextColor(scheme.palette, false, true);
        const QColor meta = DesignTokens::metaTextColor(scheme.palette, false, true);
        QVERIFY2(TextAppearance::contrastRatio(preview, base) >= TextAppearance::kTextContrastRatio,
                 qPrintable(scheme.id));
        QVERIFY2(TextAppearance::contrastRatio(preview, alternate)
                     >= TextAppearance::kTextContrastRatio,
                 qPrintable(scheme.id));
        QVERIFY2(TextAppearance::contrastRatio(meta, base) >= TextAppearance::kDimTextContrastRatio,
                 qPrintable(scheme.id));

        // Selected text keeps the scheme's color when the selection pair already
        // clears the floor, and always remains readable against the highlight.
        const QColor selectedPreview = DesignTokens::previewTextColor(scheme.palette, true, true);
        const QColor selectedMeta = DesignTokens::metaTextColor(scheme.palette, true, true);
        const QColor highlight = scheme.palette.color(QPalette::Highlight);
        const QColor highlightedText = scheme.palette.color(QPalette::HighlightedText);
        QVERIFY(TextAppearance::contrastRatio(selectedPreview, highlight)
                >= TextAppearance::kTextContrastRatio);
        QVERIFY(TextAppearance::contrastRatio(selectedMeta, highlight)
                >= TextAppearance::kTextContrastRatio);
        if (TextAppearance::contrastRatio(highlightedText, highlight)
            >= TextAppearance::kTextContrastRatio) {
            QCOMPARE(selectedPreview, highlightedText);
            QCOMPARE(selectedMeta, highlightedText);
        }
    }
}

void TestUiDesign::selectedTextColorsRecoverFromLowContrastHighlights()
{
    QPalette palette;
    const QColor highlight = QColor(QStringLiteral("#101010"));
    const QColor highlightedText = QColor(QStringLiteral("#111111"));
    palette.setColor(QPalette::Highlight, highlight);
    palette.setColor(QPalette::HighlightedText, highlightedText);

    const QColor selectedPreview = DesignTokens::previewTextColor(palette, true, true);
    const QColor selectedMeta = DesignTokens::metaTextColor(palette, true, true);
    QVERIFY(selectedPreview != highlightedText);
    QVERIFY(selectedMeta != highlightedText);
    QVERIFY(TextAppearance::contrastRatio(selectedPreview, highlight)
            >= TextAppearance::kTextContrastRatio);
    QVERIFY(TextAppearance::contrastRatio(selectedMeta, highlight)
            >= TextAppearance::kTextContrastRatio);

    QCOMPARE(DesignTokens::previewTextColor(palette, true, false),
             palette.color(QPalette::Disabled, QPalette::HighlightedText));
    QCOMPARE(DesignTokens::metaTextColor(palette, true, false),
             palette.color(QPalette::Disabled, QPalette::HighlightedText));
}

void TestUiDesign::inactiveSelectionKeepsTextReadableOnThePaintedFill()
{
    // The style paints the Inactive highlight when the view is not active, but
    // the option palette still reports the Active roles. White text fails on a
    // light Active highlight and gets pushed dark; that dark text then lands on
    // the dark Inactive fill and disappears. Selected text has to be checked
    // against the fill the inactive state actually paints.
    QPalette palette;
    palette.setColor(QPalette::Active, QPalette::Highlight, QColor(203, 166, 247));
    palette.setColor(QPalette::Active, QPalette::HighlightedText, Qt::white);
    palette.setColor(QPalette::Inactive, QPalette::Highlight, QColor(74, 57, 97));
    palette.setColor(QPalette::Inactive, QPalette::HighlightedText, QColor(210, 210, 224));

    const QColor inactiveFill = palette.color(QPalette::Inactive, QPalette::Highlight);
    const QColor activeText = DesignTokens::previewTextColor(palette, true, true, true);
    const QColor inactiveText = DesignTokens::previewTextColor(palette, true, true, false);
    const QColor inactiveMeta = DesignTokens::metaTextColor(palette, true, true, false);
    const QColor inactiveAccent = DesignTokens::rowAccent(palette, false);
    const QColor inactiveCount = DesignTokens::groupCountTextColor(palette, true, false);

    QVERIFY(TextAppearance::contrastRatio(activeText, palette.color(QPalette::Active, QPalette::Highlight))
            >= TextAppearance::kTextContrastRatio);
    QVERIFY2(TextAppearance::contrastRatio(inactiveText, inactiveFill)
                 >= TextAppearance::kTextContrastRatio,
             qPrintable(inactiveText.name()));
    QVERIFY(TextAppearance::contrastRatio(inactiveMeta, inactiveFill)
            >= TextAppearance::kTextContrastRatio);
    QVERIFY(TextAppearance::contrastRatio(inactiveAccent, inactiveFill)
            >= TextAppearance::kTextContrastRatio);
    QVERIFY(TextAppearance::contrastRatio(inactiveCount, inactiveFill)
            >= TextAppearance::kTextContrastRatio);
    // The inactive pair already clears the floor, so the scheme color stays.
    QCOMPARE(inactiveText, palette.color(QPalette::Inactive, QPalette::HighlightedText));
}

void TestUiDesign::groupCountColorsMeetContrastFloors()
{
    const QVector<Scheme> schemes = installedSchemes();
    QVERIFY2(!schemes.isEmpty(), "no KDE color schemes installed to discover");

    for (const Scheme &scheme : schemes) {
        const QPalette &palette = scheme.palette;
        const QColor fill = DesignTokens::groupCountFill(palette);
        const QColor idle = DesignTokens::groupCountTextColor(palette, false);
        const QColor baseSurface =
            DesignTokens::groupCountSurface(palette.color(QPalette::Base), fill);
        const QColor alternateSurface =
            DesignTokens::groupCountSurface(palette.color(QPalette::AlternateBase), fill);
        const QString context = scheme.id + QStringLiteral(" idle group count");
        QVERIFY2(TextAppearance::contrastRatio(idle, baseSurface)
                     >= TextAppearance::kTextContrastRatio,
                 qPrintable(context + QStringLiteral(" on Base")));
        QVERIFY2(TextAppearance::contrastRatio(idle, alternateSurface)
                     >= TextAppearance::kTextContrastRatio,
                 qPrintable(context + QStringLiteral(" on AlternateBase")));

        const QColor selected = DesignTokens::groupCountTextColor(palette, true);
        QVERIFY2(TextAppearance::contrastRatio(selected, palette.color(QPalette::Highlight))
                     >= TextAppearance::kTextContrastRatio,
                 qPrintable(scheme.id + QStringLiteral(" selected group count")));
        if (TextAppearance::contrastRatio(palette.color(QPalette::HighlightedText),
                                          palette.color(QPalette::Highlight))
            >= TextAppearance::kTextContrastRatio) {
            QCOMPARE(selected, palette.color(QPalette::HighlightedText));
        }
    }
}

void TestUiDesign::paletteHintStaysReadableOnEveryScheme()
{
    const QVector<Scheme> schemes = installedSchemes();
    for (const Scheme &scheme : schemes) {
        // The hint labels use the subdued role on the window surface.
        const QColor hint = scheme.palette.color(QPalette::Mid);
        QVERIFY2(TextAppearance::contrastRatio(hint, scheme.palette.color(QPalette::Window))
                     >= TextAppearance::kDimTextContrastRatio,
                 qPrintable(scheme.id));
    }
}

void TestUiDesign::hintLabelColorComesFromTheContrastCheckedPath()
{
    // A scheme may leave Mid almost identical to Window. Hints must not paint
    // that raw role: the label derives its color through TextAppearance and
    // holds the dim-text floor.
    const QPalette original = QApplication::palette();
    QPalette hostile = original;
    const QColor window = QColor(QStringLiteral("#202020"));
    hostile.setColor(QPalette::Window, window);
    hostile.setColor(QPalette::Mid, QColor(QStringLiteral("#232323")));
    QApplication::setPalette(hostile);

    QLabel *hint = UiHelpers::makeHint(QStringLiteral("hint text"), nullptr);
    const QColor painted = hint->palette().color(QPalette::WindowText);
    delete hint;
    QApplication::setPalette(original);

    QVERIFY2(TextAppearance::contrastRatio(painted, window)
                 >= TextAppearance::kDimTextContrastRatio,
             qPrintable(QStringLiteral("hint ratio %1")
                            .arg(TextAppearance::contrastRatio(painted, window))));
}

void TestUiDesign::timelineCaptionFollowsTheSameFloors()
{
    const QVector<Scheme> schemes = installedSchemes();
    for (const Scheme &scheme : schemes) {
        const QColor base = scheme.palette.color(QPalette::Base);
        const QColor window = scheme.palette.color(QPalette::Window);
        const QColor idle = DesignTokens::timelineCaptionColor(scheme.palette, false);
        const QColor selected = DesignTokens::timelineCaptionColor(scheme.palette, true);
        QCOMPARE(selected, scheme.palette.color(QPalette::Text));
        // Idle captions are contrast-derived, so they may differ from the raw
        // Mid role; what matters is that both surfaces clear the dim floor.
        QVERIFY2(TextAppearance::contrastRatio(idle, base) >= TextAppearance::kDimTextContrastRatio,
                 qPrintable(scheme.id + QStringLiteral(" on Base")));
        QVERIFY2(TextAppearance::contrastRatio(idle, window) >= TextAppearance::kDimTextContrastRatio,
                 qPrintable(scheme.id + QStringLiteral(" on Window")));
        QVERIFY2(TextAppearance::contrastRatio(selected, base) >= TextAppearance::kTextContrastRatio,
                 qPrintable(scheme.id));
    }
}

void TestUiDesign::codeHighlighterColorsAreReadableOnEveryScheme()
{
    const QVector<Scheme> schemes = installedSchemes();
    QVERIFY2(!schemes.isEmpty(), "no KDE color schemes installed to discover");

    for (const Scheme &scheme : schemes) {
        const QColor base = scheme.palette.color(QPalette::Base);
        const CodePreviewHighlighter::Theme theme =
            CodePreviewHighlighter::themeFor(scheme.palette);
        const QVector<QPair<QString, QColor>> roles = {
            {QStringLiteral("string"), theme.string},
            {QStringLiteral("key"), theme.key},
            {QStringLiteral("number"), theme.number},
            {QStringLiteral("keyword"), theme.keyword},
            {QStringLiteral("comment"), theme.comment},
        };
        for (const auto &role : roles) {
            QVERIFY2(role.second.isValid(), qPrintable(scheme.id + QLatin1Char(' ') + role.first));
            const qreal ratio = TextAppearance::contrastRatio(role.second, base);
            const qreal floor = role.first == QLatin1String("comment")
                ? TextAppearance::kDimTextContrastRatio
                : TextAppearance::kTextContrastRatio;
            QVERIFY2(ratio >= floor,
                     qPrintable(QStringLiteral("%1 %2: %3 < %4")
                                    .arg(scheme.id, role.first)
                                    .arg(ratio)
                                    .arg(floor)));
        }
        // The roles have to stay distinguishable from each other, not just
        // readable: a mid-lightness or high-contrast scheme must not collapse
        // everything into one color.
        QVERIFY(theme.keyword != theme.string);
        QVERIFY(theme.keyword != theme.number);
        QVERIFY(theme.key != theme.keyword);
    }
}

void TestUiDesign::codeHighlighterFollowsTheScheme()
{
    const QVector<Scheme> schemes = installedSchemes();
    if (schemes.size() < 2)
        QSKIP("needs two installed color schemes");

    // A light and a dark scheme must not produce the same code colors (the old
    // implementation picked one of two presets by Base.lightness() < 128).
    const Scheme &first = schemes.first();
    const Scheme &last = schemes.last();
    if (first.palette.color(QPalette::Base) == last.palette.color(QPalette::Base))
        QSKIP("the installed schemes share a Base color");

    const CodePreviewHighlighter::Theme a = CodePreviewHighlighter::themeFor(first.palette);
    const CodePreviewHighlighter::Theme b = CodePreviewHighlighter::themeFor(last.palette);
    QVERIFY(a != b);

    // Derived, not literal: the same palette always yields the same theme.
    QCOMPARE(CodePreviewHighlighter::themeFor(first.palette), a);
}

void TestUiDesign::richTextAccentAndWarningStayReadable()
{
    const QVector<Scheme> schemes = installedSchemes();
    QVERIFY2(!schemes.isEmpty(), "no KDE color schemes installed to discover");

    const QPalette original = qApp->palette();
    for (const Scheme &scheme : schemes) {
        qApp->setPalette(scheme.palette);
        const QColor window = scheme.palette.color(QPalette::Window);

        // The helpers return a "color:#rrggbb;" declaration for inline HTML.
        const auto parse = [](const QString &style) {
            const int hash = style.indexOf(QLatin1Char('#'));
            return hash < 0 ? QColor() : QColor::fromString(style.mid(hash, 7));
        };
        const QColor accent = parse(UiHelpers::positiveStyle());
        const QColor warning = parse(UiHelpers::warningStyle());
        QVERIFY2(accent.isValid(), qPrintable(scheme.id));
        QVERIFY2(warning.isValid(), qPrintable(scheme.id));
        QVERIFY2(TextAppearance::contrastRatio(accent, window) >= TextAppearance::kTextContrastRatio,
                 qPrintable(QStringLiteral("%1: accent %2 on window %3 ratio %4 (highlight %5)")
                                .arg(scheme.id, accent.name(), window.name())
                                .arg(TextAppearance::contrastRatio(accent, window))
                                .arg(scheme.palette.color(QPalette::Highlight).name())));
        QVERIFY2(TextAppearance::contrastRatio(warning, window) >= TextAppearance::kTextContrastRatio,
                 qPrintable(scheme.id));
        // ... and the warning is a warning, not the accent again.
        QVERIFY(accent != warning);

        // The muted color used for rich-text borders is readable too.
        QVERIFY(TextAppearance::contrastRatio(UiHelpers::mutedColor(), window)
                >= TextAppearance::kDimTextContrastRatio);
    }
    qApp->setPalette(original);
}

void TestUiDesign::hoverWashIsDerivedFromTheSelectionColor()
{
    const QVector<Scheme> schemes = installedSchemes();
    for (const Scheme &scheme : schemes) {
        const QColor wash = DesignTokens::hoverBackground(scheme.palette);
        QCOMPARE(wash.rgb(), scheme.palette.color(QPalette::Highlight).rgb());
        QCOMPARE(wash.alpha(), DesignTokens::HoverAlpha);
        // Translucent: a hover must tint the row, never replace it.
        QVERIFY(wash.alpha() < DesignTokens::SearchHighlightSelectedAlpha);
    }
}

void TestUiDesign::rowHeightFollowsTheDensityScale()
{
    // The three density names come from the settings file; anything unknown
    // lands on the comfortable default.
    QCOMPARE(DesignTokens::rowPaddingForDensity(QStringLiteral("compact")),
             DesignTokens::RowPaddingCompact);
    QCOMPARE(DesignTokens::rowPaddingForDensity(QStringLiteral("comfortable")),
             DesignTokens::RowPaddingComfortable);
    QCOMPARE(DesignTokens::rowPaddingForDensity(QStringLiteral("spacious")),
             DesignTokens::RowPaddingSpacious);
    QCOMPARE(DesignTokens::rowPaddingForDensity(QStringLiteral("nonsense")),
             DesignTokens::RowPaddingComfortable);
    QCOMPARE(DesignTokens::rowPaddingForDensity(QString()), DesignTokens::RowPaddingComfortable);

    const QFontMetrics metrics(QApplication::font());
    const QSize compact = EntryDelegate::rowSizeHint(metrics, DesignTokens::RowPaddingCompact, DesignTokens::RowStyle::Double, 300);
    const QSize comfortable =
        EntryDelegate::rowSizeHint(metrics, DesignTokens::RowPaddingComfortable, DesignTokens::RowStyle::Double, 300);
    const QSize spacious =
        EntryDelegate::rowSizeHint(metrics, DesignTokens::RowPaddingSpacious, DesignTokens::RowStyle::Double, 300);
    QVERIFY(compact.height() < comfortable.height());
    QVERIFY(comfortable.height() < spacious.height());
    QCOMPARE(compact.height() + 2 * (DesignTokens::RowPaddingComfortable
                                     - DesignTokens::RowPaddingCompact),
             comfortable.height());
    QCOMPARE(comfortable.height() + 2 * (DesignTokens::RowPaddingSpacious
                                         - DesignTokens::RowPaddingComfortable),
             spacious.height());
    QCOMPARE(compact.width(), 300);
}

void TestUiDesign::restylePassRegeneratesSheetsAndMarginsAndForgetsDeadOwners()
{
    // Sheets and margins are built from tokens at construction; the restyle
    // pass rebuilds them from the current values.
    QLineEdit field;
    UiHelpers::styleSearchField(&field);
    QVERIFY(field.styleSheet().contains(QStringLiteral("border-radius: 4px")));
    QWidget page;
    auto *layout = new QVBoxLayout(&page);
    UiHelpers::applyPageMargins(layout);
    QCOMPARE(layout->contentsMargins().left(), DesignTokens::pageMargin());

    DesignTokens::setCornerRadius(9);
    DesignTokens::setDensity(DesignTokens::Density::Compact);
    UiHelpers::restyleAll();
    QVERIFY(field.styleSheet().contains(QStringLiteral("border-radius: 9px")));
    QCOMPARE(layout->contentsMargins().left(), DesignTokens::pageMargin());
    QCOMPARE(layout->contentsMargins().left(), DesignTokens::SpaceS);

    // Owners that were destroyed leave the registry: the pass over the
    // remaining entries must not touch them.
    {
        QLineEdit transient;
        UiHelpers::styleSearchField(&transient);
        QWidget transientPage;
        UiHelpers::applyPageMargins(new QVBoxLayout(&transientPage));
    }
    DesignTokens::setCornerRadius(4);
    DesignTokens::setDensity(DesignTokens::Density::Comfortable);
    UiHelpers::restyleAll();
    QVERIFY(field.styleSheet().contains(QStringLiteral("border-radius: 4px")));
    QCOMPARE(layout->contentsMargins().left(), DesignTokens::SpaceM);

    // The shared token state is back where the other cases expect it.
    QCOMPARE(DesignTokens::cornerRadius(), 4);
    QCOMPARE(DesignTokens::density(), DesignTokens::Density::Comfortable);
}

void TestUiDesign::rowStylesChangeTheRowHeight()
{
    // Single-line rows are the shortest, the extended preview the tallest, and
    // the classic two-line row stays exactly what rowHeightStaysOnTheDelegateFormula
    // pins.
    const QFontMetrics metrics(QApplication::font());
    const int padding = DesignTokens::RowPaddingComfortable;
    const int single = EntryDelegate::rowSizeHint(metrics, padding, DesignTokens::RowStyle::Single, 300).height();
    const int dual = EntryDelegate::rowSizeHint(metrics, padding, DesignTokens::RowStyle::Double, 300).height();
    const int extended = EntryDelegate::rowSizeHint(metrics, padding, DesignTokens::RowStyle::Extended, 300).height();
    // A one-line row is held at the density's touch floor (40 px comfortable).
    QCOMPARE(single, qMax(metrics.height() + 2 * padding,
                          DesignTokens::rowMinHeightForPadding(padding)));
    QCOMPARE(DesignTokens::rowMinHeightForPadding(DesignTokens::RowPaddingCompact),
             DesignTokens::TouchTargetCompact);
    QCOMPARE(dual, metrics.height() * 2 + 2 * padding + DesignTokens::SpaceXs);
    QCOMPARE(extended, metrics.height() * 3 + 2 * padding + 2 * DesignTokens::SpaceXs);
    QVERIFY(single < dual);
    QVERIFY(dual < extended);

    // Stored ids normalize to the three layouts.
    QCOMPARE(DesignTokens::rowStyleFromString(QStringLiteral("single")), DesignTokens::RowStyle::Single);
    QCOMPARE(DesignTokens::rowStyleFromString(QStringLiteral("extended")), DesignTokens::RowStyle::Extended);
    QCOMPARE(DesignTokens::rowStyleFromString(QStringLiteral("double")), DesignTokens::RowStyle::Double);
    QCOMPARE(DesignTokens::rowStyleFromString(QStringLiteral("nope")), DesignTokens::RowStyle::Double);

    // Each layout paints without a fuss: a row with badges, a long preview and
    // a search match exercises the single-line, wrapped and highlighted paths.
    QImage image(360, 140, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    QStyleOptionViewItem option;
    option.rect = QRect(0, 0, image.width(), image.height());
    option.palette = QApplication::palette();
    option.state = QStyle::State_Enabled | QStyle::State_Selected;
    QStandardItemModel model;
    QStandardItem *item = new QStandardItem(
        QStringLiteral("const QString preview = layoutPreview(metrics, text, width, maxLines);"));
    item->setData(qint64(QDateTime::currentMSecsSinceEpoch()), ClipboardListModel::TimestampRole);
    item->setData(QStringLiteral("kate"), ClipboardListModel::SourceAppRole);
    item->setData(qint64(4096), ClipboardListModel::SizeRole);
    item->setData(int(ContentType::Text), ClipboardListModel::TypeRole);
    item->setData(true, ClipboardListModel::PinnedRole);
    model.appendRow(item);
    EntryDelegate delegate(nullptr, nullptr);
    delegate.setSearchTerms({QStringLiteral("preview")});
    for (const DesignTokens::RowStyle style : {DesignTokens::RowStyle::Single,
                                               DesignTokens::RowStyle::Double,
                                               DesignTokens::RowStyle::Extended}) {
        delegate.setRowStyle(style);
        QCOMPARE(delegate.rowStyle(), style);
        option.rect.setHeight(EntryDelegate::rowSizeHint(metrics, padding, style, 300).height());
        painter.translate(0, 44);
        delegate.paint(&painter, option, model.index(0, 0));
        painter.translate(0, -44);
    }
}

void TestUiDesign::rowHeightStaysOnTheDelegateFormula()
{
    // The two text lines, the density padding and the small trailing gap: the
    // constants are spelled out here so a change in the delegate shows up.
    const QFontMetrics metrics(QApplication::font());
    for (const int padding : {DesignTokens::RowPaddingCompact, DesignTokens::RowPaddingComfortable,
                              DesignTokens::RowPaddingSpacious}) {
        const int expected = metrics.height() * 2 + 2 * padding + 4;
        QCOMPARE(EntryDelegate::rowSizeHint(metrics, padding, DesignTokens::RowStyle::Double, 250).height(), expected);
    }

    // Row metrics the delegate paints with (badge strip, group dots).
    const DesignTokens::RowMetrics row = DesignTokens::rowMetrics(DesignTokens::RowPaddingComfortable);
    QCOMPARE(row.iconSize, 20);
    QCOMPARE(row.badgeSize, 16);
    QCOMPARE(row.margin, 12);
    // Dots are spaced, not overlapped: the step is larger than the dot.
    QVERIFY(row.dotAdvance() > row.dotDiameter);
    // The text block starts after the icon tile.
    QCOMPARE(row.contentLeft(0), row.margin + row.tileSize + row.margin);
    QVERIFY(row.tileSize > row.iconSize);
}

void TestUiDesign::snippetEditorStacksUnderNarrowWidth()
{
    // G6: the snippet editor's list/editor splitter stacks below the shell
    // breakpoint and stays side by side above it.
    QVERIFY(DesignTokens::snippetStackedLayoutForWidth(DesignTokens::BreakpointNarrow - 1));
    QVERIFY(DesignTokens::snippetStackedLayoutForWidth(480));
    QVERIFY(!DesignTokens::snippetStackedLayoutForWidth(DesignTokens::BreakpointNarrow));
    QVERIFY(!DesignTokens::snippetStackedLayoutForWidth(900));
}

void TestUiDesign::timelineGeometryFitsAndHitTests()
{
    const int bars = 14;
    const QSize strip(300, 48);
    const int captionHeight = 12;
    const DesignTokens::TimelineGeometry geometry =
        DesignTokens::timelineGeometry(strip, bars, captionHeight);

    QVERIFY(geometry.barWidth >= DesignTokens::TimelineMinBarWidth);
    QCOMPARE(geometry.stride, geometry.barWidth + DesignTokens::TimelineBarGap);
    QVERIFY(geometry.left >= 0);
    const int right = geometry.left + bars * geometry.barWidth + (bars - 1) * DesignTokens::TimelineBarGap;
    QVERIFY(right <= strip.width());
    QVERIFY(geometry.barHeight > 0);
    QCOMPARE(geometry.barHeight,
             strip.height() - geometry.top - captionHeight - DesignTokens::SpaceXs);

    // Every bar the paint code draws is the bar a click lands on — the layout
    // is shared, so this must hold for each of the 14 days.
    for (int i = 0; i < bars; ++i) {
        const int center = geometry.left + i * geometry.stride + geometry.barWidth / 2;
        QCOMPARE(DesignTokens::timelineBarAt(strip, bars, QPoint(center, strip.height() / 2)), i);
    }
    // Outside the strip: nothing to select.
    QCOMPARE(DesignTokens::timelineBarAt(strip, bars, QPoint(0, 20)), -1);
    QCOMPARE(DesignTokens::timelineBarAt(strip, bars, QPoint(strip.width() - 1, 20)), -1);
    QCOMPARE(DesignTokens::timelineBarAt(strip, 0, QPoint(150, 20)), -1);

    // A narrow strip still lays out (bars clamp to the minimum width).
    const DesignTokens::TimelineGeometry narrow =
        DesignTokens::timelineGeometry(QSize(110, 48), bars, captionHeight);
    QVERIFY(narrow.barWidth >= DesignTokens::TimelineMinBarWidth);
    for (int i = 0; i < bars; ++i) {
        const int center = narrow.left + i * narrow.stride + narrow.barWidth / 2;
        if (center < 0 || center >= 110)
            continue; // bars that do not fit are not clickable either
        QCOMPARE(DesignTokens::timelineBarAt(QSize(110, 48), bars, QPoint(center, 20)), i);
    }
}

void TestUiDesign::shellModesFollowTheBreakpoints()
{
    // U1: the shell mode is a pure function of the window width.
    QCOMPARE(DesignTokens::shellModeForWidth(0), DesignTokens::ShellMode::Narrow);
    QCOMPARE(DesignTokens::shellModeForWidth(DesignTokens::BreakpointNarrow - 1),
             DesignTokens::ShellMode::Narrow);
    QCOMPARE(DesignTokens::shellModeForWidth(DesignTokens::BreakpointNarrow),
             DesignTokens::ShellMode::Medium);
    QCOMPARE(DesignTokens::shellModeForWidth(DesignTokens::BreakpointWide - 1),
             DesignTokens::ShellMode::Medium);
    QCOMPARE(DesignTokens::shellModeForWidth(DesignTokens::BreakpointWide),
             DesignTokens::ShellMode::Wide);
    QCOMPARE(DesignTokens::shellModeForWidth(4000), DesignTokens::ShellMode::Wide);
    // Breakpoints are ordered and the timeline collapses inside Narrow.
    QVERIFY(DesignTokens::BreakpointNarrow < DesignTokens::BreakpointWide);
    QVERIFY(DesignTokens::TimelineCollapseWidth < DesignTokens::BreakpointNarrow);
    QVERIFY(DesignTokens::SettingsSidebarCollapseWidth < DesignTokens::BreakpointNarrow);
}

void TestUiDesign::modernShellSpacingAndTappableControls()
{
    // KDE-native shell: one 8 px outer margin and one 8 px section gap (the
    // roomy 12-20 px values pushed the content away from the window edge), and
    // every header control reaches the compact touch target.
    QCOMPARE(DesignTokens::windowMargin(), DesignTokens::SpaceS);
    QCOMPARE(DesignTokens::sectionSpacing(), DesignTokens::SpaceS);
    QCOMPARE(DesignTokens::shellMargin(), DesignTokens::SpaceS);
    QCOMPARE(DesignTokens::pageMargin(), DesignTokens::SpaceM);
    QVERIFY(DesignTokens::radiusS() < DesignTokens::radiusM());
    QVERIFY(DesignTokens::radiusM() < DesignTokens::radiusL());
    QCOMPARE(DesignTokens::radiusXl(), DesignTokens::radiusL());
    QVERIFY(DesignTokens::radiusL() <= 4);
    QVERIFY(DesignTokens::IconXl > DesignTokens::IconL);

    QLineEdit field;
    UiHelpers::styleSearchField(&field);
    QVERIFY(field.minimumHeight() >= DesignTokens::TouchTargetCompact);
    QVERIFY(!field.styleSheet().isEmpty());

    QWidget parent;
    QWidget *chip = UiHelpers::makeChip(QStringLiteral("type:text"), QStringLiteral("Type filter"),
                                        &parent, [] {});
    QVERIFY(chip);
    QCOMPARE(chip->focusPolicy(), Qt::StrongFocus);
    const QList<QPushButton *> closeButtons = chip->findChildren<QPushButton *>();
    QVERIFY(!closeButtons.isEmpty());
    QCOMPARE(closeButtons.first()->focusPolicy(), Qt::NoFocus);
}

void TestUiDesign::typeScaleAndSurfacesStayCoherent()
{
    // The type scale is a set of offsets from the application font, so the
    // "Text size" setting moves every level; display > title > body > caption.
    QCOMPARE(DesignTokens::TypeDisplayOffset, 4);
    QCOMPARE(DesignTokens::TypeTitleOffset, 1);
    QCOMPARE(DesignTokens::TypeCaptionOffset, -1);
    QVERIFY(DesignTokens::TypeDisplayOffset > DesignTokens::TypeTitleOffset);
    QVERIFY(DesignTokens::TypeTitleOffset > DesignTokens::TypeBodyOffset);
    QVERIFY(DesignTokens::TypeBodyOffset > DesignTokens::TypeCaptionOffset);
    const QFont base = QApplication::font();
    QVERIFY(DesignTokens::displayFont(base).pointSizeF() > base.pointSizeF());
    QVERIFY(DesignTokens::captionFont(base).pointSizeF() < base.pointSizeF());
    QCOMPARE(DesignTokens::semibold(base).weight(), QFont::DemiBold);

    // The quiet surface is a framed panel with the shared ID, so a stylesheet
    // cannot leak onto its children and no shadow is added (elevation is for
    // popovers only).
    QWidget parent;
    QFrame *surface = UiHelpers::makeSurface(&parent);
    QVERIFY(surface);
    QCOMPARE(surface->objectName(), QStringLiteral("surfaceFrame"));
    QVERIFY(surface->styleSheet().contains(QStringLiteral("palette(base)")));
    QVERIFY(!surface->styleSheet().contains(QStringLiteral("drop-shadow")));

    // Command-bar buttons share one height, icon size and focus policy; the
    // icon-only toggle is the toolbar setting's whole visual effect.
    QToolButton button;
    UiHelpers::styleCommandButton(&button, false);
    QCOMPARE(button.minimumHeight(), DesignTokens::commandBarHeight());
    QCOMPARE(button.iconSize(), QSize(DesignTokens::IconM, DesignTokens::IconM));
    QCOMPARE(button.toolButtonStyle(), Qt::ToolButtonTextBesideIcon);
    QCOMPARE(button.autoRaise(), true);
    UiHelpers::styleCommandButton(&button, true);
    QCOMPARE(button.toolButtonStyle(), Qt::ToolButtonIconOnly);

    // Header rhythm is pinned so the taller search field cannot silently
    // collapse back to a plain control, and never below the touch target.
    QCOMPARE(DesignTokens::commandBarHeight(), 32);
    QCOMPARE(DesignTokens::searchFieldHeight(), 34);
    QVERIFY(DesignTokens::searchFieldHeight() >= DesignTokens::TouchTargetCompact);
}

void TestUiDesign::densityAndRadiusScaleTheChrome()
{
    // Every token starts from the comfortable default; the test restores it so
    // the global state cannot leak into the other cases.
    QCOMPARE(DesignTokens::density(), DesignTokens::Density::Comfortable);
    QCOMPARE(DesignTokens::cornerRadius(), 4);
    const int shell = DesignTokens::shellMargin();
    const int page = DesignTokens::pageMargin();
    const int bar = DesignTokens::commandBarHeight();

    DesignTokens::setDensity(DesignTokens::Density::Compact);
    QVERIFY(DesignTokens::shellMargin() < shell);
    QVERIFY(DesignTokens::pageMargin() < page);
    QVERIFY(DesignTokens::commandBarHeight() < bar);
    QVERIFY(DesignTokens::commandBarHeight() >= DesignTokens::TouchTargetCompact - 4);
    DesignTokens::setDensity(DesignTokens::Density::Spacious);
    QVERIFY(DesignTokens::shellMargin() > shell);
    QVERIFY(DesignTokens::pageMargin() > page);
    QVERIFY(DesignTokens::commandBarHeight() > bar);
    DesignTokens::setDensity(DesignTokens::densityFromString(QStringLiteral("nonsense")));
    QCOMPARE(DesignTokens::density(), DesignTokens::Density::Comfortable);
    QCOMPARE(DesignTokens::densityFromString(QStringLiteral("compact")), DesignTokens::Density::Compact);

    // One knob moves every step and keeps the ordering: square at 0, the
    // hierarchy at the default, capped before surfaces turn into pills.
    DesignTokens::setCornerRadius(0);
    QCOMPARE(DesignTokens::radiusL(), 0);
    QCOMPARE(DesignTokens::radiusM(), 0);
    QCOMPARE(DesignTokens::radiusS(), 0);
    DesignTokens::setCornerRadius(4);
    QCOMPARE(DesignTokens::radiusS(), 2);
    QCOMPARE(DesignTokens::radiusM(), 3);
    QCOMPARE(DesignTokens::radiusL(), 4);
    QCOMPARE(DesignTokens::radiusXl(), DesignTokens::radiusL());
    DesignTokens::setCornerRadius(99);
    QCOMPARE(DesignTokens::cornerRadius(), 12);
    QVERIFY(DesignTokens::radiusS() < DesignTokens::radiusM());
    DesignTokens::setCornerRadius(4);
}

void TestUiDesign::rowTileAndAccentFollowTheTokens()
{
    // The type-icon tile is larger than the glyph, and the selected-row
    // accent is contrast-checked against the highlight fill.
    QVERIFY(DesignTokens::IconTileSize > DesignTokens::IconL);
    QVERIFY(DesignTokens::RowAccentWidth > 0);
    QVERIFY(DesignTokens::RowAccentWidth < DesignTokens::SpaceXs);
    const QVector<Scheme> schemes = installedSchemes();
    QVERIFY2(!schemes.isEmpty(), "no KDE color schemes installed to discover");
    for (const Scheme &scheme : schemes) {
        const QColor accent = DesignTokens::rowAccent(scheme.palette);
        QVERIFY2(TextAppearance::contrastRatio(
                     accent, scheme.palette.color(QPalette::Highlight))
                     >= TextAppearance::kTextContrastRatio,
                 qPrintable(scheme.id));
        const QColor tile = DesignTokens::iconTileFill(scheme.palette, false);
        QCOMPARE(tile.rgb(), scheme.palette.color(QPalette::Highlight).rgb());
        QCOMPARE(tile.alpha(), DesignTokens::HoverAlpha);
    }
}


void TestUiDesign::dialogHelpersApplySharedSpacingAndHeights()
{
    // The shared dialog helpers give one outer margin, one section gap,
    // the 32 px floor on button-box buttons, and a visible focus ring.
    QDialog dialog;
    auto *layout = new QVBoxLayout(&dialog);
    auto *combo = new QComboBox(&dialog);
    auto *spin = new QSpinBox(&dialog);
    layout->addWidget(combo);
    layout->addWidget(spin);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    UiHelpers::styleDialog(&dialog);
    UiHelpers::styleDialogButtons(buttons);
    UiHelpers::ensureControlHeight(combo);
    UiHelpers::ensureControlHeight(spin);
    QCOMPARE(dialog.layout()->contentsMargins(),
             QMargins(DesignTokens::windowMargin(), DesignTokens::windowMargin(),
                      DesignTokens::windowMargin(), DesignTokens::windowMargin()));
    QCOMPARE(static_cast<QBoxLayout *>(dialog.layout())->spacing(), DesignTokens::sectionSpacing());
    QVERIFY(combo->minimumHeight() >= DesignTokens::TouchTargetCompact);
    QVERIFY(spin->minimumHeight() >= DesignTokens::TouchTargetCompact);
    for (QAbstractButton *button : buttons->buttons())
        QVERIFY(button->minimumHeight() >= DesignTokens::TouchTargetCompact);

    QWidget ringTarget;
    ringTarget.setObjectName(QStringLiteral("ringTarget"));
    UiHelpers::styleFocusRing(&ringTarget);
    QCOMPARE(ringTarget.focusPolicy(), Qt::StrongFocus);
    QVERIFY(ringTarget.styleSheet().contains(QStringLiteral("#ringTarget:focus")));
    QVERIFY(ringTarget.styleSheet().contains(QString::number(DesignTokens::FocusRingWidth)));
    QVERIFY(ringTarget.styleSheet().contains(QStringLiteral("palette(highlight)")));
}

void TestUiDesign::dialogPolishReachesGroupsSettingsAndPreviewDialogs()
{
    // Groups dock: shared margins/height, toolbar at the token icon size.
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        StorageManager storage(dir.filePath(QStringLiteral("dialog-groups.db")));
        BookmarkManager bookmarks(storage.database());
        GroupsDock dock(&bookmarks);
        auto *showAll = dock.findChild<QPushButton *>(QStringLiteral("showAllEntriesButton"));
        QVERIFY(showAll);
        QVERIFY(showAll->minimumHeight() >= DesignTokens::TouchTargetCompact);
        const auto toolbars = dock.findChildren<QToolBar *>();
        QVERIFY(!toolbars.isEmpty());
        QCOMPARE(toolbars.first()->iconSize(), QSize(DesignTokens::IconS, DesignTokens::IconS));
        QVERIFY(toolbars.first()->minimumHeight() >= DesignTokens::TouchTargetCompact);
    }
    // Transform chain (preview-adjacent): action buttons and box buttons
    // reach the floor; behaviour tests live in tst_chaindialog.
    {
        TransformChainDialog dialog(QStringLiteral("hello"), nullptr);
        for (QPushButton *button : dialog.findChildren<QPushButton *>()) {
            if (button->text().contains(QStringLiteral("Up"), Qt::CaseInsensitive)
                || button->text().contains(QStringLiteral("Down"), Qt::CaseInsensitive)
                || button->text().contains(QStringLiteral("Remove"))
                || button->text().contains(QStringLiteral("Clear"))
                || button->text().contains(QStringLiteral("Copy Result")))
                QVERIFY2(button->minimumHeight() >= DesignTokens::TouchTargetCompact,
                         qPrintable(button->text()));
        }
        QVERIFY(dialog.layout()->contentsMargins().left() == DesignTokens::windowMargin());
    }
    // Export: path, folder and combo controls reach the floor; the
    // long-form notes wrap instead of pushing the dialog wide.
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        StorageManager storage(dir.filePath(QStringLiteral("dialog-export.db")));
        BookmarkManager bookmarks(storage.database());
        ExportImportDialogs::ExportDialog dialog(&bookmarks, nullptr);
        for (QComboBox *combo : dialog.findChildren<QComboBox *>())
            QVERIFY(combo->minimumHeight() >= DesignTokens::TouchTargetCompact);
        for (QLineEdit *edit : dialog.findChildren<QLineEdit *>()) {
            // The line edit inside an editable combo box is part of that
            // combo, whose own height the check above already covers.
            if (edit->parentWidget() && qobject_cast<QComboBox *>(edit->parentWidget()->parentWidget()))
                continue;
            if (edit->objectName().contains(QStringLiteral("combo"), Qt::CaseInsensitive))
                continue;
            QVERIFY2(edit->minimumHeight() >= DesignTokens::TouchTargetCompact, qPrintable(edit->objectName() + QStringLiteral(" parent=") + (edit->parentWidget()?edit->parentWidget()->metaObject()->className():QStringLiteral("none"))));
        }
        ExportImportDialogs::DateRangeDialog range;
        for (QDateEdit *edit : range.findChildren<QDateEdit *>())
            QVERIFY(edit->minimumHeight() >= DesignTokens::TouchTargetCompact);
        ExportImportDialogs::CopyQImportDialog copyq(QStringLiteral("/tmp/x.cpq"), {}, nullptr);
        bool wrapped = false;
        for (QLabel *label : copyq.findChildren<QLabel *>())
            wrapped = wrapped || label->wordWrap();
        QVERIFY(wrapped);
    }
    // Muted text on the window surface stays at the dim floor on every scheme
    // (the same derivation the settings diagnostics line and the appearance
    // preview hint now share).
    {
        const QVector<Scheme> schemes = installedSchemes();
        QVERIFY(!schemes.isEmpty());
        for (const Scheme &scheme : schemes) {
            const QColor muted = TextAppearance::ensureContrast(
                scheme.palette.color(QPalette::Mid), scheme.palette.color(QPalette::Window),
                TextAppearance::kDimTextContrastRatio);
            QVERIFY2(TextAppearance::contrastRatio(
                         muted, scheme.palette.color(QPalette::Window))
                         >= TextAppearance::kDimTextContrastRatio,
                     qPrintable(scheme.id));
        }
        const DesignTokens::RowMetrics metrics =
            DesignTokens::rowMetrics(DesignTokens::RowPaddingComfortable);
        QCOMPARE(metrics.contentLeft(0), metrics.margin + metrics.tileSize + metrics.margin);
    }
}

namespace {
// True when the widget paints at least one non-transparent pixel (offscreen
// grab runs the real paintEvent, so a blank or null grab fails this).
bool paintsSomething(QWidget *widget)
{
    const QPixmap shot = widget->grab();
    if (shot.isNull() || shot.width() == 0 || shot.height() == 0)
        return false;
    const QImage image = shot.toImage();
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (qAlpha(image.pixel(x, y)) != 0)
                return true;
        }
    }
    return false;
}
bool hasClosePixel(const QImage &image, const QColor &expected, int tol = 24)
{
    const int er = expected.red(), eg = expected.green(), eb = expected.blue();
    const int ea = expected.alpha();
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor c = image.pixelColor(x, y);
            if (qAbs(c.red() - er) <= tol && qAbs(c.green() - eg) <= tol
                && qAbs(c.blue() - eb) <= tol && qAbs(c.alpha() - ea) <= tol)
                return true;
        }
    }
    return false;
}
} // namespace

void TestUiDesign::polishedDialogsConstructAndPaintOffscreen()
{
    // The dialogs the app build used to be the only evidence for now
    // construct, show and paint in a test binary: shell tokens, 32 px
    // controls, and a real grab (paintEvent), not just compilation.
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        StorageManager storage(dir.filePath(QStringLiteral("polished-dash.db")));
        DashboardDialog dialog(&storage);
        dialog.resize(560, 620);
        dialog.show();
        QTest::qWait(20);
        QVERIFY(dialog.layout());
        // The dashboard is a shell surface: it shares the window's 20 px
        // outer margin, unlike the compact dialog default.
        QCOMPARE(dialog.layout()->contentsMargins().left(), DesignTokens::shellMargin());
        auto *box = qobject_cast<QBoxLayout *>(dialog.layout());
        QVERIFY(box);
        QCOMPARE(box->spacing(), DesignTokens::sectionSpacing());
        for (QPushButton *button : dialog.findChildren<QPushButton *>())
            QVERIFY2(button->minimumHeight() >= DesignTokens::TouchTargetCompact,
                     qPrintable(button->text()));
        QVERIFY(paintsSomething(&dialog));
        dialog.close();
    }
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        StorageManager storage(dir.filePath(QStringLiteral("polished-snip.db")));
        SnippetManager manager(storage.database());
        SnippetDialog dialog(&manager, QStringLiteral("clip"));
        dialog.resize(780, 480);
        dialog.show();
        QTest::qWait(20);
        QVERIFY(dialog.layout());
        QCOMPARE(dialog.layout()->contentsMargins().left(), DesignTokens::windowMargin());
        auto *box = qobject_cast<QBoxLayout *>(dialog.layout());
        QVERIFY(box);
        QCOMPARE(box->spacing(), DesignTokens::sectionSpacing());
        for (QPushButton *button : dialog.findChildren<QPushButton *>()) {
            // The capture button inside the shortcut field is part of that
            // field, whose own height the snippet-suite check covers.
            if (button->parentWidget()
                && qobject_cast<KKeySequenceWidget *>(button->parentWidget()))
                continue;
            QVERIFY2(button->minimumHeight() >= DesignTokens::TouchTargetCompact,
                     qPrintable(button->text()));
        }
        for (QLineEdit *edit : dialog.findChildren<QLineEdit *>())
            QVERIFY(edit->minimumHeight() >= DesignTokens::TouchTargetCompact);
        QVERIFY(paintsSomething(&dialog));
        dialog.close();
    }
    {
        AppearancePreview preview;
        preview.resize(420, preview.sizeHint().height());
        preview.show();
        QTest::qWait(20);
        QVERIFY(preview.sizeHint().height() > 0);
        QVERIFY(paintsSomething(&preview));
        preview.close();
    }
}

void TestUiDesign::appearancePreviewPaintsLiveTileAccentAndRows()
{
    // The preview must imitate the live list, not just compile: it paints
    // the selected-row highlight, the contrast-checked accent bar colour
    // and the unselected icon-tile fill derived from the same palette, and
    // its height follows the delegate row metrics (two rows + hint rows).
    AppearancePreview preview;
    preview.resize(420, preview.sizeHint().height());
    preview.show();
    QTest::qWait(20);
    const QPalette pal = preview.palette();
    const QImage image = preview.grab().toImage();
    QVERIFY(!image.isNull());
    QVERIFY2(hasClosePixel(image, pal.color(QPalette::Highlight)),
             "selected preview row highlight not painted");
    QVERIFY2(hasClosePixel(image, DesignTokens::rowAccent(pal)),
             "selected-row accent colour not painted");
    // The tile fill is translucent, so it paints as a blend over Base:
    // check pixels in the first tile's centre region differ from plain Base.
    {
        const DesignTokens::RowMetrics m =
            DesignTokens::rowMetrics(DesignTokens::RowPaddingComfortable);
        const int rowHeight2 = m.sizeHint(QFontMetrics(preview.font()), 0).height();
        const int cx = 1 + m.margin + m.tileSize / 2;
        const int cy = DesignTokens::SpaceM + rowHeight2 / 2;
        const QColor base = pal.color(QPalette::Base);
        bool blended = false;
        for (int dy = -2; dy <= 6 && !blended; ++dy) {
            for (int dx = -2; dx <= 2; ++dx) {
                const QColor c = image.pixelColor(cx + dx, cy + dy);
                if (qAbs(c.red() - base.red()) > 6 || qAbs(c.green() - base.green()) > 6
                    || qAbs(c.blue() - base.blue()) > 6)
                    blended = true;
            }
        }
        QVERIFY2(blended, "unselected icon tile not painted over Base");
    }

    const DesignTokens::RowMetrics metrics =
        DesignTokens::rowMetrics(DesignTokens::RowPaddingComfortable);
    QCOMPARE(metrics.contentLeft(0), metrics.margin + metrics.tileSize + metrics.margin);
    const int rowHeight = metrics.sizeHint(QFontMetrics(preview.font()), 0).height();
    const int hintHeight = QFontMetrics(QFont(preview.font())).height();
    QVERIFY(preview.sizeHint().height() >= DesignTokens::SpaceM * 2 + rowHeight * 2);
    QVERIFY(hintHeight > 0);
    // Sample rows stay readable by derivation, on the live palette too.
    QVERIFY(TextAppearance::contrastRatio(DesignTokens::rowAccent(pal),
                                          pal.color(QPalette::Highlight))
            >= TextAppearance::kTextContrastRatio);
    preview.close();
}

void TestUiDesign::densityFloorsKeepTouchTargets()
{
    // U5: compact rows stay tappable, spacious rows stay roomy.
    QCOMPARE(DesignTokens::rowMinHeightForDensity(QStringLiteral("compact")),
             DesignTokens::TouchTargetCompact);
    QCOMPARE(DesignTokens::rowMinHeightForDensity(QStringLiteral("comfortable")), 40);
    QCOMPARE(DesignTokens::rowMinHeightForDensity(QStringLiteral("spacious")), 48);
    QCOMPARE(DesignTokens::rowMinHeightForDensity(QStringLiteral("nonsense")), 40);

    const QFontMetrics metrics(QApplication::font());
    // The floor only bites when the font is small: at the default size the
    // delegate formula already clears 40 px, but it must never go below the
    // floor even for a tiny font.
    QVERIFY(DesignTokens::rowHeightForDensity(metrics, QStringLiteral("comfortable")) >= 40);
    QVERIFY(DesignTokens::rowHeightForDensity(metrics, QStringLiteral("compact"))
            >= DesignTokens::TouchTargetCompact);
    QVERIFY(DesignTokens::rowHeightForDensity(metrics, QStringLiteral("spacious")) >= 48);
    const QFont tiny = TextAppearance::withFontPointDelta(QApplication::font(), -2);
    const QFontMetrics tinyMetrics(tiny);
    QVERIFY(DesignTokens::rowHeightForDensity(tinyMetrics, QStringLiteral("compact"))
            >= DesignTokens::TouchTargetCompact);
    // WCAG 2.5.8 target-spacing floor is the loosest bound in the tree.
    QVERIFY(DesignTokens::TouchTargetMin <= DesignTokens::TouchTargetCompact);
    QVERIFY(DesignTokens::TouchTargetCompact <= DesignTokens::TouchTargetFull);
}

void TestUiDesign::timelineHeightFollowsTheFont()
{
    // U5: no fixed 48 px — the strip grows with the UI font, floor at 44 px.
    const QFontMetrics metrics(QApplication::font());
    const int height = DesignTokens::timelineHeightForFont(metrics);
    QVERIFY(height >= 44);
    QCOMPARE(height, qMax(44, qRound(metrics.height() * 2.6)));
    const QFont bigger = TextAppearance::withFontPointDelta(QApplication::font(), 6);
    QVERIFY(DesignTokens::timelineHeightForFont(QFontMetrics(bigger)) >= height);
    const QFont tiny = TextAppearance::withFontPointDelta(QApplication::font(), -2);
    QVERIFY(DesignTokens::timelineHeightForFont(QFontMetrics(tiny)) >= 44);
}

void TestUiDesign::popupElevationAndShadowAreShared()
{
    // U4: one elevation language — popups sit above cards, cards above flat.
    QVERIFY(DesignTokens::ElevationPopupBlur > DesignTokens::ElevationCardBlur);
    QVERIFY(DesignTokens::ElevationPopupOffsetY >= DesignTokens::ElevationCardOffsetY);
    QCOMPARE(DesignTokens::ShadowAlpha, 140);
    QVERIFY(DesignTokens::MotionDrawerMs <= DesignTokens::MotionDurationMs);
    QVERIFY(DesignTokens::MotionChipMs <= DesignTokens::MotionDurationMs);
    QVERIFY(DesignTokens::MotionToastMs <= DesignTokens::MotionDurationMs);
    // Toasts dismiss on their own and never exceed the max width.
    QVERIFY(DesignTokens::ToastDurationMs >= 1000);
    QVERIFY(DesignTokens::ToastMaxWidth >= 320);
}

void TestUiDesign::searchFieldMeetsTheTouchFloor()
{
    // U5: the search field is at least the compact touch target tall.
    QLineEdit field;
    UiHelpers::styleSearchField(&field);
    QVERIFY(field.minimumHeight() >= DesignTokens::TouchTargetCompact);
    // Chips clear the same floor (close button 24 + vertical padding).
    QVERIFY(DesignTokens::ChipCloseSize + 2 * DesignTokens::ChipPaddingV
            >= DesignTokens::TouchTargetCompact);
}

void TestUiDesign::helpersBuildWithoutFixedPixels()
{
    // U4/U13: shared components construct offscreen and stay font-relative.
    // Sweep pins: values that used to be literals at their call sites now
    // resolve through DesignTokens, with identical pixel values.
    QCOMPARE(DesignTokens::PreviewMinWidth, 260);
    QCOMPARE(DesignTokens::AppFilterWideMinWidth, 140);
    QCOMPARE(DesignTokens::IconS, 16);
    QCOMPARE(DesignTokens::SpaceS, 8);
    QCOMPARE(DesignTokens::radiusS(), 2);
    QWidget parent;
    bool closed = false;
    QWidget *chip = UiHelpers::makeChip(QStringLiteral("type:text"), QStringLiteral("Type filter"),
                                        &parent, [&closed] { closed = true; });
    QVERIFY(chip);
    QVERIFY(chip->minimumHeight() >= DesignTokens::TouchTargetCompact);
    QVERIFY(!chip->accessibleName().isEmpty());
    QList<QPushButton *> buttons = chip->findChildren<QPushButton *>();
    QVERIFY(!buttons.isEmpty());
    QVERIFY(buttons.first()->minimumHeight() >= 0); // close affordance exists
    QVERIFY(!closed);

    QWidget *empty =
        UiHelpers::makeEmptyState(QStringLiteral("edit-copy"), QStringLiteral("No entries yet"),
                                  QStringLiteral("Copy something first"), &parent,
                                  QStringLiteral("Clear filters"), [] {});
    QVERIFY(empty);
    QVERIFY(!empty->findChildren<QPushButton *>().isEmpty());

    QWidget *toast = UiHelpers::makeToast(QStringLiteral("Entry deleted"), &parent,
                                          QStringLiteral("Undo"), [] {});
    QVERIFY(toast);
    QVERIFY(toast->maximumWidth() <= DesignTokens::ToastMaxWidth
            || toast->maximumWidth() == DesignTokens::ToastMaxWidth);
    QVERIFY(!toast->accessibleName().isEmpty());
    toast->deleteLater();

    // Motion honors the Reduce motion switch.
    UiHelpers::setReduceMotion(true);
    QWidget probe;
    UiHelpers::animate(&probe, UiHelpers::MotionKind::SlideUp);
    QCOMPARE(probe.windowOpacity(), 1.0);
    UiHelpers::setReduceMotion(false);
}

void TestUiDesign::motionDurationsFollowDesignTokens()
{
    // U12: one animate() entry, durations from the tokens, capped at 120 ms.
    UiHelpers::setReduceMotion(false);
    QVERIFY(DesignTokens::MotionDrawerMs <= DesignTokens::MotionDurationMs);
    QVERIFY(DesignTokens::MotionChipMs <= DesignTokens::MotionDurationMs);
    QVERIFY(DesignTokens::MotionToastMs <= DesignTokens::MotionDurationMs);
    struct Case {
        UiHelpers::MotionKind kind;
        int expectedMs;
    };
    const QVector<Case> cases = {
        {UiHelpers::MotionKind::Fade, DesignTokens::MotionDurationMs},
        {UiHelpers::MotionKind::Chip, DesignTokens::MotionChipMs},
        {UiHelpers::MotionKind::SlideUp, DesignTokens::MotionToastMs},
        {UiHelpers::MotionKind::SlideSide, DesignTokens::MotionDrawerMs},
    };
    for (const Case &c : cases) {
        QWidget widget;
        widget.resize(120, 40);
        widget.move(50, 50);
        widget.show();
        QTest::qWait(10);
        UiHelpers::animate(&widget, c.kind);
        const QList<QPropertyAnimation *> animations =
            widget.findChildren<QPropertyAnimation *>();
        QVERIFY2(!animations.isEmpty(), "animate() started no property animations");
        for (QPropertyAnimation *animation : animations)
            QCOMPARE(animation->duration(), c.expectedMs);
        QTest::qWait(250); // let the 80–120 ms run finish before the next case
        widget.hide();
    }
    UiHelpers::setReduceMotion(false);
}

void TestUiDesign::motionReduceSkipsAllKinds()
{
    // U12: Reduce motion skips every kind — final state, no new animations.
    UiHelpers::setReduceMotion(true);
    const QVector<UiHelpers::MotionKind> kinds = {
        UiHelpers::MotionKind::Fade,
        UiHelpers::MotionKind::Chip,
        UiHelpers::MotionKind::SlideUp,
        UiHelpers::MotionKind::SlideSide,
    };
    for (UiHelpers::MotionKind kind : kinds) {
        QWidget widget;
        widget.resize(120, 40);
        widget.move(60, 60);
        widget.show();
        QTest::qWait(10);
        const QPoint posBefore = widget.pos();
        const QRect geomBefore = widget.geometry();
        UiHelpers::animate(&widget, kind);
        QCOMPARE(widget.pos(), posBefore);
        QCOMPARE(widget.geometry(), geomBefore);
        QCOMPARE(widget.windowOpacity(), 1.0);
        QVERIFY(widget.findChildren<QPropertyAnimation *>().isEmpty());
        widget.hide();
    }
    // An existing opacity effect is left opaque, never cleared to reveal a
    // shadow-less flash (toast/popup shadows are preserved).
    QWidget parent;
    parent.resize(300, 200);
    parent.show();
    QTest::qWait(10);
    auto *child = new QWidget(&parent);
    child->resize(100, 32);
    child->move(10, 10);
    child->show();
    auto *effect = new QGraphicsOpacityEffect(child);
    effect->setOpacity(0.3);
    child->setGraphicsEffect(effect);
    const QPoint childPosBefore = child->pos();
    UiHelpers::animate(child, UiHelpers::MotionKind::Chip);
    QCOMPARE(child->pos(), childPosBefore);
    QCOMPARE(effect->opacity(), 1.0);
    UiHelpers::setReduceMotion(false);
}

void TestUiDesign::motionChipFadesAndScales()
{
    // U12: chips fade via an opacity effect (windowOpacity is a no-op for them)
    // plus a layout-safe geometry pulse that ends back on the row geometry.
    UiHelpers::setReduceMotion(false);
    QWidget parent;
    parent.resize(400, 200);
    parent.show();
    QTest::qWait(20);
    QWidget *chip = UiHelpers::makeChip(QStringLiteral("type:text"),
                                        QStringLiteral("Type filter"), &parent, [] {});
    QVERIFY(chip);
    chip->resize(140, 32);
    chip->move(20, 20);
    chip->show();
    QTest::qWait(20);
    const QRect before = chip->geometry();
    QVERIFY(before.width() > 0);
    UiHelpers::animate(chip, UiHelpers::MotionKind::Chip);
    auto *effect = qobject_cast<QGraphicsOpacityEffect *>(chip->graphicsEffect());
    QVERIFY(effect);
    QCOMPARE(effect->opacity(), 0.0);
    QVERIFY(chip->geometry().width() <= before.width());
    QVERIFY(chip->geometry().height() <= before.height());
    QTest::qWait(250);
    QCOMPARE(effect->opacity(), 1.0);
    QCOMPARE(chip->geometry(), before);
}

void TestUiDesign::motionToastSlidesUp()
{
    // U12: toast windows rise 16 px while fading over the toast duration.
    UiHelpers::setReduceMotion(false);
    QWidget toast(nullptr, Qt::ToolTip);
    toast.resize(220, 60);
    toast.move(100, 100);
    toast.show();
    QTest::qWait(20);
    const QPoint end = toast.pos();
    UiHelpers::animate(&toast, UiHelpers::MotionKind::SlideUp);
    QCOMPARE(toast.windowOpacity(), 0.0);
    QCOMPARE(toast.pos(), end + QPoint(0, 2 * DesignTokens::SpaceM));
    QTest::qWait(300);
    QCOMPARE(toast.pos(), end);
    QCOMPARE(toast.windowOpacity(), 1.0);
}

void TestUiDesign::motionDrawerSlidesSide()
{
    // U12: docked drawers slide from the side while fading over 80 ms; the
    // slide ends back on the layout position so the dock is stable.
    UiHelpers::setReduceMotion(false);
    QWidget parent;
    parent.resize(500, 400);
    parent.show();
    QTest::qWait(20);
    QWidget dock(&parent);
    dock.resize(300, 80);
    dock.move(50, 250);
    dock.show();
    QTest::qWait(20);
    const QPoint end = dock.pos();
    UiHelpers::animate(&dock, UiHelpers::MotionKind::SlideSide);
    auto *effect = qobject_cast<QGraphicsOpacityEffect *>(dock.graphicsEffect());
    QVERIFY(effect);
    QCOMPARE(effect->opacity(), 0.0);
    QCOMPARE(dock.pos(), end + QPoint(2 * DesignTokens::SpaceL, 0));
    QTest::qWait(300);
    QCOMPARE(dock.pos(), end);
    QCOMPARE(effect->opacity(), 1.0);
}

void TestUiDesign::emptyStateActionFiresOnClick()
{
    // U13: every empty/error state is icon + title + one action — and the
    // action stays clickable under the click-through overlay attribute the
    // list, dock and snippet views use on the state widget.
    QWidget window;
    window.resize(360, 200);
    bool fired = false;
    QWidget *state = UiHelpers::makeEmptyState(
        QStringLiteral("edit-paste"), QStringLiteral("No entries yet"),
        QStringLiteral("Copy something first."), &window, QStringLiteral("Clear filters"),
        [&fired] { fired = true; });
    QVERIFY(state);
    state->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    state->setGeometry(window.rect());
    window.show();
    QTest::qWait(20);
    const QList<QPushButton *> buttons = state->findChildren<QPushButton *>();
    QCOMPARE(buttons.size(), 1);
    QVERIFY(buttons.first()->isVisible());
    QTest::mouseClick(buttons.first(), Qt::LeftButton);
    QVERIFY(fired);
}

void TestUiDesign::ocrMetaSuffixCoversAvailability()
{
    // U13 OCR-missing: stored text always shows; otherwise the footer names
    // the state — a processing note when tesseract exists, an install hint
    // when it does not. Pure helper, so no PATH dependency in tests.
    const QString withText =
        UiHelpers::ocrMetaSuffix(true, QStringLiteral("hello"), true);
    QVERIFY(withText.contains(QStringLiteral("hello")));
    // Stored text wins even without a blob or tesseract.
    QVERIFY(UiHelpers::ocrMetaSuffix(false, QStringLiteral("hello"), false)
                .contains(QStringLiteral("hello")));
    // Nothing stored and no blob: no footer line at all.
    QVERIFY(UiHelpers::ocrMetaSuffix(false, {}, true).isEmpty());
    // Blob awaiting OCR: processing note when tesseract exists...
    const QString pending = UiHelpers::ocrMetaSuffix(true, {}, true);
    QVERIFY(pending.contains(QStringLiteral("processing")));
    // ...install hint when it does not.
    const QString missing = UiHelpers::ocrMetaSuffix(true, {}, false);
    QVERIFY(missing.contains(QStringLiteral("tesseract")));
    QVERIFY(missing != pending);
}

void TestUiDesign::groupsEmptyStateOffersNewGroup()
{
    // U13 group-empty: the overlay carries a New-group action and hides once
    // a group exists (model signals drive the same updateEmptyState path).
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    StorageManager storage(dir.filePath(QStringLiteral("groups-empty.db")));
    BookmarkManager bookmarks(storage.database());
    GroupsDock dock(&bookmarks);
    dock.resize(280, 400);
    dock.show();
    QTest::qWait(100);
    QPushButton *action = nullptr;
    for (QPushButton *button : dock.findChildren<QPushButton *>()) {
        if (button->text() == QStringLiteral("New group"))
            action = button;
    }
    QVERIFY2(action != nullptr, "group-empty state has no New group action");
    QVERIFY(action->isVisible());
    // Empty pencil: no filter to reset, and Edit/Delete have no target yet.
    auto *showAll = dock.findChild<QPushButton *>(QStringLiteral("showAllEntriesButton"));
    QVERIFY(showAll);
    QVERIFY(!showAll->isVisible());
    auto *edit = dock.findChild<QAction *>(QStringLiteral("editGroupAction"));
    auto *remove = dock.findChild<QAction *>(QStringLiteral("deleteGroupAction"));
    QVERIFY(edit && !edit->isEnabled());
    QVERIFY(remove && !remove->isEnabled());

    QVERIFY(bookmarks.createGroup(QStringLiteral("Work")) != 0);
    QTest::qWait(100);
    QVERIFY(!action->isVisible());
    QVERIFY(showAll->isVisible());

    // The count is painted by the row delegate, so a grab must render cleanly
    // with a group row present.
    auto *tree = dock.findChild<QTreeView *>();
    QVERIFY(tree);
    const QModelIndex first = tree->model()->index(0, 0);
    QVERIFY(first.isValid());
    QCOMPARE(first.data(GroupTreeModel::EntryCountRole).toInt(), 0);
    QCOMPARE(first.data(GroupTreeModel::NameRole).toString(), QStringLiteral("Work"));
    QVERIFY(!dock.grab().isNull());

    // A selected group turns both actions back on.
    tree->setCurrentIndex(first);
    QTest::qWait(20);
    QVERIFY(edit->isEnabled());
    QVERIFY(remove->isEnabled());
}

void TestUiDesign::settingQueryMatchingRequiresAllTokens()
{
    // U14 search: order-free, case-insensitive, every token must occur.
    const QStringList texts{QStringLiteral("Backup folder daily JSON"),
                            QStringLiteral("Restore from file")};
    QVERIFY(UiHelpers::settingQueryMatches(texts, QStringLiteral("backup")));
    QVERIFY(UiHelpers::settingQueryMatches(texts, QStringLiteral("daily backup")));
    QVERIFY(UiHelpers::settingQueryMatches(texts, QStringLiteral("BACKUP")));
    QVERIFY(UiHelpers::settingQueryMatches(texts, QStringLiteral("  backup   daily  ")));
    QVERIFY(!UiHelpers::settingQueryMatches(texts, QStringLiteral("backup missing")));
    QVERIFY(!UiHelpers::settingQueryMatches(texts, QStringLiteral("tesseract")));
    QVERIFY(UiHelpers::settingQueryMatches(texts, QString())); // empty shows all
}

void TestUiDesign::settingTextHarvestFindsControlTexts()
{
    // U14 search harvest: labels, buttons, group titles, placeholders and
    // tooltips — HTML stripped so tags never match.
    QWidget page;
    auto *pageLayout = new QVBoxLayout(&page);
    auto *box = new QGroupBox(QStringLiteral("OCR — image text"), &page);
    pageLayout->addWidget(box);
    auto *layout = new QVBoxLayout(box);
    auto *label = new QLabel(QStringLiteral(R"(Install <code>tesseract</code> first)"), box);
    layout->addWidget(label);
    auto *check = new QCheckBox(QStringLiteral("Enable OCR"), box);
    layout->addWidget(check);
    auto *button = new QPushButton(QStringLiteral("Check now"), box);
    button->setToolTip(QStringLiteral("Probe the PATH"));
    layout->addWidget(button);
    auto *edit = new QLineEdit(box);
    edit->setPlaceholderText(QStringLiteral("Language code"));
    layout->addWidget(edit);

    const QStringList texts = UiHelpers::collectSettingTexts(&page);
    QVERIFY(texts.contains(QStringLiteral("OCR — image text")));
    QVERIFY(texts.contains(QStringLiteral("Install tesseract first"))); // tags stripped
    QVERIFY(!texts.contains(QStringLiteral("Install <code>tesseract</code> first")));
    QVERIFY(texts.contains(QStringLiteral("Enable OCR")));
    QVERIFY(texts.contains(QStringLiteral("Check now")));
    QVERIFY(texts.contains(QStringLiteral("Probe the PATH")));
    QVERIFY(texts.contains(QStringLiteral("Language code")));
    QVERIFY(UiHelpers::collectSettingTexts(nullptr).isEmpty());
}

void TestUiDesign::firstSettingMatchRowFindsFirstHit()
{
    // U14 search filtering: first matching page wins; empty/none give -1.
    const QList<QStringList> pages{
        QStringList{QStringLiteral("General theme")},
        QStringList{QStringLiteral("Storage backup folder")},
        QStringList{QStringLiteral("Diagnostics backup log")},
    };
    QCOMPARE(UiHelpers::firstSettingMatchRow(pages, QStringLiteral("backup")), 1);
    QCOMPARE(UiHelpers::firstSettingMatchRow(pages, QStringLiteral("theme")), 0);
    QCOMPARE(UiHelpers::firstSettingMatchRow(pages, QStringLiteral("missing")), -1);
    QCOMPARE(UiHelpers::firstSettingMatchRow(pages, QString()), -1);
    QCOMPARE(UiHelpers::firstSettingMatchRow(pages, QStringLiteral("   ")), -1);
    QCOMPARE(UiHelpers::firstSettingMatchRow({}, QStringLiteral("backup")), -1);
}

void TestUiDesign::settingsNarrowLayoutFollowsToken()
{
    // U14 responsive narrow: the collapse decision is one token, pinned like
    // the shell breakpoints above.
    QVERIFY(DesignTokens::SettingsSidebarCollapseWidth < DesignTokens::BreakpointNarrow);
    QVERIFY(DesignTokens::settingsNarrowLayoutForWidth(0));
    QVERIFY(DesignTokens::settingsNarrowLayoutForWidth(
        DesignTokens::SettingsSidebarCollapseWidth - 1));
    QVERIFY(!DesignTokens::settingsNarrowLayoutForWidth(
        DesignTokens::SettingsSidebarCollapseWidth));
    QVERIFY(!DesignTokens::settingsNarrowLayoutForWidth(4000));
}

void TestUiDesign::sidebarModeSwitchesDirectionAndFlow()
{
    // U14 responsive narrow: the shared helper turns the vertical sidebar
    // into a horizontal top strip and back, releasing the width clamp in
    // narrow mode and restoring it in wide mode. Idempotent.
    QWidget window;
    auto *content = new QHBoxLayout(&window);
    auto *sidebar = new QListWidget(&window);
    sidebar->setViewMode(QListView::ListMode);
    for (int i = 0; i < 3; ++i)
        new QListWidgetItem(QStringLiteral("Page %1").arg(i), sidebar);
    auto *stack = new QStackedWidget(&window);
    content->addWidget(sidebar);
    content->addWidget(stack, 1);

    UiHelpers::applySidebarMode(sidebar, content, true, 200);
    QCOMPARE(content->direction(), QBoxLayout::TopToBottom);
    QCOMPARE(sidebar->flow(), QListView::LeftToRight);
    QCOMPARE(sidebar->horizontalScrollBarPolicy(), Qt::ScrollBarAsNeeded);
    QCOMPARE(sidebar->verticalScrollBarPolicy(), Qt::ScrollBarAlwaysOff);
    QVERIFY(sidebar->maximumWidth() > 600); // 200 px clamp released
    QVERIFY(sidebar->minimumHeight() > 0); // one strip row tall

    UiHelpers::applySidebarMode(sidebar, content, false, 200);
    QCOMPARE(content->direction(), QBoxLayout::LeftToRight);
    QCOMPARE(sidebar->flow(), QListView::TopToBottom);
    QCOMPARE(sidebar->horizontalScrollBarPolicy(), Qt::ScrollBarAlwaysOff);
    QCOMPARE(sidebar->minimumWidth(), 200);
    QCOMPARE(sidebar->maximumWidth(), 200);

    // Re-applying the same mode is a no-op (resize churn is harmless).
    UiHelpers::applySidebarMode(sidebar, content, false, 200);
    QCOMPARE(content->direction(), QBoxLayout::LeftToRight);
    QCOMPARE(sidebar->flow(), QListView::TopToBottom);
    QCOMPARE(sidebar->maximumWidth(), 200);
}

namespace {
// Anchor timeline fixtures at local noon of N days back so the day bucketing
// (today/yesterday) cannot straddle midnight: a run in the 00:00–01:00 window
// would otherwise place a now-1h record in yesterday and flake the asserts.
qint64 dayRecordMs(int daysBack)
{
    return QDate::currentDate()
        .startOfDay()
        .addSecs(12 * 3600)
        .addDays(-daysBack)
        .toMSecsSinceEpoch();
}

// One history row for the timeline keyboard/AT tests below.
ClipboardRecord makeTimelineRecord(const QByteArray &hash, qint64 timestamp)
{
    ClipboardRecord record;
    record.type = ContentType::Text;
    record.hash = hash;
    record.textData = QString::fromLatin1(hash);
    record.preview = record.textData;
    record.sizeBytes = record.textData.size();
    record.timestamp = timestamp;
    record.sourceApp = QStringLiteral("tester");
    return record;
}
} // namespace

void TestUiDesign::timelineKeyboardMovesAndActivates()
{
    // U10: arrows move the day cursor from today, Enter filters, Esc clears.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    StorageManager storage(dir.filePath(QStringLiteral("timeline-keys.db")));
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QVERIFY(storage.insertOrUpdate(makeTimelineRecord(QByteArrayLiteral("tk-today"),
                                                      dayRecordMs(0)))
            != 0);
    QVERIFY(storage.insertOrUpdate(makeTimelineRecord(QByteArrayLiteral("tk-yesterday"),
                                                      dayRecordMs(1)))
            != 0);
    TimelineStrip strip(&storage);
    strip.resize(400, 60);
    strip.show();
    QTest::qWait(20);
    strip.setFocus(Qt::OtherFocusReason);
    QTest::qWait(20);

    QSignalSpy selected(&strip, &TimelineStrip::daySelected);
    QTest::keyClick(&strip, Qt::Key_Left); // today (13) -> yesterday (12)
    QCOMPARE(strip.focusedBar(), 12);
    QTest::keyClick(&strip, Qt::Key_Right);
    QCOMPARE(strip.focusedBar(), 13);
    QTest::keyClick(&strip, Qt::Key_Home);
    QCOMPARE(strip.focusedBar(), 0);
    QTest::keyClick(&strip, Qt::Key_End);
    QCOMPARE(strip.focusedBar(), 13);
    // Empty bars clear like a click outside does (bar 0 is 13 days back).
    QTest::keyClick(&strip, Qt::Key_Home);
    QTest::keyClick(&strip, Qt::Key_Enter);
    QCOMPARE(strip.selectedBar(), -1);
    QCOMPARE(selected.count(), 1);
    QCOMPARE(selected.at(0).at(0).toLongLong(), qint64(0));
    // Today has an entry: Enter filters by its range.
    QTest::keyClick(&strip, Qt::Key_End);
    QTest::keyClick(&strip, Qt::Key_Enter);
    QCOMPARE(strip.selectedBar(), 13);
    QCOMPARE(selected.count(), 2);
    const qint64 from = selected.at(1).at(0).toLongLong();
    const qint64 to = selected.at(1).at(1).toLongLong();
    QVERIFY(from <= now && now <= to);
    QCOMPARE(to - from, qint64(86400000 - 1));
    QTest::keyClick(&strip, Qt::Key_Escape);
    QCOMPARE(strip.selectedBar(), -1);
    QCOMPARE(selected.count(), 3);
    // The focus ring paints without warnings or crashes.
    strip.grab();
}

void TestUiDesign::safeHtmlViewRefusesLocalResources()
{
    SafeHtmlView view;
    QVERIFY(!view.openLinks());
    QVERIFY(!view.openExternalLinks());

    // Copied HTML must not pull local files through QTextDocument resources.
    QVariant fileImage;
    QMetaObject::invokeMethod(&view, "loadResource", Q_RETURN_ARG(QVariant, fileImage),
                              Q_ARG(int, QTextDocument::ImageResource),
                              Q_ARG(QUrl, QUrl::fromLocalFile(QStringLiteral("/etc/hostname"))));
    QVERIFY(!fileImage.isValid());

    QVariant relativeImage;
    QMetaObject::invokeMethod(&view, "loadResource", Q_RETURN_ARG(QVariant, relativeImage),
                              Q_ARG(int, QTextDocument::ImageResource),
                              Q_ARG(QUrl, QUrl(QStringLiteral("../../secret.png"))));
    QVERIFY(!relativeImage.isValid());
}

void TestUiDesign::timelineAccessibleNamesBars()
{
    // U10: every bar exposes ListItem role + "N entries, Day" name + press.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    StorageManager storage(dir.filePath(QStringLiteral("timeline-at.db")));
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QVERIFY(storage.insertOrUpdate(makeTimelineRecord(QByteArrayLiteral("ta-today"), now)) != 0);
    TimelineStrip strip(&storage);
    strip.resize(400, 60);
    strip.show();
    QTest::qWait(20);

    QAccessibleInterface *iface = QAccessible::queryAccessibleInterface(&strip);
    QVERIFY(iface);
    QCOMPARE(iface->role(), QAccessible::List);
    QCOMPARE(iface->childCount(), 14);
    QVERIFY(iface->child(-1) == nullptr);
    QVERIFY(iface->child(14) == nullptr);
    QAccessibleInterface *today = iface->child(13);
    QVERIFY(today);
    QCOMPARE(today->role(), QAccessible::ListItem);
    const QString name = today->text(QAccessible::Name);
    QVERIFY2(name.contains(QStringLiteral("Today")), qPrintable(name));
    QVERIFY2(name.contains(QLatin1Char('1')), qPrintable(name)); // one entry
    QVERIFY(!today->text(QAccessible::Description).isEmpty());
    QVERIFY(today->childCount() == 0);
    QCOMPARE(iface->indexOfChild(today), 13);
    // Press activates the bar exactly like Enter (today has an entry).
    QSignalSpy selected(&strip, &TimelineStrip::daySelected);
    auto *actions = static_cast<QAccessibleActionInterface *>(
        today->interface_cast(QAccessible::ActionInterface));
    QVERIFY(actions);
    QVERIFY(actions->actionNames().contains(QAccessibleActionInterface::pressAction()));
    actions->doAction(QAccessibleActionInterface::pressAction());
    QCOMPARE(strip.selectedBar(), 13);
    QCOMPARE(selected.count(), 1);
    // Keyboard cursor drives the AT focus child.
    strip.setFocus(Qt::OtherFocusReason);
    QTest::qWait(20);
    QTest::keyClick(&strip, Qt::Key_Left);
    QAccessibleInterface *focused = iface->focusChild();
    QVERIFY(focused);
    QCOMPARE(iface->indexOfChild(focused), 12);
}

void TestUiDesign::timelineCollapsesBelowItsWidth()
{
    // R1: under TimelineCollapseWidth the strip hides behind a toggle instead
    // of squeezing 14 bars into nothing; the collapse point sits in Narrow.
    QCOMPARE(DesignTokens::shellModeForWidth(DesignTokens::TimelineCollapseWidth - 1),
             DesignTokens::ShellMode::Narrow);
    QCOMPARE(DesignTokens::shellModeForWidth(DesignTokens::TimelineCollapseWidth),
             DesignTokens::ShellMode::Narrow);
    // The collapsed strip still lays out without crashing (bars at min width).
    const DesignTokens::TimelineGeometry geometry = DesignTokens::timelineGeometry(
        QSize(DesignTokens::TimelineCollapseWidth - 100, 48), 14, 12);
    QVERIFY(geometry.barWidth >= DesignTokens::TimelineMinBarWidth);
}

void TestUiDesign::timelineDayOptionsFeedNarrowCombo()
{
    // U10 narrow-combo variant: days with entries as labeled ranges that the
    // condensed combo drives with click-identical toggle semantics.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    StorageManager storage(dir.filePath(QStringLiteral("timeline-options.db")));
    QVERIFY(storage.insertOrUpdate(makeTimelineRecord(QByteArrayLiteral("do-today"),
                                                      dayRecordMs(0)))
            != 0);
    QVERIFY(storage.insertOrUpdate(makeTimelineRecord(QByteArrayLiteral("do-yesterday"),
                                                      dayRecordMs(1)))
            != 0);
    TimelineStrip strip(&storage);
    strip.resize(400, 60);
    strip.show();
    QTest::qWait(20);

    const QVector<TimelineStrip::DayOption> options = strip.dayOptions();
    QCOMPARE(options.size(), 2); // empty days stay out of the combo
    QCOMPARE(options.at(0).label, QStringLiteral("Yest."));
    QCOMPARE(options.at(0).count, 1);
    QCOMPARE(options.at(1).label, QStringLiteral("Today"));
    QCOMPARE(options.at(1).count, 1);
    for (const auto &option : options) {
        QVERIFY(option.fromMs > 0);
        QCOMPARE(option.toMs - option.fromMs, qint64(86400000 - 1));
    }

    // Driving the strip from a day start filters exactly like a bar click,
    // and re-driving the active day clears again.
    QSignalSpy selected(&strip, &TimelineStrip::daySelected);
    strip.selectDay(options.at(1).fromMs);
    QCOMPARE(strip.selectedBar(), 13);
    QCOMPARE(selected.count(), 1);
    QCOMPARE(selected.at(0).at(0).toLongLong(), options.at(1).fromMs);
    strip.selectDay(options.at(1).fromMs);
    QCOMPARE(strip.selectedBar(), -1);
    QCOMPARE(selected.count(), 2);
    QCOMPARE(selected.at(1).at(0).toLongLong(), qint64(0));
    // Unknown days fall through to the clear path, never to a stray filter.
    strip.selectDay(12345);
    QCOMPARE(strip.selectedBar(), -1);
    QCOMPARE(selected.count(), 3);
    QCOMPARE(strip.barDayStart(-1), qint64(0));
    QCOMPARE(strip.barDayStart(99), qint64(0));
    QVERIFY(strip.barDayStart(13) > 0);
}

void TestUiDesign::timelineSearchCountsFollowTheListQuery()
{
    // P9-25a: day bins use the same FTS membership as the history list, and
    // setFilter clears the previous counts until the deferred recount lands.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    StorageManager storage(dir.filePath(QStringLiteral("timeline-search.db")));

    auto insert = [&](const QByteArray &hash, const QString &text, qint64 timestamp) {
        ClipboardRecord record = makeTimelineRecord(hash, timestamp);
        record.textData = text;
        record.preview = text;
        record.sizeBytes = text.size();
        QVERIFY(storage.insertOrUpdate(record) != 0);
    };
    insert(QByteArrayLiteral("ts-alpha"), QStringLiteral("alpha only"), dayRecordMs(0));
    insert(QByteArrayLiteral("ts-both"), QStringLiteral("alpha beta extra"), dayRecordMs(0));
    insert(QByteArrayLiteral("ts-beta"), QStringLiteral("beta only"), dayRecordMs(1));

    TimelineStrip strip(&storage);
    QCOMPARE(strip.dayOptions().size(), 2);

    FilterSpec filter;
    filter.searchText = QStringLiteral("alpha beta");
    QSignalSpy ready(&strip, &TimelineStrip::countsChanged);
    strip.setFilter(filter);
    QCOMPARE(strip.dayOptions().size(), 0); // stale bins are not shown as current
    QTRY_COMPARE(ready.count(), 1);
    const QVector<TimelineStrip::DayOption> options = strip.dayOptions();
    QCOMPARE(options.size(), 1);
    QCOMPARE(options.at(0).label, QStringLiteral("Today"));
    QCOMPARE(options.at(0).count, 1); // AND terms, not the phrase "alpha beta"
}

void TestUiDesign::groupsOverlayDrawerFloats()
{
    // U10 groups overlay: off Wide the dock floats as a drawer (drawer width
    // follows the parent window, accessible description names the mode).
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    StorageManager storage(dir.filePath(QStringLiteral("groups-overlay.db")));
    BookmarkManager bookmarks(storage.database());
    const qint64 rootId = bookmarks.createGroup(QStringLiteral("Projects"), 0);
    const qint64 childId = bookmarks.createGroup(QStringLiteral("Nested work"), rootId);
    const qint64 grandchildId =
        bookmarks.createGroup(QStringLiteral("A deeply nested group with a long name"), childId);
    QVERIFY(rootId > 0);
    QVERIFY(childId > 0);
    QVERIFY(grandchildId > 0);
    QWidget window;
    window.resize(800, 600);
    GroupsDock dock(&bookmarks, &window, &storage);
    window.show();
    QTest::qWait(50);

    auto *tree = dock.findChild<QTreeView *>();
    QVERIFY(tree);
    QVERIFY(QScroller::hasScroller(tree->viewport()));
    QCOMPARE(tree->dragDropMode(), QAbstractItemView::DragDrop);
    QVERIFY(tree->dragEnabled());
    auto *model = qobject_cast<GroupTreeModel *>(tree->model());
    QVERIFY(model);
    const QModelIndex rootIndex = model->indexForGroup(rootId);
    const QModelIndex childIndex = model->indexForGroup(childId);
    const QModelIndex grandchildIndex = model->indexForGroup(grandchildId);
    QVERIFY(rootIndex.isValid());
    QVERIFY(childIndex.isValid());
    QVERIFY(grandchildIndex.isValid());

    QVERIFY(!tree->accessibleName().isEmpty());
    QVERIFY(!tree->accessibleDescription().isEmpty());
    tree->collapse(rootIndex);
    tree->setCurrentIndex(rootIndex);
    tree->setFocus();
    QTest::keyClick(tree, Qt::Key_Right);
    QVERIFY(tree->isExpanded(rootIndex));

    QSignalSpy keyboardSelectionSpy(&dock, &GroupsDock::groupSelected);
    QTest::keyClick(tree, Qt::Key_Down);
    QCOMPARE(tree->currentIndex(), childIndex);
    QCOMPARE(keyboardSelectionSpy.count(), 1);
    QCOMPARE(keyboardSelectionSpy.constLast().constFirst().toLongLong(), childId);
    QTest::keyClick(tree, Qt::Key_Right);
    QVERIFY(tree->isExpanded(childIndex));
    QTest::keyClick(tree, Qt::Key_Down);
    QCOMPARE(tree->currentIndex(), grandchildIndex);
    QCOMPARE(keyboardSelectionSpy.count(), 2);
    QCOMPARE(keyboardSelectionSpy.constLast().constFirst().toLongLong(), grandchildId);
    tree->setExpanded(rootIndex, true);
    tree->setExpanded(childIndex, true);

    QVERIFY(!dock.isOverlayMode());
    QVERIFY(!dock.isFloating());
    dock.setOverlayMode(true);
    QVERIFY(dock.isOverlayMode());
    QVERIFY(dock.isFloating());
    QVERIFY(!dock.accessibleDescription().isEmpty());
    QCOMPARE(dock.width(), DesignTokens::groupDrawerWidth(window.width()));
    QVERIFY(dock.width() >= DesignTokens::GroupDrawerMinWidth);
    QVERIFY(dock.width() <= DesignTokens::GroupDrawerMaxWidth);

    // Narrow host: the drawer keeps its readable floor and leaves list room.
    QCOMPARE(DesignTokens::groupDrawerWidth(320), DesignTokens::GroupDrawerMinWidth);
    QCOMPARE(DesignTokens::groupDrawerWidth(0), DesignTokens::GroupDrawerMinWidth);
    window.resize(420, 600);
    QTest::qWait(50);
    QCOMPARE(dock.width(), DesignTokens::GroupDrawerMinWidth);
    QVERIFY(dock.width() <= window.width() - DesignTokens::GroupDrawerGutter);

    // A live count change in the narrow drawer updates only the affected row.
    // The view keeps its expanded hierarchy instead of collapsing on a reset.
    QSignalSpy resetSpy(model, &QAbstractItemModel::modelReset);
    QSignalSpy changedSpy(model, &QAbstractItemModel::dataChanged);
    const qint64 entryId =
        storage.insertOrUpdate(makeSettingsProbeRecord(QByteArrayLiteral("groups-drawer-entry"),
                                                       QStringLiteral("Nested entry"),
                                                       QStringLiteral("egoboard"), 1000));
    QVERIFY(entryId > 0);
    QVERIFY(bookmarks.assignEntry(entryId, grandchildId));
    QCOMPARE(model->data(grandchildIndex, GroupTreeModel::EntryCountRole).toInt(), 1);
    tree->viewport()->repaint();
    const QImage oneEntryImage = tree->viewport()->grab().toImage();
    QVERIFY(!oneEntryImage.isNull());
    QCOMPARE(changedSpy.count(), 1);
    QCOMPARE(resetSpy.count(), 0);
    QVERIFY(tree->isExpanded(rootIndex));
    QVERIFY(tree->isExpanded(childIndex));
    QCOMPARE(changedSpy.constFirst().at(0).value<QModelIndex>(), grandchildIndex);

    const qint64 secondEntryId =
        storage.insertOrUpdate(makeSettingsProbeRecord(QByteArrayLiteral("groups-drawer-entry-2"),
                                                       QStringLiteral("Another nested entry"),
                                                       QStringLiteral("egoboard"), 1001));
    QVERIFY(secondEntryId > 0);
    QVERIFY(bookmarks.assignEntry(secondEntryId, grandchildId));
    QCOMPARE(model->data(grandchildIndex, GroupTreeModel::EntryCountRole).toInt(), 2);
    tree->viewport()->repaint();
    const QImage twoEntryImage = tree->viewport()->grab().toImage();
    QVERIFY(!twoEntryImage.isNull());
    QCOMPARE(oneEntryImage.devicePixelRatio(), twoEntryImage.devicePixelRatio());
    const QRect grandchildRow = tree->visualRect(grandchildIndex);
    QVERIFY(grandchildRow.isValid());
    const QRect logicalCountRegion(grandchildRow.right() - grandchildRow.width() / 3,
                                   grandchildRow.top(), grandchildRow.width() / 3,
                                   grandchildRow.height());
    QTransform imageScale;
    imageScale.scale(twoEntryImage.devicePixelRatio(), twoEntryImage.devicePixelRatio());
    const QRect countRegion =
        imageScale.mapRect(QRectF(logicalCountRegion)).toAlignedRect().intersected(
            twoEntryImage.rect());
    int changedPixels = 0;
    for (int y = countRegion.top(); y <= countRegion.bottom(); ++y) {
        for (int x = countRegion.left(); x <= countRegion.right(); ++x) {
            if (oneEntryImage.pixel(x, y) != twoEntryImage.pixel(x, y))
                ++changedPixels;
        }
    }
    QVERIFY2(changedPixels > 0, "the right-aligned count pill did not repaint at drawer width");
    QCOMPARE(changedSpy.count(), 2);
    QCOMPARE(resetSpy.count(), 0);
    QVERIFY(tree->isExpanded(rootIndex));

    QVERIFY(bookmarks.removeFromGroup(entryId, grandchildId));
    QVERIFY(bookmarks.removeFromGroup(secondEntryId, grandchildId));
    QCOMPARE(model->data(grandchildIndex, GroupTreeModel::EntryCountRole).toInt(), 0);
    QCOMPARE(changedSpy.count(), 4);
    QCOMPARE(resetSpy.count(), 0);
    QVERIFY(tree->isExpanded(rootIndex));

    // Widening the window moves the drawer with it even if the mode did not change.
    window.resize(900, 600);
    QTest::qWait(50);
    QCOMPARE(dock.width(), DesignTokens::groupDrawerWidth(900));

    // Idempotent: re-asserting the mode neither re-floats nor renames.
    const QString description = dock.accessibleDescription();
    dock.setOverlayMode(true);
    QVERIFY(dock.isFloating());
    QCOMPARE(dock.accessibleDescription(), description);
    dock.setOverlayMode(false);
    QVERIFY(!dock.isOverlayMode());
    QVERIFY(!dock.isFloating());
    QVERIFY(!dock.accessibleDescription().isEmpty());
}

void TestUiDesign::touchScrollGrabbedOnViewport()
{
    // §7 tail: the history list swipes on touchscreens (TouchGesture on the
    // viewport — mouse drags keep their DnD meaning). Null-safe.
    QListView view;
    QVERIFY(!QScroller::hasScroller(view.viewport()));
    UiHelpers::enableTouchScroll(&view);
    QVERIFY(QScroller::hasScroller(view.viewport()));
    UiHelpers::enableTouchScroll(nullptr); // must not crash
}

void TestUiDesign::pseudoLongExpandsGermanStyle()
{
    // §7 tail probe: German-length expansion for offscreen layout checks.
    QCOMPARE(UiHelpers::pseudoLong(QString()), QStringLiteral("[]"));
    const QString expanded = UiHelpers::pseudoLong(QStringLiteral("Paste"));
    QVERIFY(expanded.startsWith(QLatin1Char('[')));
    QVERIFY(expanded.endsWith(QLatin1Char(']')));
    QCOMPARE(expanded, QStringLiteral("[Paastee]"));
    QVERIFY(expanded.size() > QStringLiteral("Paste").size() + 2);
    // Consonants survive in order; umlauts double like plain vowels.
    QVERIFY(UiHelpers::pseudoLong(QStringLiteral("Grüße")).contains(QStringLiteral("üü")));
}

namespace {
// §7 tail: every word-wrapped label must be tall enough for its own width —
// anything shorter clips German-length text.
bool noClippedLabels(QWidget *dialog, const char *context)
{
    for (QLabel *label : dialog->findChildren<QLabel *>()) {
        if (!label->isVisible() || !label->wordWrap() || label->width() <= 0)
            continue;
        const int needed = label->heightForWidth(label->width());
        if (needed >= 0 && label->height() < needed) {
            qWarning("%s: label clips (%dx%d, needs %d): %s", context, label->width(),
                     label->height(), needed, qPrintable(label->text().left(40)));
            return false;
        }
    }
    return true;
}
} // namespace

void TestUiDesign::longTranslationsDoNotClip()
{
    // §7 tail: the tour survives German-length strings at default and narrow
    // widths without clipping a wrapped label.
    QList<FirstRunTour::Step> steps;
    for (const auto &step : FirstRunTour::defaultSteps()) {
        steps.append({step.iconName, UiHelpers::pseudoLong(step.title),
                      UiHelpers::pseudoLong(step.body), UiHelpers::pseudoLong(step.hint)});
    }
    FirstRunTour dialog(steps);
    dialog.show();
    QTest::qWait(50);
    for (int i = 0; i < dialog.stepCount(); ++i) {
        dialog.goToStep(i);
        QTest::qWait(20);
        QVERIFY(noClippedLabels(&dialog, "tour-default"));
    }
    dialog.resize(360, 300); // narrow window: wrapping absorbs the length
    QTest::qWait(50);
    for (int i = 0; i < dialog.stepCount(); ++i) {
        dialog.goToStep(i);
        QTest::qWait(20);
        QVERIFY(noClippedLabels(&dialog, "tour-narrow"));
    }
    dialog.close();
}

void TestUiDesign::screencastBlurPolicy()
{
    // R6 auto-blur truth table: sharing hides any valid payload; otherwise
    // the R2 rule stands (sensitive entries behind the privacy-blur setting).
    QVERIFY(!UiHelpers::shouldBlurPreview(false, false, false, false));
    QVERIFY(!UiHelpers::shouldBlurPreview(true, false, false, false));
    QVERIFY(!UiHelpers::shouldBlurPreview(true, true, false, false));
    QVERIFY(UiHelpers::shouldBlurPreview(true, true, true, false));
    QVERIFY(UiHelpers::shouldBlurPreview(true, false, false, true));
    QVERIFY(UiHelpers::shouldBlurPreview(true, true, false, true));
    QVERIFY(UiHelpers::shouldBlurPreview(true, false, true, true));
    QVERIFY(!UiHelpers::shouldBlurPreview(false, true, true, true));
}

void TestUiDesign::dayHeaderCoversTodayAndYesterday()
{
    // R2: day headers name today/yesterday, older days use the locale format.
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QCOMPARE(EntryDelegate::dayHeaderText(now), QStringLiteral("Today"));
    QCOMPARE(EntryDelegate::dayHeaderText(now - 86400000), QStringLiteral("Yesterday"));
    const QString older = EntryDelegate::dayHeaderText(now - 5 * 86400000);
    QVERIFY(!older.isEmpty());
    QVERIFY(older != QLatin1String("Today"));
    QVERIFY(older != QLatin1String("Yesterday"));
}

void TestUiDesign::delegateRespectsRowExtras()
{
    // R2: extras are off by default and cheap to toggle.
    EntryDelegate delegate(nullptr, nullptr);
    QVERIFY(!delegate.showEntryIndex());
    QVERIFY(!delegate.showUseCountBadge());
    delegate.setShowEntryIndex(true);
    delegate.setShowUseCountBadge(true);
    QVERIFY(delegate.showEntryIndex());
    QVERIFY(delegate.showUseCountBadge());
    delegate.setShowEntryIndex(false);
    QVERIFY(!delegate.showEntryIndex());
}

void TestUiDesign::settingsDeferredSnapshotsNeverTouchStorageOffThread()
{
    // U19: the Settings dialog snapshots sourceApps()/stats()/databasePath on
    // the owning (GUI) thread and the worker only carries those copies plus an
    // external probe — storage is never touched off-thread. The handoff below
    // is the same shape the dialog uses (QPointer guard + queued delivery on
    // qApp), driven against the real StorageManager.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    StorageManager storage(dir.filePath(QStringLiteral("settings-handoff.db")));
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QVERIFY(storage.insertOrUpdate(
                makeSettingsProbeRecord(QByteArrayLiteral("u19-a1"), QStringLiteral("alpha"),
                                        QStringLiteral("firefox"), now))
            != 0);
    QVERIFY(storage.insertOrUpdate(
                makeSettingsProbeRecord(QByteArrayLiteral("u19-a2"), QStringLiteral("beta"),
                                        QStringLiteral("konsole"), now + 1))
            != 0);

    // Snapshot on the owning thread, exactly like refreshDiagnostics does.
    const QStringList appsSnap = storage.sourceApps();
    const StorageStats statsSnap = storage.stats();
    const QString dbPathSnap = storage.databasePath();
    QCOMPARE(appsSnap.size(), 2);
    QVERIFY(appsSnap.contains(QStringLiteral("firefox")));
    QVERIFY(appsSnap.contains(QStringLiteral("konsole")));
    QCOMPARE(statsSnap.entryCount, 2);

    QThread *guiThread = QThread::currentThread();
    QObject guardHost; // stands in for the dialog; stays alive for delivery
    QPointer<QObject> guard(&guardHost);
    bool workerRanOffGui = false;
    bool delivered = false;
    QStringList deliveredApps;
    qint64 deliveredEntries = -1;
    QString deliveredPath;
    QFuture<void> future = QtConcurrent::run([guard, appsSnap, statsSnap, dbPathSnap,
                                              guiThread, &workerRanOffGui, &delivered,
                                              &deliveredApps, &deliveredEntries,
                                              &deliveredPath] {
        workerRanOffGui = (QThread::currentThread() != guiThread);
        // Only snapshots cross the thread boundary here — no storage calls.
        QMetaObject::invokeMethod(
            qApp,
            [guard, appsSnap, statsSnap, dbPathSnap, &delivered, &deliveredApps,
             &deliveredEntries, &deliveredPath] {
                if (!guard)
                    return;
                delivered = true;
                deliveredApps = appsSnap;
                deliveredEntries = statsSnap.entryCount;
                deliveredPath = dbPathSnap;
            },
            Qt::QueuedConnection);
    });
    future.waitForFinished();
    QVERIFY(workerRanOffGui); // proves the worker really ran off-thread
    for (int i = 0; i < 50 && !delivered; ++i)
        QTest::qWait(10);
    QVERIFY(delivered);
    QCOMPARE(deliveredApps, appsSnap);
    QCOMPARE(deliveredEntries, qint64(2));
    QCOMPARE(deliveredPath, dbPathSnap);

    // Empty history takes the same path: no rows, same handoff, no crash.
    StorageManager empty(dir.filePath(QStringLiteral("settings-handoff-empty.db")));
    const QStringList emptyApps = empty.sourceApps();
    const StorageStats emptyStats = empty.stats();
    QVERIFY(emptyApps.isEmpty());
    QCOMPARE(emptyStats.entryCount, 0);
    bool emptyDelivered = false;
    QFuture<void> emptyFuture = QtConcurrent::run([guard, emptyApps, emptyStats, &emptyDelivered] {
        QMetaObject::invokeMethod(
            qApp,
            [guard, emptyApps, emptyStats, &emptyDelivered] {
                if (!guard)
                    return;
                emptyDelivered = emptyApps.isEmpty() && emptyStats.entryCount == 0;
            },
            Qt::QueuedConnection);
    });
    emptyFuture.waitForFinished();
    for (int i = 0; i < 50 && !emptyDelivered; ++i)
        QTest::qWait(10);
    QVERIFY(emptyDelivered);
}

void TestUiDesign::settingsDeferredDeliverySurvivesEarlyClose()
{
    // U19: open-then-immediately-close while a deferred worker is pending. The
    // guard dies before the queued delivery runs, so the delivery must no-op
    // instead of touching a dangling dialog. Exercised with and without history.
    for (int round = 0; round < 2; ++round) {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        StorageManager storage(dir.filePath(QStringLiteral("settings-close.db")));
        if (round == 1) {
            QVERIFY(storage.insertOrUpdate(makeSettingsProbeRecord(
                        QByteArrayLiteral("u19-c1"), QStringLiteral("hello"),
                        QStringLiteral("firefox"), QDateTime::currentMSecsSinceEpoch()))
                    != 0);
        }
        const QStringList appsSnap = storage.sourceApps();
        const StorageStats statsSnap = storage.stats();
        QCOMPARE(statsSnap.entryCount, round == 1 ? qint64(1) : qint64(0));

        QPointer<QObject> guard(new QObject); // the "dialog", closed at once
        bool delivered = false;
        QFuture<void> future = QtConcurrent::run([guard, appsSnap, statsSnap, &delivered] {
            QThread::msleep(20); // widen the close race: dialog dies first
            QMetaObject::invokeMethod(
                qApp,
                [guard, &delivered] {
                    if (!guard)
                        return; // closed — must not touch the dead dialog
                    delivered = true;
                },
                Qt::QueuedConnection);
        });
        delete guard.data(); // immediate close while the worker is pending
        QVERIFY(guard.isNull());
        future.waitForFinished();
        for (int i = 0; i < 30; ++i)
            QTest::qWait(10);
        QVERIFY(!delivered); // no dangling callback fired
    }
}

void TestUiDesign::settingsRepeatedOpenCloseStressesTheHandoff()
{
    // U19: hammer the open/close race — 20 rapid snapshot+dispatch+destroy
    // cycles across populated and empty databases — then prove a live handoff
    // still completes afterwards.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    StorageManager full(dir.filePath(QStringLiteral("settings-stress-full.db")));
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (int i = 0; i < 5; ++i) {
        QVERIFY(full.insertOrUpdate(makeSettingsProbeRecord(
                    QByteArrayLiteral("u19-s") + QByteArray::number(i),
                    QStringLiteral("entry %1").arg(i),
                    i % 2 == 0 ? QStringLiteral("firefox") : QStringLiteral("konsole"),
                    now + i))
                != 0);
    }
    StorageManager empty(dir.filePath(QStringLiteral("settings-stress-empty.db")));

    QList<QFuture<void>> pending;
    for (int i = 0; i < 20; ++i) {
        StorageManager &storage = (i % 2 == 0) ? full : empty;
        const QStringList appsSnap = storage.sourceApps();
        const StorageStats statsSnap = storage.stats();
        QPointer<QObject> guard(new QObject);
        pending.append(QtConcurrent::run([guard, appsSnap, statsSnap] {
            QThread::msleep(5);
            QMetaObject::invokeMethod(
                qApp,
                [guard, appsSnap, statsSnap] {
                    if (!guard)
                        return;
                    // Live delivery would apply the snapshots; dead ones no-op.
                    Q_UNUSED(appsSnap);
                    Q_UNUSED(statsSnap);
                },
                Qt::QueuedConnection);
        }));
        delete guard.data(); // close before the worker finishes
    }
    for (QFuture<void> &future : pending)
        future.waitForFinished();
    for (int i = 0; i < 20; ++i)
        QTest::qWait(10); // let stale deliveries drain; none may crash

    // A live dialog still gets its snapshots after the storm.
    QObject liveHost;
    QPointer<QObject> liveGuard(&liveHost);
    const QStringList appsSnap = full.sourceApps();
    bool liveDelivered = false;
    QFuture<void> live = QtConcurrent::run([liveGuard, appsSnap, &liveDelivered] {
        QMetaObject::invokeMethod(
            qApp,
            [liveGuard, appsSnap, &liveDelivered] {
                if (!liveGuard)
                    return;
                liveDelivered = (appsSnap.size() == 2);
            },
            Qt::QueuedConnection);
    });
    live.waitForFinished();
    for (int i = 0; i < 50 && !liveDelivered; ++i)
        QTest::qWait(10);
    QVERIFY(liveDelivered);
}

void TestUiDesign::imageJpegEncoderRoundTripsPixels()
{
    // U17 (format choice): the app-layer encoder behind core's hook turns the
    // stored PNG into a readable JPEG of the same dimensions.
    QImage source(16, 12, QImage::Format_ARGB32);
    source.fill(QColor(0xd0, 0x20, 0x20, 0xff));
    QByteArray png;
    {
        QBuffer buffer(&png);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        QVERIFY(source.save(&buffer, "PNG"));
    }
    QString extension;
    QString error;
    const QByteArray jpeg =
        ExportImportDialogs::encodeImageForExport(png, 42, 90, &extension, &error);
    QVERIFY2(!jpeg.isEmpty(), qPrintable(error));
    QCOMPARE(extension, QStringLiteral("jpg"));
    // Real JPEG bitstream, same frame size.
    QVERIFY(jpeg.size() >= 2);
    QCOMPARE(static_cast<unsigned char>(jpeg.at(0)), 0xff);
    QCOMPARE(static_cast<unsigned char>(jpeg.at(1)), 0xd8);
    const QImage decoded = QImage::fromData(jpeg, "JPEG");
    QCOMPARE(decoded.size(), source.size());
}

void TestUiDesign::imageJpegEncoderRejectsUndecodableBlobs()
{
    // Corrupt blobs abort the run with an actionable message instead of
    // writing an empty file.
    QString extension = QStringLiteral("kept");
    QString error;
    const QByteArray out = ExportImportDialogs::encodeImageForExport(
        QByteArrayLiteral("not an image"), 7, 85, &extension, &error);
    QVERIFY(out.isEmpty());
    QVERIFY(!error.isEmpty());
    QVERIFY(error.contains(QStringLiteral("7")));
}

void TestUiDesign::imageExportDialogDefaultsToSelection()
{
    // U17: the bulk bar opens the dialog on its selection; other scopes stay
    // one click away and privacy defaults stay opt-in.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    StorageManager storage(dir.filePath(QStringLiteral("image-dialog.db")));
    BookmarkManager bookmarks(storage.database());
    ClipboardRecord record;
    record.type = ContentType::Image;
    record.hash = QByteArrayLiteral("dlg-1");
    record.blobData = QByteArrayLiteral("PNG-DATA");
    record.hasBlob = true;
    record.preview = QStringLiteral("image");
    record.timestamp = QDateTime::currentMSecsSinceEpoch();
    const qint64 id = storage.insertOrUpdate(record);
    QVERIFY(id != 0);

    ExportImportDialogs::ImageExportDialog dialog(&bookmarks, {id}, FilterSpec{}, false, nullptr);
    QCOMPARE(dialog.scope(), ExportImportDialogs::ImageExportDialog::Scope::Selection);
    QVERIFY(dialog.folder().isEmpty());
    QVERIFY(!dialog.includeSensitive());
    QVERIFY(!dialog.includeText());
    QCOMPARE(dialog.fileFormat(),
             ExportImportManager::ImageExportRequest::ImageFileFormat::Png);
    QCOMPARE(dialog.jpegQuality(), 85);
    dialog.setScope(ExportImportDialogs::ImageExportDialog::Scope::Everything);
    QCOMPARE(dialog.scope(), ExportImportDialogs::ImageExportDialog::Scope::Everything);
}

void TestUiDesign::settingsSidebarPlanGroupsNormalAndAdvanced()
{
    // Normal/Advanced split: Normal pages first, one "Advanced" header,
    // advanced pages, About last. Headers carry no page; pages cover the
    // whole builder order exactly once.
    const QVector<SettingsStructure::SidebarRow> rows = SettingsStructure::sidebarRows();
    QCOMPARE(rows.size(), 13);
    const QStringList normal{QStringLiteral("General"), QStringLiteral("Appearance"), QStringLiteral("Capture"),
                             QStringLiteral("History"), QStringLiteral("Usage"),
                             QStringLiteral("Shortcuts"), QStringLiteral("Storage")};
    for (int i = 0; i < normal.size(); ++i) {
        QVERIFY(!rows.at(i).header);
        QCOMPARE(rows.at(i).label, normal.at(i));
        QCOMPARE(rows.at(i).page, i);
        QVERIFY(!rows.at(i).iconName.isEmpty());
    }
    QVERIFY(rows.at(7).header);
    QCOMPARE(rows.at(7).label, QStringLiteral("Advanced"));
    QCOMPARE(rows.at(7).page, -1);
    const QStringList advanced{QStringLiteral("Privacy"), QStringLiteral("Search & Preview"),
                               QStringLiteral("Automation"), QStringLiteral("Diagnostics")};
    for (int i = 0; i < advanced.size(); ++i) {
        QVERIFY(!rows.at(8 + i).header);
        QCOMPARE(rows.at(8 + i).label, advanced.at(i));
        QCOMPARE(rows.at(8 + i).page, 7 + i);
    }
    QVERIFY(!rows.last().header);
    QCOMPARE(rows.last().label, QStringLiteral("About"));
    QCOMPARE(rows.last().page, 11);
}

void TestUiDesign::settingsDiagnosticsShowEffectiveFlagsAndAvailability()
{
    SettingsStructure::DiagnosticsSnapshot snapshot;
    snapshot.ftsAvailable = false;
    snapshot.captureText = true;
    snapshot.captureRichText = false;
    snapshot.captureImages = true;
    snapshot.captureFiles = false;
    snapshot.monitorPrimarySelection = true;
    snapshot.pauseOnLock = false;
    snapshot.sensitiveMode = QStringLiteral("redact");
    snapshot.privacyBlur = true;
    snapshot.expireRuleCount = 2;
    snapshot.ocrEnabled = false;
    snapshot.ocrAvailable = true;
    snapshot.ocrLanguage = QStringLiteral("eng");
    snapshot.ocrMaxChars = 4096;
    snapshot.automaticBackupsEnabled = true;
    snapshot.backupKeep = 3;
    snapshot.zipBackupsAvailable = false;
    snapshot.databaseSnapshotAvailable = true;
    snapshot.portalPasteEnabled = true;
    snapshot.portalAvailable = false;
    snapshot.pipeWireProbeBuilt = true;

    const QStringList lines = SettingsStructure::diagnosticsLines(snapshot);
    QCOMPARE(lines.size(), 7);
    QCOMPARE(lines.at(0), QStringLiteral("FTS: unavailable; searchFallback=LIKE"));
    QCOMPARE(lines.at(1), QStringLiteral("Capture: text=on rich=off image=on files=off "
                                         "primarySelection=on pauseOnLock=off"));
    QCOMPARE(lines.at(2), QStringLiteral("Privacy: sensitiveMode=redact blur=on expireRules=2"));
    QCOMPARE(lines.at(3), QStringLiteral("OCR: enabled=off availability=available language=eng "
                                         "maxChars=4096"));
    QCOMPARE(lines.at(4), QStringLiteral("Backups: automatic=on keep=3 zip=unavailable "
                                         "databaseSnapshot=available fallback=SQLite bundle"));
    QCOMPARE(lines.at(5), QStringLiteral("PortalPaste: requested=on service=unavailable "
                                         "fallback=notification"));
    QCOMPARE(lines.at(6), QStringLiteral("Screencast: PipeWire probe=compiled; detection is "
                                         "best-effort"));

    snapshot.ftsAvailable = true;
    snapshot.ftsRows = 42;
    snapshot.pipeWireProbeBuilt = false;
    const QStringList availableLines = SettingsStructure::diagnosticsLines(snapshot);
    QCOMPARE(availableLines.at(0), QStringLiteral("FTS: available rows=42"));
    QCOMPARE(availableLines.at(6), QStringLiteral("Screencast: PipeWire probe=not built; "
                                                  "detection is best-effort"));

    snapshot.ocrLanguage = QStringLiteral("eng\ninjected");
    QCOMPARE(SettingsStructure::diagnosticsLines(snapshot).at(3),
             QStringLiteral("OCR: enabled=off availability=available language=eng_injected "
                            "maxChars=4096"));
}

void TestUiDesign::settingsSidebarLabelsStayFullyReadable()
{
    // Regression: the old IconMode grid rendered ragged content-width rows
    // hugging the left edge under Breeze instead of a uniform column
    // (reproduced offscreen). The sidebar is a ListMode list now, and every
    // page label fits on one line next to its icon at the default font.
    QListWidget *sidebar = SettingsStructure::createSidebar();
    QVERIFY(sidebar);
    QCOMPARE(sidebar->viewMode(), QListView::ListMode);
    QCOMPARE(sidebar->minimumWidth(), sidebar->maximumWidth());
    QCOMPARE(sidebar->minimumWidth(), SettingsStructure::kSidebarWideWidth);
    const QFontMetrics metrics(sidebar->font());
    int widest = 0;
    for (const SettingsStructure::SidebarRow &row : SettingsStructure::sidebarRows()) {
        if (row.header)
            continue;
        widest = qMax(widest, metrics.horizontalAdvance(row.label));
    }
    const int needed = widest + sidebar->iconSize().width() + 8 + 16;
    QVERIFY2(needed <= SettingsStructure::kSidebarWideWidth,
             qPrintable(QString::number(needed)));
    SettingsStructure::populateSidebar(sidebar);
    QVERIFY(sidebar->sizeHintForColumn(0) <= SettingsStructure::kSidebarWideWidth);
    sidebar->deleteLater();
}

void TestUiDesign::settingsSidebarItemsAreLeftAligned()
{
    // ListMode rows are icon-left/label-right: the default (left) alignment
    // on every row, headers included — full-width rows on every style.
    QListWidget *sidebar = SettingsStructure::createSidebar();
    SettingsStructure::populateSidebar(sidebar);
    QCOMPARE(sidebar->count(), SettingsStructure::sidebarRows().size());
    for (int r = 0; r < sidebar->count(); ++r) {
        // Note: QListWidgetItem::textAlignment() returns int, not Qt::Alignment.
        const int alignment = sidebar->item(r)->textAlignment();
        QVERIFY2(!(alignment & Qt::AlignHCenter), qPrintable(sidebar->item(r)->text()));
    }
    sidebar->deleteLater();
}

void TestUiDesign::settingsSidebarHeaderIsASectionTitle()
{
    // The "Advanced" row is a section title, not a page: no icon, bold,
    // enabled but never selectable — never a washed-out pseudo-page.
    QListWidget *sidebar = SettingsStructure::createSidebar();
    SettingsStructure::populateSidebar(sidebar);
    const QVector<SettingsStructure::SidebarRow> rows = SettingsStructure::sidebarRows();
    QCOMPARE(sidebar->count(), rows.size());
    for (int r = 0; r < sidebar->count(); ++r) {
        QListWidgetItem *item = sidebar->item(r);
        QVERIFY2(item != nullptr, qPrintable(QString::number(r)));
        QVERIFY2(item->flags() & Qt::ItemIsEnabled, qPrintable(item->text()));
        if (rows.at(r).header) {
            QVERIFY2(!(item->flags() & Qt::ItemIsSelectable), qPrintable(item->text()));
            QVERIFY2(item->icon().isNull(), qPrintable(item->text()));
            QCOMPARE(item->font().weight(), QFont::DemiBold);
        } else {
            QVERIFY2(item->flags() & Qt::ItemIsSelectable, qPrintable(item->text()));
        }
    }
    sidebar->deleteLater();
}

void TestUiDesign::settingsSidebarFilterKeepsHeadersWithMatches()
{
    // Search filtering over the grouped plan: a page match keeps its group
    // header visible, the jump target skips headers, nothing matches nothing.
    const QVector<SettingsStructure::SidebarRow> rows = SettingsStructure::sidebarRows();
    QVector<QStringList> texts;
    for (const auto &row : rows)
        texts.append(QStringList{row.label});
    texts[9].append(QStringLiteral("OCR language code")); // Search & Preview knob

    const QVector<bool> ocrVisible =
        SettingsStructure::filterSidebarRows(texts, rows, QStringLiteral("ocr"));
    QVERIFY(ocrVisible.at(9)); // the matching page
    QVERIFY(ocrVisible.at(7)); // its group header stays
    QVERIFY(!ocrVisible.at(0)); // unrelated Normal pages hide
    QVERIFY(!ocrVisible.at(12)); // About hides too
    QCOMPARE(SettingsStructure::firstContentRow(ocrVisible, rows), 9);

    const QVector<bool> noneVisible =
        SettingsStructure::filterSidebarRows(texts, rows, QStringLiteral("zzz-no-match"));
    for (bool show : noneVisible)
        QVERIFY(!show);
    QCOMPARE(SettingsStructure::firstContentRow(noneVisible, rows), -1);

    const QVector<bool> allVisible =
        SettingsStructure::filterSidebarRows(texts, rows, QString());
    for (bool show : allVisible)
        QVERIFY(show);
    QCOMPARE(SettingsStructure::firstContentRow(allVisible, rows), 0);
}

namespace {
// One settings page with the shapes that used to force a horizontal
// scrollbar: long option labels, a label/field form row and a long hint.
QWidget *buildSettingsProbePage()
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    auto *box = new QGroupBox(UiHelpers::pseudoLong(QStringLiteral("Appearance")), page);
    auto *boxLayout = new QVBoxLayout(box);
    const QStringList options{
        QStringLiteral("Start Egoboard automatically on login (~/.config/autostart)"),
        QStringLiteral("Reduce motion (no popup fades or timeline hover transition)"),
        QStringLiteral("Paste via the Wayland portal (asks permission first)"),
        QStringLiteral("Show use-count badge in rows (0 pastes)"),
    };
    for (const QString &option : options)
        boxLayout->addWidget(new QCheckBox(UiHelpers::pseudoLong(option), box));
    auto *form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    auto *combo = new QComboBox(box);
    combo->addItem(QStringLiteral("Comfortable"));
    form->addRow(UiHelpers::pseudoLong(QStringLiteral("Entries in quick paste menu:")), combo);
    form->addRow(QString(),
                 UiHelpers::makeHint(UiHelpers::pseudoLong(
                                         QStringLiteral("Oversized images are not stored "
                                                        "(placeholder only); oversized text "
                                                        "is truncated. The default keeps the "
                                                        "database fast.")),
                                     box));
    boxLayout->addLayout(form);
    layout->addWidget(box);
    layout->addStretch(1);
    return page;
}

// Restores the application font even when a slot fails mid-way.
struct ApplicationFontRestore {
    ApplicationFontRestore()
        : font(QApplication::font())
    {
    }
    ~ApplicationFontRestore() { QApplication::setFont(font); }
    QFont font;
};
} // namespace

void TestUiDesign::settingsPagesFitWithoutHorizontalScroll()
{
    // P9-29: a settings page reflows to the viewport width. At every supported
    // width, and with text grown to 125%/150%, the page must fit without a
    // horizontal scrollbar (long option labels wrap instead).
    ApplicationFontRestore restore;
    const QFont base = QApplication::font();
    for (const qreal scale : {1.0, 1.25, 1.5}) {
        QFont font = base;
        if (base.pointSizeF() > 0.0)
            font.setPointSizeF(base.pointSizeF() * scale);
        QApplication::setFont(font);
        for (const int width : {560, 600, 800, 1366}) {
            QWidget *page = buildSettingsProbePage();
            auto *scroll = new QScrollArea;
            scroll->setWidgetResizable(true);
            scroll->setWidget(page);
            scroll->setFrameShape(QFrame::NoFrame);
            SettingsStructure::installResponsiveReflow(page);
            scroll->resize(width, 500);
            scroll->show();
            QTest::qWait(10);
            // Name the widest child so a regression points at the row, not just
            // at a pixel count.
            // Name the widest children so a regression points at the row, not
            // just at a pixel count.
            QStringList widestChildren;
            const auto children = page->findChildren<QWidget *>();
            QVector<QPair<int, QString>> widths;
            widths.reserve(children.size());
            for (QWidget *child : children) {
                widths.append({child->minimumSizeHint().width(),
                               QStringLiteral("%1 (%2)")
                                   .arg(QString::fromLatin1(child->metaObject()->className()),
                                        child->property("text").toString())});
            }
            std::sort(widths.begin(), widths.end(),
                      [](const auto &left, const auto &right) { return left.first > right.first; });
            for (int i = 0; i < qMin(3, int(widths.size())); ++i)
                widestChildren << QStringLiteral("%1 px %2")
                                      .arg(widths.at(i).first)
                                      .arg(widths.at(i).second);
            QVERIFY2(scroll->horizontalScrollBar()->maximum() == 0,
                     qPrintable(QStringLiteral("width %1 scale %2: overflow %3 px, viewport %4, "
                                               "page min %5, widest: %6")
                                    .arg(width)
                                    .arg(scale)
                                    .arg(scroll->horizontalScrollBar()->maximum())
                                    .arg(scroll->viewport()->width())
                                    .arg(page->minimumSizeHint().width())
                                    .arg(widestChildren.join(QStringLiteral("; ")))));
            scroll->deleteLater();
        }
    }
}

void TestUiDesign::settingsPageReflowWrapsAndRestoresOptionText()
{
    // The wrap is a display change only: the words stay in order, search still
    // matches them, and one-line text returns on a wider page.
    QWidget page;
    auto *layout = new QVBoxLayout(&page);
    auto *box = new QCheckBox(
        QStringLiteral("Reduce motion (no popup fades or timeline hover transition)"));
    layout->addWidget(box);
    const QString original = box->text();
    const int oneLineMinimum = box->minimumSizeHint().width();

    SettingsStructure::reflowPage(&page, 300);
    QVERIFY(box->text().contains(QLatin1Char('\n')));
    const auto words = [](const QString &text) {
        return text.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    };
    QCOMPARE(words(box->text()), words(original));
    QVERIFY(box->minimumSizeHint().width() < oneLineMinimum);
    QVERIFY(UiHelpers::settingQueryMatches(UiHelpers::collectSettingTexts(&page),
                                          QStringLiteral("popup fades")));

    SettingsStructure::reflowPage(&page, 2000);
    QCOMPARE(box->text(), original);
    QCOMPARE(box->minimumSizeHint().width(), oneLineMinimum);
}

void TestUiDesign::aboutInfoCarriesVersionCommitLicenseAndLocalNote()
{
    // Sade About: title, caller's version and commit, description + MIT + local-only.
    const SettingsStructure::AboutInfo info =
        SettingsStructure::aboutInfo(QStringLiteral("9.9-test"),
                                     QStringLiteral("abc123def456"));
    QVERIFY(!info.title.isEmpty());
    QCOMPARE(info.version, QStringLiteral("9.9-test"));
    QCOMPARE(info.gitCommit, QStringLiteral("abc123def456"));
    QCOMPARE(info.paragraphs.size(), 3);
    QVERIFY(info.paragraphs.at(0).contains(QStringLiteral("clipboard"), Qt::CaseInsensitive));
    QVERIFY(info.paragraphs.at(1).contains(QStringLiteral("MIT")));
    QVERIFY(info.paragraphs.at(2).contains(QStringLiteral("telemetry")));
}

void TestUiDesign::referenceTableAndDashboardHeightsFollowTokens()
{
    QTableWidget table(2, 2);
    UiHelpers::styleReferenceTable(&table);
    QVERIFY(table.alternatingRowColors());
    const QString sheet = table.styleSheet();
    QVERIFY(sheet.contains(QStringLiteral("palette(base)")));
    QVERIFY(sheet.contains(QStringLiteral("palette(highlight)")));
    QVERIFY(DesignTokens::DashboardActivityMinHeight > DesignTokens::TouchTargetCompact);
    QVERIFY(DesignTokens::DashboardChartMinHeight > DesignTokens::TouchTargetCompact);
    QCOMPARE(DesignTokens::DashboardActivityMinHeight, 120);
    QCOMPARE(DesignTokens::DashboardChartMinHeight, 110);
}

void TestUiDesign::filterChipEnterSpaceClearThisFilter()
{
    // Keyboard-first decision (2026-12-14): Enter and Space on the focused
    // chip run the same clear callback as the x button; other keys do not.
    // The x button stays NoFocus, so one Tab stop per chip is unchanged.
    QWidget parent;
    parent.resize(400, 120);
    parent.show();
    QTest::qWait(20);
    int clears = 0;
    QWidget *chip = UiHelpers::makeChip(QStringLiteral("type:text"), QStringLiteral("Type filter"),
                                        &parent, [&clears] { ++clears; });
    QVERIFY(chip);
    chip->show();
    chip->setFocus();
    QVERIFY(chip->hasFocus());
    QTest::keyClick(chip, Qt::Key_Return);
    QCOMPARE(clears, 1);
    QTest::keyClick(chip, Qt::Key_Enter);
    QCOMPARE(clears, 2);
    QTest::keyClick(chip, Qt::Key_Space);
    QCOMPARE(clears, 3);
    QTest::keyClick(chip, Qt::Key_A);
    QCOMPARE(clears, 3);
    const QList<QPushButton *> closeButtons = chip->findChildren<QPushButton *>();
    QVERIFY(!closeButtons.isEmpty());
    QCOMPARE(closeButtons.first()->focusPolicy(), Qt::NoFocus);
}

void TestUiDesign::commandButtonMirrorsItsAction()
{
    // The command bar is a presentation layer over QAction: the button must
    // inherit enabled/checkable/text/icon state and its style, or restyling
    // the bar could silently change what the actions do.
    QAction action(QIcon::fromTheme(QStringLiteral("edit-paste")), QStringLiteral("Paste"));
    action.setCheckable(true);
    QToolButton button;
    button.setDefaultAction(&action);
    UiHelpers::styleCommandButton(&button, false);
    QCOMPARE(button.text(), QStringLiteral("Paste"));
    QCOMPARE(button.icon().isNull(), false);
    QCOMPARE(button.isCheckable(), true);
    QCOMPARE(button.minimumHeight(), DesignTokens::commandBarHeight());

    action.setChecked(true);
    QCOMPARE(button.isChecked(), true);
    action.setChecked(false);
    QCOMPARE(button.isChecked(), false);

    action.setEnabled(false);
    QCOMPARE(button.isEnabled(), false);
    action.setEnabled(true);
    QCOMPARE(button.isEnabled(), true);

    // The icon-only toggle is a presentation choice on the same action.
    UiHelpers::styleCommandButton(&button, true);
    QCOMPARE(button.toolButtonStyle(), Qt::ToolButtonIconOnly);
    QCOMPARE(action.isChecked(), false);
}

void TestUiDesign::commandPillUsesMoreButtonPresentation()
{
    QAction action(QIcon::fromTheme(QStringLiteral("bookmarks")), QStringLiteral("Pin"));
    action.setCheckable(true);
    QToolButton button;
    button.setDefaultAction(&action);
    UiHelpers::styleCommandPillButton(&button, false);

    QCOMPARE(button.minimumHeight(), DesignTokens::commandBarHeight());
    QCOMPARE(button.iconSize(), QSize(DesignTokens::IconM, DesignTokens::IconM));
    QCOMPARE(button.toolButtonStyle(), Qt::ToolButtonTextBesideIcon);
    // Flat and native: the platform style (Breeze on Plasma) paints hover,
    // checked and focus itself, so the button carries no stylesheet.
    QCOMPARE(button.autoRaise(), true);
    QCOMPARE(button.focusPolicy(), Qt::StrongFocus);
    QVERIFY(button.styleSheet().isEmpty());

    action.setChecked(true);
    QVERIFY(button.isChecked());
    UiHelpers::styleCommandPillButton(&button, true);
    QCOMPARE(button.toolButtonStyle(), Qt::ToolButtonIconOnly);
    QVERIFY(button.isChecked());
}

void TestUiDesign::filterChipExposesAccessibleButtonAndPressAction()
{
    QWidget parent;
    parent.resize(360, 80);
    parent.show();
    int clears = 0;
    QWidget *chip = UiHelpers::makeChip(QStringLiteral("app:kate"), QStringLiteral("Source filter"),
                                        &parent, [&clears] { ++clears; });
    QVERIFY(chip);
    chip->show();
    QVERIFY(!chip->accessibleDescription().isEmpty());
    QAccessibleInterface *iface = QAccessible::queryAccessibleInterface(chip);
    QVERIFY(iface);
    QCOMPARE(iface->role(), QAccessible::Button);
    auto *action = iface->actionInterface();
    QVERIFY(action);
    QVERIFY(action->actionNames().contains(QAccessibleActionInterface::pressAction()));
    action->doAction(QAccessibleActionInterface::pressAction());
    QCOMPARE(clears, 1);
}

void TestUiDesign::settingsSidebarSkipsHeaderRowOnKeyboardNavigation()
{
    QWidget host;
    QListWidget *sidebar = SettingsStructure::createSidebar(&host);
    SettingsStructure::populateSidebar(sidebar);
    QVERIFY(!sidebar->accessibleName().isEmpty());
    QVERIFY(!sidebar->accessibleDescription().isEmpty());
    host.resize(300, 500);
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));

    const QVector<SettingsStructure::SidebarRow> plan = SettingsStructure::sidebarRows();
    int headerRow = -1;
    for (int i = 0; i < plan.size(); ++i) {
        if (plan.at(i).header) {
            headerRow = i;
            break;
        }
    }
    QVERIFY(headerRow > 0);
    QVERIFY(headerRow + 1 < sidebar->count());

    // Down across the header lands directly on the next content page.
    sidebar->setCurrentRow(headerRow - 1);
    QTest::keyClick(sidebar, Qt::Key_Down);
    QCOMPARE(sidebar->currentRow(), headerRow + 1);

    // Up across the header lands directly on the previous content page.
    QTest::keyClick(sidebar, Qt::Key_Up);
    QCOMPARE(sidebar->currentRow(), headerRow - 1);

    // Home and End land on real content rows.
    QTest::keyClick(sidebar, Qt::Key_End);
    QVERIFY(!plan.at(sidebar->currentRow()).header);
    QTest::keyClick(sidebar, Qt::Key_Home);
    QCOMPARE(sidebar->currentRow(), 0);
}

void TestUiDesign::appearancePreviewAndDialogsExposeAccessibleMetadata()
{
    AppearancePreview preview;
    QVERIFY(!preview.accessibleName().isEmpty());
    QVERIFY(!preview.accessibleDescription().isEmpty());

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    StorageManager storage(dir.filePath(QStringLiteral("dialogs-a11y.db")));
    BookmarkManager bookmarks(storage.database());
    const qint64 gid = bookmarks.createGroup(QStringLiteral("Work"));
    QVERIFY(gid > 0);

    GroupTreeModel treeModel(&bookmarks, nullptr, &storage);
    const QModelIndex groupIdx = treeModel.index(0, 0);
    QVERIFY(groupIdx.isValid());
    const QString accessibleGroup = groupIdx.data(Qt::AccessibleTextRole).toString();
    QVERIFY(accessibleGroup.contains(QStringLiteral("Work")));
    QVERIFY(accessibleGroup.contains(QStringLiteral("0")));

    ExportImportDialogs::DateRangeDialog dateDlg;
    QVERIFY(!dateDlg.accessibleName().isEmpty());

    ExportImportDialogs::ExportDialog exportDlg(&bookmarks, nullptr);
    QVERIFY(!exportDlg.accessibleName().isEmpty());
    for (QLineEdit *edit : exportDlg.findChildren<QLineEdit *>())
        QVERIFY(!edit->accessibleName().isEmpty());

    ExportImportDialogs::ImportDialog importDlg(nullptr);
    QVERIFY(!importDlg.accessibleName().isEmpty());
    for (QLineEdit *edit : importDlg.findChildren<QLineEdit *>())
        QVERIFY(!edit->accessibleName().isEmpty());

    ExportImportManager::CopyQPreview cpqPreview;
    cpqPreview.tabs = {QStringLiteral("clipboard")};
    cpqPreview.itemsPerTab.insert(QStringLiteral("clipboard"), 2);
    cpqPreview.totalItems = 2;
    ExportImportDialogs::CopyQImportDialog cpqDlg(QStringLiteral("/tmp/a.cpq"), cpqPreview, nullptr);
    QVERIFY(!cpqDlg.accessibleName().isEmpty());
    QVERIFY(!cpqDlg.findChild<QListWidget *>()->accessibleName().isEmpty());

    ExportImportDialogs::RestoreBackupDialog restoreDlg({dir.filePath(QStringLiteral("a.zip"))}, nullptr);
    QVERIFY(!restoreDlg.accessibleName().isEmpty());
    QVERIFY(!restoreDlg.findChild<QListWidget *>()->accessibleName().isEmpty());

    ExportImportDialogs::ImageExportDialog imageDlg(&bookmarks, {}, FilterSpec{}, false, nullptr);
    QVERIFY(!imageDlg.accessibleName().isEmpty());
    for (QLineEdit *edit : imageDlg.findChildren<QLineEdit *>()) {
            // QSpinBox's internal editor is a QLineEdit child; the spin box itself
            // carries the accessible name, so only real dialog edits are asserted.
            if (qobject_cast<QSpinBox *>(edit->parentWidget()))
                continue;
            QVERIFY2(!edit->accessibleName().isEmpty(), qPrintable(edit->objectName()));
        }
    for (QPushButton *btn : imageDlg.findChildren<QPushButton *>())
        QVERIFY2(btn->minimumHeight() >= DesignTokens::TouchTargetCompact,
                 qPrintable(btn->text()));
}

void TestUiDesign::sharedHairlineBarsFooterHintsAndTreesUsePaletteRoles()
{
    QWidget bar;
    bar.setObjectName(QStringLiteral("previewHeaderBar"));
    UiHelpers::styleHairlineBar(&bar);
    QVERIFY(bar.styleSheet().contains(QStringLiteral("palette(base)")));
    QVERIFY(bar.styleSheet().contains(QStringLiteral("palette(mid)")));
    QVERIFY(bar.styleSheet().contains(QStringLiteral("#previewHeaderBar")));
    QVERIFY(!bar.styleSheet().contains(QRegularExpression(QStringLiteral("#[0-9a-fA-F]{6}"))));

    QLabel footer;
    UiHelpers::styleFooterHint(&footer, DesignTokens::SpaceS);
    QVERIFY(footer.styleSheet().contains(QStringLiteral("palette(mid)")));
    QVERIFY(footer.styleSheet().contains(
        QStringLiteral("padding-top: %1px").arg(DesignTokens::SpaceS)));

    QTreeView tree;
    UiHelpers::styleQuietTree(&tree);
    QVERIFY(tree.styleSheet().contains(QStringLiteral("palette(highlight)")));
    QVERIFY(tree.styleSheet().contains(QStringLiteral("palette(highlighted-text)")));
    QVERIFY(tree.styleSheet().contains(
        QStringLiteral("padding: %1px %2px")
            .arg(DesignTokens::ItemPaddingV)
            .arg(DesignTokens::SpaceS)));
    QVERIFY(tree.styleSheet().contains(
        QStringLiteral("min-height: %1px").arg(DesignTokens::TouchTargetCompact)));
}

void TestUiDesign::lightDarkAndHighContrastPalettesKeepContrastFloors()
{
    const auto assertFloors = [](const QPalette &palette, const QString &label) {
        const QPalette readable = TextAppearance::applyOverrides(palette, {});
        QVERIFY2(TextAppearance::contrastRatio(readable.color(QPalette::Text),
                                               readable.color(QPalette::Base))
                     >= TextAppearance::kTextContrastRatio,
                 qPrintable(label));
        QVERIFY2(TextAppearance::contrastRatio(readable.color(QPalette::WindowText),
                                               readable.color(QPalette::Window))
                     >= TextAppearance::kTextContrastRatio,
                 qPrintable(label));
        QVERIFY2(TextAppearance::contrastRatio(
                     DesignTokens::previewTextColor(readable, false, true),
                     readable.color(QPalette::Base))
                     >= TextAppearance::kTextContrastRatio,
                 qPrintable(label));
        QVERIFY2(TextAppearance::contrastRatio(DesignTokens::rowAccent(readable),
                                               readable.color(QPalette::Highlight))
                     >= TextAppearance::kTextContrastRatio,
                 qPrintable(label));
        QVERIFY2(TextAppearance::contrastRatio(
                     DesignTokens::groupCountTextColor(readable, false),
                     readable.color(QPalette::Base))
                     >= TextAppearance::kTextContrastRatio,
                 qPrintable(label));
    };

    bool sawLight = false;
    bool sawDark = false;
    const QVector<Scheme> schemes = installedSchemes();
    QVERIFY2(!schemes.isEmpty(), "no KDE color schemes installed to discover");
    for (const Scheme &scheme : schemes) {
        const int lightness = scheme.palette.color(QPalette::Base).lightness();
        if (lightness >= 128)
            sawLight = true;
        else
            sawDark = true;
        assertFloors(scheme.palette, scheme.id);
    }
    QVERIFY2(sawLight, "no light installed scheme (Base lightness >= 128)");
    QVERIFY2(sawDark, "no dark installed scheme (Base lightness < 128)");

    // No high-contrast *.colors file is required on the host: a synthetic
    // black/white/yellow palette stands in for the missing optional resource.
    QPalette highContrast;
    highContrast.setColor(QPalette::Window, Qt::black);
    highContrast.setColor(QPalette::WindowText, Qt::white);
    highContrast.setColor(QPalette::Base, Qt::black);
    highContrast.setColor(QPalette::AlternateBase, QColor(20, 20, 20));
    highContrast.setColor(QPalette::Text, Qt::white);
    highContrast.setColor(QPalette::Button, Qt::black);
    highContrast.setColor(QPalette::ButtonText, Qt::white);
    highContrast.setColor(QPalette::Highlight, Qt::yellow);
    highContrast.setColor(QPalette::HighlightedText, Qt::black);
    highContrast.setColor(QPalette::Mid, QColor(80, 80, 80));
    highContrast.setColor(QPalette::PlaceholderText, QColor(180, 180, 180));
    assertFloors(highContrast, QStringLiteral("synthetic-high-contrast"));
}

void TestUiDesign::groupsTreeAndDashboardCardUseSharedSurfaces()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    StorageManager storage(dir.filePath(QStringLiteral("visual-groups.db")));
    BookmarkManager bookmarks(storage.database());
    GroupsDock dock(&bookmarks);
    auto *tree = dock.findChild<QTreeView *>();
    QVERIFY(tree);
    QTreeView expected;
    UiHelpers::styleQuietTree(&expected);
    QCOMPARE(tree->styleSheet(), expected.styleSheet());

    QVERIFY(storage.insertOrUpdate(makeSettingsProbeRecord(
                QByteArrayLiteral("visual-dash"), QStringLiteral("dashboard fixture"),
                QStringLiteral("firefox"), QDateTime::currentMSecsSinceEpoch()))
            != 0);
    DashboardPanel panel(&storage);
    auto *topApps = panel.topAppsList();
    QVERIFY(topApps);
    auto *card = qobject_cast<QFrame *>(topApps->parentWidget());
    QVERIFY(card);
    QCOMPARE(card->objectName(), QStringLiteral("surfaceFrame"));
    QVERIFY(card->styleSheet().contains(QStringLiteral("palette(base)")));
    QVERIFY(card->styleSheet().contains(QStringLiteral("palette(mid)")));
}


void TestUiDesign::dateRangeDialogSaysSoWhenReversed()
{
    // A reversed range used to be silently invalid; the dialog now shows an
    // inline warning and keeps Ok disabled until the dates are in order.
    ExportImportDialogs::DateRangeDialog dialog;
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    const QList<QDateEdit *> edits = dialog.findChildren<QDateEdit *>();
    QCOMPARE(edits.size(), 2);
    QPushButton *okButton = nullptr;
    for (QPushButton *button : dialog.findChildren<QPushButton *>()) {
        if (button->text() == QStringLiteral("OK"))
            okButton = button;
    }
    QVERIFY(okButton);

    const QDate today = QDate::currentDate();
    edits.at(0)->setDate(today); // from = today
    edits.at(1)->setDate(today.addDays(-3)); // to = before from
    QTest::qWait(20);
    QVERIFY(!okButton->isEnabled());
    QVERIFY(!dialog.range().isValid);
    QLabel *warning = nullptr;
    for (QLabel *label : dialog.findChildren<QLabel *>()) {
        if (!label->text().isEmpty())
            warning = label;
    }
    QVERIFY2(warning && warning->isVisible(), "reversed range shows an inline note");

    edits.at(1)->setDate(today.addDays(3));
    QTest::qWait(20);
    QVERIFY(okButton->isEnabled());
    QVERIFY(dialog.range().isValid);
}

void TestUiDesign::canonicalSavePathAppendsOnlyWhenMissing()
{
    QCOMPARE(ExportImportDialogs::canonicalSavePath(
                 QStringLiteral("/tmp/out"), QStringLiteral("egoboard-export.json")),
             QStringLiteral("/tmp/out.json"));
    QCOMPARE(ExportImportDialogs::canonicalSavePath(
                 QStringLiteral("/tmp/out.csv"), QStringLiteral("egoboard-export.json")),
             QStringLiteral("/tmp/out.csv"));
    // Dots in parent directories are not a file extension.
    QCOMPARE(ExportImportDialogs::canonicalSavePath(
                 QStringLiteral("/tmp/dir.with.dot/plain"), QStringLiteral("egoboard-history.csv")),
             QStringLiteral("/tmp/dir.with.dot/plain.csv"));
    QCOMPARE(ExportImportDialogs::canonicalSavePath(QString(), QStringLiteral("a.json")),
             QString());
}

QTEST_MAIN(TestUiDesign)
#include "tst_uidesign.moc"
