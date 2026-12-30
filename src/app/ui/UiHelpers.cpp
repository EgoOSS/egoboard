#include "UiHelpers.h"

#include "DesignTokens.h"
#include "../TextAppearance.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QAccessible>
#include <QAccessibleWidget>
#include <QApplication>
#include <QBoxLayout>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QDialog>
#include <QEvent>
#include <QFont>
#include <QFrame>
#include <QGroupBox>
#include <QGraphicsDropShadowEffect>
#include <QGraphicsOpacityEffect>
#include <QHash>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QPalette>
#include <QParallelAnimationGroup>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QRegularExpression>
#include <QScroller>
#include <QStyle>
#include <QTableWidget>
#include <QToolButton>
#include <QTreeView>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

namespace {

// Hint label: subdued color and one point below the application font.
// The font is re-derived on every application-font change, so the "Text size"
// accessibility setting moves hints too (a stylesheet's `font-size: 11px`
// could not). The color is the contrast-checked dim text color, not a raw
// QPalette::Mid: some schemes leave that role almost invisible.
class HintLabel : public QLabel {
public:
    explicit HintLabel(QWidget *parent = nullptr)
        : QLabel(parent)
    {
        setWordWrap(true);
        setForegroundRole(QPalette::WindowText);
        applyColor();
        applyFont();
    }

protected:
    void changeEvent(QEvent *event) override
    {
        QLabel::changeEvent(event);
        switch (event->type()) {
        case QEvent::ApplicationFontChange:
        case QEvent::FontChange:
            applyFont();
            break;
        case QEvent::ApplicationPaletteChange:
        case QEvent::PaletteChange:
            // The application palette is the source; re-derive the dim color
            // from it so a theme switch moves hints with everything else.
            applyColor();
            applyFont();
            break;
        default:
            break;
        }
    }

private:
    void applyFont()
    {
        const QFont target = TextAppearance::withFontPointDelta(QApplication::font(), -1);
        if (font() != target)
            setFont(target);
    }

    void applyColor()
    {
        const QPalette app = QApplication::palette();
        // Hints are drawn on the window surface; keep the scheme's subdued
        // role but hold it to the dim-text floor.
        const QColor dim = TextAppearance::ensureContrast(
            app.color(QPalette::Mid), app.color(QPalette::Window),
            TextAppearance::kDimTextContrastRatio);
        QPalette own = app;
        own.setColor(QPalette::WindowText, dim);
        setPalette(own);
    }
};

// One active-filter chip: the focus stop itself. Enter/Space run the same
// clear callback as the × button (one action, mouse and keyboard agree);
// any other key keeps the normal widget handling, so Tab still moves on.
class ChipWidget : public QWidget {
public:
    ChipWidget(const std::function<void()> &onClose, QWidget *parent = nullptr)
        : QWidget(parent), m_onClose(onClose)
    {
    }

    void triggerClose()
    {
        if (m_onClose)
            m_onClose();
    }

protected:
    void keyPressEvent(QKeyEvent *event) override
    {
        switch (event->key()) {
        case Qt::Key_Return:
        case Qt::Key_Enter:
        case Qt::Key_Space:
            event->accept();
            triggerClose();
            return;
        default:
            QWidget::keyPressEvent(event);
            break;
        }
    }

private:
    std::function<void()> m_onClose;
};

// Expose focused filter chips to screen readers as a removable button with a
// press action, matching the Enter/Space keyboard contract.
class ChipWidgetAccessible : public QAccessibleWidget {
public:
    explicit ChipWidgetAccessible(ChipWidget *chip)
        : QAccessibleWidget(chip, QAccessible::Button)
    {
    }

    void *interface_cast(QAccessible::InterfaceType type) override
    {
        if (type == QAccessible::ActionInterface)
            return static_cast<QAccessibleActionInterface *>(this);
        return QAccessibleWidget::interface_cast(type);
    }

    QStringList actionNames() const override
    {
        return {QAccessibleActionInterface::pressAction()};
    }

    void doAction(const QString &actionName) override
    {
        if (actionName != QAccessibleActionInterface::pressAction())
            return;
        if (auto *chip = static_cast<ChipWidget *>(object()))
            chip->triggerClose();
    }

    QStringList keyBindingsForAction(const QString &) const override { return {}; }
};

QAccessibleInterface *chipAccessibleFactory(const QString &, QObject *object)
{
    if (auto *chip = dynamic_cast<ChipWidget *>(object))
        return new ChipWidgetAccessible(chip);
    return nullptr;
}

bool g_reduceMotion = false;

// Contrast-checked against the surface the label is drawn on.
QColor checked(const QColor &color, const QColor &surface)
{
    return TextAppearance::ensureContrast(color, surface, TextAppearance::kTextContrastRatio);
}

// Token-derived stylesheets and layout margins register a restyle callback
// for the object they were built on, so a corner-radius or density change can
// regenerate every one of them (restyleAll) instead of leaving stale values.
// Keys are QObjects: widgets for sheets, layouts for margins. The entry is
// removed when the owner is destroyed, so the table never outlives a window.
using Restyle = std::function<void()>;
QHash<QObject *, Restyle> &restyleRegistry()
{
    static QHash<QObject *, Restyle> registry;
    return registry;
}

void registerRestyle(QObject *owner, Restyle restyle)
{
    if (!owner)
        return;
    restyleRegistry().insert(owner, std::move(restyle));
    // No context object on purpose: a context equal to `owner` would have its
    // connections dropped before destroyed() is emitted, and the stale key
    // would then be walked by the next restyleAll().
    QObject::connect(owner, &QObject::destroyed, [owner] {
        restyleRegistry().remove(owner);
    });
}
} // namespace

void UiHelpers::restyleAll()
{
    // Copy the keys first: a restyle may create or destroy widgets, and a
    // registry entry that goes away mid-run must not invalidate the walk.
    const QList<QObject *> owners = restyleRegistry().keys();
    for (QObject *owner : owners) {
        const auto it = restyleRegistry().constFind(owner);
        if (it != restyleRegistry().constEnd())
            it.value()();
    }
}

QLabel *UiHelpers::makeHint(const QString &text, QWidget *parent, bool richText)
{
    auto *label = new HintLabel(parent);
    label->setTextFormat(richText ? Qt::RichText : Qt::PlainText);
    label->setText(text);
    return label;
}

QLabel *UiHelpers::makeStatusPanel(const QString &text, QWidget *parent)
{
    QLabel *label = makeHint(text, parent);
    const auto apply = [label] {
        label->setStyleSheet(QStringLiteral("border: 1px solid palette(mid); border-radius: %1px; "
                                            "padding: %2px;")
                                 .arg(DesignTokens::radiusL())
                                 .arg(DesignTokens::SpaceS));
    };
    apply();
    registerRestyle(label, apply);
    return label;
}

QString UiHelpers::cardStyle()
{
    return cardStyle(DesignTokens::radiusL());
}

QString UiHelpers::cardStyle(int radiusPx)
{
    return QStringLiteral("QFrame { background: palette(window); "
                          "border: 1px solid palette(mid); border-radius: %1px; }")
        .arg(radiusPx);
}

void UiHelpers::applyPageMargins(QLayout *layout)
{
    if (!layout)
        return;
    const auto apply = [layout] {
        layout->setContentsMargins(DesignTokens::pageMargin(), DesignTokens::pageMargin(),
                                   DesignTokens::pageMargin(), DesignTokens::pageMargin());
    };
    apply();
    registerRestyle(layout, apply);
}

void UiHelpers::setOuterMargins(QLayout *layout, TokenAccessor margin)
{
    if (!layout || !margin)
        return;
    const auto apply = [layout, margin] {
        layout->setContentsMargins(margin(), margin(), margin(), margin());
    };
    apply();
    registerRestyle(layout, apply);
}

void UiHelpers::setTokenSpacing(QLayout *layout, TokenAccessor spacing)
{
    if (!layout || !spacing)
        return;
    const auto apply = [layout, spacing] { layout->setSpacing(spacing()); };
    apply();
    registerRestyle(layout, apply);
}

void UiHelpers::setPageSpacing(QLayout *layout)
{
    if (!layout)
        return;
    // Settings pages share one gap between their groups, on the same density
    // scale as the page margin, so a page reads as one even column.
    const auto apply = [layout] { layout->setSpacing(DesignTokens::pageSpacing()); };
    apply();
    registerRestyle(layout, apply);
}

QString UiHelpers::humanSize(qint64 bytes)
{
    if (bytes <= 0)
        return {};
    // Translated format strings resolved once, not per painted row.
    static const QString bytesFmt = QCoreApplication::translate("UiHelpers", "%1 B");
    static const QString kbFmt = QCoreApplication::translate("UiHelpers", "%1 kB");
    static const QString mbFmt = QCoreApplication::translate("UiHelpers", "%1 MB");
    if (bytes < 1024)
        return bytesFmt.arg(bytes);
    if (bytes < 1024 * 1024)
        return kbFmt.arg(bytes / 1024.0, 0, 'f', 1);
    return mbFmt.arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
}

QString UiHelpers::ocrMetaSuffix(bool hasBlob, const QString &ocrText, bool tesseractAvailable)
{
    if (!ocrText.isEmpty())
        return QStringLiteral("<br/><i>OCR:</i> ")
            + ocrText.left(500).toHtmlEscaped().replace(QStringLiteral("\n"),
                                                        QStringLiteral("<br/>"));
    if (!hasBlob)
        return {};
    if (!tesseractAvailable)
        return QCoreApplication::translate(
            "UiHelpers", "<br/><i>OCR unavailable — install <code>tesseract</code> to make "
                         "images searchable</i>");
    return QCoreApplication::translate("UiHelpers",
                                       "<br/><i>OCR: processing… or no text found</i>");
}

namespace {
// Rich-text labels carry tags; matching runs on the visible words.
QString strippedVisibleText(const QString &text)
{
    static const QRegularExpression tags(QStringLiteral("<[^>]*>"));
    QString out = text;
    out.remove(tags);
    return out;
}
} // namespace

QStringList UiHelpers::collectSettingTexts(const QWidget *page)
{
    QStringList out;
    if (!page)
        return out;
    const QList<QWidget *> widgets = page->findChildren<QWidget *>();
    out.reserve(widgets.size() * 2);
    for (QWidget *widget : widgets) {
        if (auto *label = qobject_cast<QLabel *>(widget)) {
            const QString text = strippedVisibleText(label->text());
            if (!text.isEmpty())
                out.append(text);
        } else if (auto *button = qobject_cast<QAbstractButton *>(widget)) {
            if (!button->text().isEmpty())
                out.append(strippedVisibleText(button->text()));
        } else if (auto *box = qobject_cast<QGroupBox *>(widget)) {
            if (!box->title().isEmpty())
                out.append(strippedVisibleText(box->title()));
        } else if (auto *edit = qobject_cast<QLineEdit *>(widget)) {
            if (!edit->placeholderText().isEmpty())
                out.append(edit->placeholderText());
        }
        if (!widget->toolTip().isEmpty())
            out.append(widget->toolTip());
        if (!widget->accessibleName().isEmpty())
            out.append(widget->accessibleName());
    }
    return out;
}

bool UiHelpers::settingQueryMatches(const QStringList &texts, const QString &query)
{
    static const QRegularExpression whitespace(QStringLiteral("\\s+"));
    const QStringList tokens = query.split(whitespace, Qt::SkipEmptyParts);
    if (tokens.isEmpty())
        return true;
    const QString joined = texts.join(QLatin1Char('\n'));
    for (const QString &token : tokens) {
        if (!joined.contains(token, Qt::CaseInsensitive))
            return false;
    }
    return true;
}

int UiHelpers::firstSettingMatchRow(const QList<QStringList> &pages, const QString &query)
{
    if (query.trimmed().isEmpty())
        return -1;
    for (int i = 0; i < pages.size(); ++i) {
        if (settingQueryMatches(pages.at(i), query))
            return i;
    }
    return -1;
}

void UiHelpers::styleSearchField(QLineEdit *field)
{
    if (!field)
        return;
    const QFontMetrics metrics(field->font());
    const auto apply = [field, metrics] {
        field->setMinimumHeight(
            qMax(DesignTokens::searchFieldHeight(),
                 qMax(DesignTokens::TouchTargetCompact,
                      qMax(DesignTokens::IconRow + 2 * DesignTokens::SpaceXs,
                           metrics.height() + 2 * DesignTokens::SpaceS))));
        field->setTextMargins(DesignTokens::SpaceM, 0, DesignTokens::SpaceM, 0);
        // One rounded field surface shared by the main window search, the
        // command palette and the settings search. Palette roles only, so the
        // border, text and placeholder keep the scheme's contrast.
        field->setStyleSheet(
            QStringLiteral("QLineEdit { background: palette(base); border: 1px solid palette(mid); "
                           "border-radius: %1px; padding: %2px %3px; selection-background-color: "
                           "palette(highlight); selection-color: palette(highlighted-text); }"
                           "QLineEdit:focus { border: 1px solid palette(highlight); }")
                .arg(DesignTokens::searchRadius())
                .arg(DesignTokens::SpaceS)
                .arg(DesignTokens::SpaceM));
    };
    apply();
    registerRestyle(field, apply);
}

QFrame *UiHelpers::makeSurface(QWidget *parent, int radiusPx)
{
    auto *surface = new QFrame(parent);
    surface->setObjectName(QStringLiteral("surfaceFrame"));
    // A negative radius means "follow the setting"; an explicit one is a design
    // decision this surface keeps (e.g. a fully rounded avatar tile).
    const auto apply = [surface, radiusPx] {
        surface->setStyleSheet(QStringLiteral("QFrame#surfaceFrame { background: palette(base); "
                                             "border: 1px solid palette(mid); "
                                             "border-radius: %1px; }")
                                   .arg(radiusPx < 0 ? DesignTokens::radiusL() : radiusPx));
    };
    apply();
    registerRestyle(surface, apply);
    return surface;
}

void UiHelpers::styleCommandButton(QToolButton *button, bool iconOnly)
{
    if (!button)
        return;
    button->setAutoRaise(true);
    button->setMinimumHeight(DesignTokens::commandBarHeight());
    button->setIconSize(QSize(DesignTokens::IconM, DesignTokens::IconM));
    button->setToolButtonStyle(iconOnly ? Qt::ToolButtonIconOnly
                                       : Qt::ToolButtonTextBesideIcon);
    button->setFocusPolicy(Qt::StrongFocus);
}

void UiHelpers::stylePillButton(QToolButton *button, bool square)
{
    if (!button)
        return;
    // Flat tool button painted by the platform style. Breeze draws its own
    // hover tint and checked fill, and Fusion its own quiet frame, so the
    // button carries no stylesheet: a sheet would switch it to
    // QStyleSheetStyle and hide exactly the native feedback we want.
    button->setStyleSheet(QString());
    button->setAutoRaise(true);
    button->setFocusPolicy(Qt::StrongFocus);
    const auto apply = [button, square] {
        if (square) {
            button->setFixedSize(DesignTokens::commandBarHeight(),
                                 DesignTokens::commandBarHeight());
            button->setToolButtonStyle(Qt::ToolButtonIconOnly);
        }
    };
    apply();
    registerRestyle(button, apply);
}

void UiHelpers::styleHairlineBar(QWidget *bar)
{
    if (!bar)
        return;
    if (bar->objectName().isEmpty())
        bar->setObjectName(QStringLiteral("hairlineBar"));
    bar->setStyleSheet(QStringLiteral("QWidget#%1 { background: palette(base); "
                                     "border-bottom: 1px solid palette(mid); }")
                           .arg(bar->objectName()));
}

void UiHelpers::styleFooterHint(QLabel *label, int paddingTop)
{
    if (!label)
        return;
    label->setStyleSheet(QStringLiteral("QLabel { border-top: 1px solid palette(mid); "
                                        "padding-top: %1px; }")
                             .arg(paddingTop));
}

void UiHelpers::styleQuietTree(QTreeView *tree)
{
    if (!tree)
        return;
    const auto apply = [tree] {
        tree->setStyleSheet(QStringLiteral(
                                "QTreeView { border: none; background: transparent; }"
                                "QTreeView::item { padding: %1px %2px; border-radius: %3px; "
                                "min-height: %4px; }"
                                "QTreeView::item:selected { background: palette(highlight); "
                                "color: palette(highlighted-text); }")
                                .arg(DesignTokens::ItemPaddingV)
                                .arg(DesignTokens::SpaceS)
                                .arg(DesignTokens::radiusM())
                                .arg(DesignTokens::TouchTargetCompact));
    };
    apply();
    registerRestyle(tree, apply);
}

void UiHelpers::styleCommandPillButton(QToolButton *button, bool iconOnly)
{
    if (!button)
        return;
    // One flat, native tool-button language for the command bar: the metrics
    // (height, icon size, text mode) come from styleCommandButton and the
    // painting from the platform style (see stylePillButton).
    styleCommandButton(button, iconOnly);
    stylePillButton(button, false);
}

QLabel *UiHelpers::makeTitleLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    QFont font = label->font();
    font = DesignTokens::semibold(font, DesignTokens::TypeTitleOffset);
    label->setFont(font);
    label->setTextFormat(Qt::PlainText);
    return label;
}

QFrame *UiHelpers::makeCard(QWidget *parent)
{
    auto *card = new QFrame(parent);
    card->setStyleSheet(cardStyle());
    registerRestyle(card, [card] { card->setStyleSheet(cardStyle()); });
    card->setGraphicsEffect(cardShadow(card, false));
    return card;
}

QFrame *UiHelpers::makePopupPanel(QWidget *parent)
{
    auto *card = new QFrame(parent);
    card->setStyleSheet(cardStyle());
    registerRestyle(card, [card] { card->setStyleSheet(cardStyle()); });
    card->setGraphicsEffect(cardShadow(card, true));
    return card;
}

QGraphicsDropShadowEffect *UiHelpers::cardShadow(QObject *parent, bool elevated)
{
    auto *shadow = new QGraphicsDropShadowEffect(parent);
    shadow->setBlurRadius(elevated ? DesignTokens::ElevationPopupBlur
                                   : DesignTokens::ElevationCardBlur);
    shadow->setOffset(0, elevated ? DesignTokens::ElevationPopupOffsetY
                                  : DesignTokens::ElevationCardOffsetY);
    shadow->setColor(QColor(0, 0, 0, DesignTokens::ShadowAlpha));
    return shadow;
}

namespace {
QString itemListStyle()
{
    return QStringLiteral("QListWidget, QListView { border: none; background: transparent; }"
                          "QListWidget::item, QListView::item { padding: %1px %2px; border-radius: %3px; "
                          "min-height: %4px; }"
                          "QListWidget::item:selected, QListView::item:selected { "
                          "background: palette(highlight); color: palette(highlighted-text); }")
        .arg(DesignTokens::SpaceXs)
        .arg(DesignTokens::SpaceS)
        .arg(DesignTokens::radiusL())
        .arg(DesignTokens::TouchTargetCompact - 2 * DesignTokens::SpaceXs);
}
} // namespace

void UiHelpers::styleItemList(QListWidget *list)
{
    if (!list)
        return;
    const auto apply = [list] { list->setStyleSheet(itemListStyle()); };
    apply();
    registerRestyle(list, apply);
}

void UiHelpers::styleItemList(QListView *list)
{
    if (!list)
        return;
    const auto apply = [list] { list->setStyleSheet(itemListStyle()); };
    apply();
    registerRestyle(list, apply);
}

void UiHelpers::styleSidebar(QListWidget *sidebar)
{
    if (!sidebar)
        return;
    // Same quiet list as the shared item style, with a roomier row and a wider
    // gutter: the sidebar is navigation, so it should breathe more than a
    // transient row list.
    const auto apply = [sidebar] {
        sidebar->setStyleSheet(QStringLiteral(
            "QListWidget { border: none; background: transparent; }"
            "QListWidget::item { padding: %1px %2px; border-radius: %3px; "
            "min-height: %4px; }"
            "QListWidget::item:selected { background: palette(highlight); "
            "color: palette(highlighted-text); }")
            .arg(DesignTokens::ItemPaddingV)
            .arg(DesignTokens::SpaceM)
            .arg(DesignTokens::radiusM())
            .arg(DesignTokens::sidebarRowHeight()));
    };
    apply();
    registerRestyle(sidebar, apply);
}

void UiHelpers::applySidebarMode(QListWidget *sidebar, QBoxLayout *content, bool narrow,
                                 int sidebarWideWidth)
{
    if (!sidebar || !content)
        return;
    if (narrow) {
        content->setDirection(QBoxLayout::TopToBottom);
        sidebar->setFlow(QListView::LeftToRight);
        sidebar->setWrapping(false);
        // One strip row tall, plus room for the frame and the horizontal
        // scrollbar that appears when the pages overflow the strip width.
        // Rows size from the font + icon (ListMode), so ask the view.
        int rowH = sidebar->sizeHintForRow(0);
        if (rowH <= 0)
            rowH = sidebar->iconSize().height() + 2 * DesignTokens::SpaceXs;
        if (rowH <= 0)
            rowH = DesignTokens::TouchTargetCompact;
        const int bar = sidebar->style()
            ? sidebar->style()->pixelMetric(QStyle::PM_ScrollBarExtent)
            : 0;
        sidebar->setFixedHeight(rowH + bar + 2 * sidebar->frameWidth());
        sidebar->setMinimumWidth(0);
        sidebar->setMaximumWidth(QWIDGETSIZE_MAX); // release the sidebar clamp
        sidebar->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        sidebar->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    } else {
        content->setDirection(QBoxLayout::LeftToRight);
        sidebar->setFlow(QListView::TopToBottom);
        sidebar->setWrapping(false);
        sidebar->setMinimumHeight(0);
        sidebar->setMaximumHeight(QWIDGETSIZE_MAX); // release the strip clamp
        sidebar->setFixedWidth(sidebarWideWidth);
        sidebar->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    }
}

QWidget *UiHelpers::makeChip(const QString &label, const QString &accessibleName, QWidget *parent,
                             const std::function<void()> &onClose)
{
    // The factory is installed on first use: a function-local static survives
    // static-initialization ordering and linker section GC, unlike a TU-local
    // registrar object in a shared/static library archive member.
    static const bool chipAccessibleInstalled = [] {
        QAccessible::installFactory(chipAccessibleFactory);
        return true;
    }();
    Q_UNUSED(chipAccessibleInstalled);

    // Keyboard first: Enter/Space on the focused chip clear this one filter,
    // the same action as the × button. The close button stays NoFocus, so
    // Tab gives one stop per chip and no second stop with no visible ring.
    auto *chip = new ChipWidget(onClose, parent);
    chip->setAccessibleName(accessibleName.isEmpty() ? label : accessibleName);
    chip->setAccessibleDescription(QObject::tr("Press Enter or Space to remove filter"));
    chip->setFocusPolicy(Qt::StrongFocus);
    // Not a full accessible button container: the close button carries the
    // action, the label carries the reading.
    auto *layout = new QHBoxLayout(chip);
    layout->setContentsMargins(DesignTokens::ChipPaddingH, DesignTokens::ChipPaddingV,
                               DesignTokens::SpaceXs, DesignTokens::ChipPaddingV);
    layout->setSpacing(DesignTokens::SpaceXs);

    auto *text = new QLabel(label, chip);
    text->setTextFormat(Qt::PlainText);
    text->setAccessibleName(chip->accessibleName());
    layout->addWidget(text);

    auto *close = new QPushButton(QStringLiteral("\u00d7"), chip);
    close->setFlat(true);
    close->setFixedSize(DesignTokens::ChipCloseSize, DesignTokens::ChipCloseSize);
    close->setAccessibleName(QObject::tr("Remove filter %1").arg(label));
    close->setToolTip(close->accessibleName());
    close->setCursor(Qt::PointingHandCursor);
    close->setFocusPolicy(Qt::NoFocus); // one tab stop per chip: the container
    QObject::connect(close, &QPushButton::clicked, chip, [onClose] {
        if (onClose)
            onClose();
    });
    layout->addWidget(close);

    // The compact shared radius keeps the filter chip aligned with list rows;
    // the Base fill (not Button) keeps it quiet on light and dark schemes.
    const auto apply = [chip] {
        chip->setStyleSheet(QStringLiteral("QWidget { background: palette(base); "
                                           "border: 1px solid palette(mid); border-radius: %1px; }"
                                           "QWidget:focus { border: 2px solid palette(highlight); }")
                                .arg(DesignTokens::radiusM()));
        chip->setMinimumHeight(DesignTokens::TouchTargetCompact);
    };
    apply();
    registerRestyle(chip, apply);
    return chip;
}

QWidget *UiHelpers::makeEmptyState(const QString &iconName, const QString &title,
                                   const QString &subtitle, QWidget *parent,
                                   const QString &actionText,
                                   const std::function<void()> &onAction)
{
    auto *box = new QWidget(parent);
    box->setObjectName(QStringLiteral("emptyStateCard"));
    // One card language for empty states: a Base panel with the shared hairline
    // and radius, no shadow (it sits inside the window, not above it).
    registerRestyle(box, [box] {
        box->setStyleSheet(QStringLiteral("QWidget#emptyStateCard { background: palette(base); "
                                          "border: 1px solid palette(mid); "
                                          "border-radius: %1px; }")
                               .arg(DesignTokens::radiusXl()));
    });
    restyleRegistry()[box]();
    box->setMaximumWidth(600);
    auto *layout = new QVBoxLayout(box);
    const auto pad = [layout] {
        layout->setContentsMargins(DesignTokens::cardPadding(), DesignTokens::cardPadding(),
                                   DesignTokens::cardPadding(), DesignTokens::cardPadding());
    };
    pad();
    const auto space = [layout] { layout->setSpacing(DesignTokens::SpaceM); };
    space();
    registerRestyle(layout, [pad, space] {
        pad();
        space();
    });
    layout->setAlignment(Qt::AlignCenter);

    if (!iconName.isEmpty()) {
        auto *icon = new QLabel(box);
        const QIcon theme = QIcon::fromTheme(iconName);
        if (!theme.isNull())
            icon->setPixmap(theme.pixmap(DesignTokens::IconXl, DesignTokens::IconXl));
        icon->setAlignment(Qt::AlignCenter);
        icon->setAccessibleName(title);
        layout->addWidget(icon);
    }
    auto *titleLabel = makeTitleLabel(title, box);
    titleLabel->setAlignment(Qt::AlignCenter);
    layout->addWidget(titleLabel);

    if (!subtitle.isEmpty()) {
        QLabel *hint = makeHint(subtitle, box, /*richText=*/false);
        hint->setAlignment(Qt::AlignCenter);
        hint->setMaximumWidth(DesignTokens::EmptyStateMaxTextWidth);
        layout->addWidget(hint);
    }
    if (!actionText.isEmpty()) {
        auto *button = new QPushButton(actionText, box);
        button->setMinimumHeight(DesignTokens::TouchTargetCompact);
        QObject::connect(button, &QPushButton::clicked, box, [onAction] {
            if (onAction)
                onAction();
        });
        layout->addWidget(button, 0, Qt::AlignCenter);
    }
    return box;
}

QWidget *UiHelpers::makeToast(const QString &message, QWidget *parent,
                              const QString &actionText,
                              const std::function<void()> &onAction)
{
    auto *toast = new QWidget(parent, Qt::ToolTip);
    toast->setAttribute(Qt::WA_ShowWithoutActivating, true);
    toast->setAccessibleName(message);
    QAccessibleEvent alert(toast, QAccessible::Alert);
    QAccessible::updateAccessibility(&alert);

    auto *layout = new QHBoxLayout(toast);
    layout->setContentsMargins(DesignTokens::SpaceM, DesignTokens::SpaceS, DesignTokens::SpaceM,
                               DesignTokens::SpaceS);
    layout->setSpacing(DesignTokens::SpaceM);

    auto *text = new QLabel(message, toast);
    text->setTextFormat(Qt::PlainText);
    text->setWordWrap(true);
    layout->addWidget(text, 1);

    if (!actionText.isEmpty()) {
        auto *button = new QPushButton(actionText, toast);
        button->setFlat(true);
        button->setCursor(Qt::PointingHandCursor);
        button->setMinimumHeight(DesignTokens::TouchTargetCompact);
        QObject::connect(button, &QPushButton::clicked, toast, [toast, onAction] {
            if (onAction)
                onAction();
            toast->deleteLater();
        });
        layout->addWidget(button);
    }

    registerRestyle(toast, [toast] {
        toast->setStyleSheet(QStringLiteral("QWidget { background: palette(window); "
                                            "border: 1px solid palette(mid); border-radius: %1px; }")
                                 .arg(DesignTokens::radiusXl()));
    });
    restyleRegistry()[toast]();
    toast->setGraphicsEffect(cardShadow(toast, true));
    toast->setMaximumWidth(DesignTokens::ToastMaxWidth);

    // Auto-dismiss; hovering keeps it alive is a later R4 concern.
    QTimer::singleShot(DesignTokens::ToastDurationMs, toast, &QObject::deleteLater);
    return toast;
}

void UiHelpers::ensureTouchTarget(QWidget *widget, const QString &density)
{
    if (!widget)
        return;
    const int floor = DesignTokens::rowMinHeightForDensity(density);
    if (widget->minimumHeight() < floor)
        widget->setMinimumHeight(floor);
}


void UiHelpers::styleDialog(QDialog *dialog)
{
    if (!dialog || !dialog->layout())
        return;
    QBoxLayout *layout = qobject_cast<QBoxLayout *>(dialog->layout());
    if (!layout)
        return;
    const auto apply = [layout] {
        layout->setContentsMargins(DesignTokens::windowMargin(), DesignTokens::windowMargin(),
                                   DesignTokens::windowMargin(), DesignTokens::windowMargin());
        layout->setSpacing(DesignTokens::sectionSpacing());
    };
    apply();
    registerRestyle(layout, apply);
}

void UiHelpers::styleDialogButtons(QDialogButtonBox *buttons)
{
    if (!buttons)
        return;
    for (QAbstractButton *button : buttons->buttons())
        ensureControlHeight(button);
}

void UiHelpers::ensureControlHeight(QWidget *widget)
{
    if (widget && widget->minimumHeight() < DesignTokens::TouchTargetCompact)
        widget->setMinimumHeight(DesignTokens::TouchTargetCompact);
}

void UiHelpers::styleFocusRing(QWidget *widget)
{
    if (!widget)
        return;
    widget->setFocusPolicy(Qt::StrongFocus);
    if (widget->objectName().isEmpty())
        widget->setObjectName(QStringLiteral("focusRingTarget"));
    const auto apply = [widget] {
        widget->setStyleSheet(
            QStringLiteral("QWidget#%1:focus { border: %2px solid palette(highlight); }")
                .arg(widget->objectName())
                .arg(DesignTokens::FocusRingWidth));
    };
    apply();
    registerRestyle(widget, apply);
}

void UiHelpers::styleKeycap(QLabel *label)
{
    if (!label)
        return;
    // Monospace on a quiet palette surface: the one-off look the hotkeys page
    // used to hand-roll now lives here so any inline shortcut matches it.
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    const auto apply = [label] {
        label->setStyleSheet(
            QStringLiteral("font-family: monospace; background: palette(midlight); "
                           "padding: %1px %2px; border-radius: %3px;")
                .arg(DesignTokens::SpaceXs)
                .arg(DesignTokens::SpaceS)
                .arg(DesignTokens::radiusS()));
    };
    apply();
    registerRestyle(label, apply);
}

QWidget *UiHelpers::makeKeyHint(const QString &keys, const QString &label, QWidget *parent)
{
    auto *hint = new QWidget(parent);
    auto *layout = new QHBoxLayout(hint);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(DesignTokens::SpaceXs);
    auto *cap = new QLabel(keys, hint);
    cap->setTextFormat(Qt::PlainText);
    styleKeycap(cap);
    layout->addWidget(cap);
    auto *text = makeHint(label, hint, /*richText=*/false);
    text->setTextFormat(Qt::PlainText);
    layout->addWidget(text);
    // The pair reads as one item; the children stay out of the focus chain.
    hint->setAccessibleName(QObject::tr("%1: %2", "shortcut hint").arg(keys, label));
    hint->setFocusPolicy(Qt::NoFocus);
    return hint;
}

void UiHelpers::styleReferenceTable(QTableWidget *table)
{
    if (!table)
        return;
    // Palette surfaces only: alternate Base/Window read as one sheet, and the
    // Highlight selection keeps rows readable without a custom stylesheet that
    // would fight the scheme. Padding and radius come from the tokens.
    table->setStyleSheet(
        QStringLiteral("QTableWidget { border: none; background: palette(base); "
                       "gridline-color: transparent; }"
                       "QTableWidget::item { padding: %1px %2px; }"
                       "QTableWidget::item:selected { background: palette(highlight); "
                       "color: palette(highlighted-text); }")
            .arg(DesignTokens::SpaceXs)
            .arg(DesignTokens::SpaceM));
    table->setAlternatingRowColors(true);
}

bool UiHelpers::shouldBlurPreview(bool valid, bool privacyBlur, bool sensitive,
                                   bool sharingActive)
{
    return valid && (sharingActive || (privacyBlur && sensitive));
}

void UiHelpers::enableTouchScroll(QAbstractScrollArea *view)
{
    if (!view || !view->viewport())
        return;
    QScroller::grabGesture(view->viewport(), QScroller::TouchGesture);
}

QString UiHelpers::pseudoLong(const QString &text)
{
    if (text.isEmpty())
        return QStringLiteral("[]");
    QString expanded;
    expanded.reserve(text.size() + text.size() / 3 + 2);
    expanded += QLatin1Char('[');
    for (const QChar character : text) {
        expanded += character;
        if (QStringLiteral("aeiouAEIOUäöüÄÖÜ").contains(character))
            expanded += character; // German-length vowel doubling
    }
    expanded += QLatin1Char(']');
    return expanded;
}

QWidget *UiHelpers::makeSkeleton(QWidget *parent)
{
    auto *widget = new QWidget(parent);
    // The wash is derived from the palette at restyle time, so a theme switch
    // recolors the placeholder rows instead of leaving the previous scheme.
    const auto apply = [widget] {
        const QColor color = DesignTokens::skeletonBase(QApplication::palette());
        widget->setStyleSheet(
            QStringLiteral("QWidget { background: rgba(%1, %2, %3, %4); border-radius: %5px; }")
                .arg(color.red())
                .arg(color.green())
                .arg(color.blue())
                .arg(QString::number(color.alphaF(), 'f', 2))
                .arg(DesignTokens::radiusS()));
    };
    apply();
    registerRestyle(widget, apply);
    if (!reduceMotion()) {
        auto *effect = new QGraphicsOpacityEffect(widget);
        widget->setGraphicsEffect(effect);
        auto *animation = new QPropertyAnimation(effect, "opacity", widget);
        animation->setDuration(1200);
        animation->setStartValue(0.4);
        animation->setEndValue(1.0);
        animation->setEasingCurve(QEasingCurve::InOutSine);
        animation->setLoopCount(-1);
        animation->start();
    }
    return widget;
}

QString UiHelpers::positiveStyle()
{
    const QPalette palette = QApplication::palette();
    const QColor accent =
        checked(palette.color(QPalette::Highlight), palette.color(QPalette::Window));
    return QStringLiteral("color:%1;").arg(accent.name());
}

QString UiHelpers::warningStyle()
{
    const QPalette palette = QApplication::palette();
    const QColor surface = palette.color(QPalette::Window);
    // A palette has no warning role, so the color is built for the surface it
    // is drawn on: a red lifted for dark schemes and lowered for light ones,
    // then held to the same contrast floor as every other text color.
    const bool dark = surface.lightness() < 128;
    const QColor red =
        checked(QColor::fromHsv(4, dark ? 170 : 210, dark ? 235 : 155), surface);
    return QStringLiteral("color:%1;").arg(red.name());
}

QColor UiHelpers::mutedColor()
{
    const QPalette palette = QApplication::palette();
    return checked(palette.color(QPalette::Mid), palette.color(QPalette::Window));
}

bool UiHelpers::reduceMotion()
{
    return g_reduceMotion;
}

namespace {
int g_windowOpacityPercent = 100;
constexpr char kFadingProperty[] = "egoFading";
}

void UiHelpers::setWindowOpacityPercent(int percent)
{
    g_windowOpacityPercent = qBound(60, percent, 100);
}

int UiHelpers::windowOpacityPercent()
{
    return g_windowOpacityPercent;
}

void UiHelpers::applyWindowOpacity(QWidget *window)
{
    if (!window || !window->isWindow())
        return;
    window->setWindowOpacity(windowOpacityPercent() / 100.0);
}

void UiHelpers::setReduceMotion(bool reduce)
{
    g_reduceMotion = reduce;
}

void UiHelpers::fadeIn(QWidget *window)
{
    animate(window, MotionKind::Fade);
}

void UiHelpers::animate(QWidget *widget, MotionKind kind)
{
    if (!widget)
        return;
    if (g_reduceMotion) {
        // Skip motion entirely: leave the final state, never a mid-fade.
        // Preserve drop shadows (toast/popup cards) — only clear our own
        // opacity effect back to opaque. A window lands on the configured
        // opacity, not on full strength.
        if (widget->isWindow())
            applyWindowOpacity(widget);
        if (auto *opacity = qobject_cast<QGraphicsOpacityEffect *>(widget->graphicsEffect()))
            opacity->setOpacity(1.0);
        return;
    }
    int duration = DesignTokens::MotionDurationMs;
    if (kind == MotionKind::SlideSide)
        duration = DesignTokens::MotionDrawerMs;
    else if (kind == MotionKind::Chip)
        duration = DesignTokens::MotionChipMs;
    else if (kind == MotionKind::SlideUp)
        duration = DesignTokens::MotionToastMs;
    const bool isWindow = widget->isWindow();

    if (kind == MotionKind::Fade) {
        if (isWindow) {
            // Top-level popups (quick-paste, palette): window opacity keeps the
            // card shadow intact while the fade runs. It ends at the configured
            // window opacity, and the flag keeps a show-time apply from
            // cutting the fade short.
            const qreal target = windowOpacityPercent() / 100.0;
            widget->setProperty(kFadingProperty, true);
            widget->setWindowOpacity(0.0);
            auto *animation = new QPropertyAnimation(widget, "windowOpacity", widget);
            animation->setDuration(duration);
            animation->setStartValue(0.0);
            animation->setEndValue(target);
            animation->setEasingCurve(QEasingCurve::OutCubic);
            QObject::connect(animation, &QAbstractAnimation::finished, widget, [widget] {
                widget->setProperty(kFadingProperty, false);
            });
            animation->start(QAbstractAnimation::DeleteWhenStopped);
        } else {
            // Layout-managed children: windowOpacity is a no-op for them, so
            // fade the graphics opacity instead. Never replace a shadow.
            if (widget->graphicsEffect() != nullptr
                && qobject_cast<QGraphicsOpacityEffect *>(widget->graphicsEffect()) == nullptr)
                return;
            auto *effect = qobject_cast<QGraphicsOpacityEffect *>(widget->graphicsEffect());
            if (!effect) {
                effect = new QGraphicsOpacityEffect(widget);
                widget->setGraphicsEffect(effect);
            }
            effect->setOpacity(0.0);
            auto *animation = new QPropertyAnimation(effect, "opacity", widget);
            animation->setDuration(duration);
            animation->setStartValue(0.0);
            animation->setEndValue(1.0);
            animation->setEasingCurve(QEasingCurve::OutCubic);
            animation->start(QAbstractAnimation::DeleteWhenStopped);
        }
        return;
    }

    if (kind == MotionKind::Chip) {
        // Filter chips (U6): 80 ms fade + layout-safe scale. The opacity effect
        // survives the layout pass, so chips created before layout still fade
        // in; the geometry pulse only runs when the chip already has a valid
        // rect and ends back on it, so the row is stable afterwards.
        QGraphicsOpacityEffect *effect =
            qobject_cast<QGraphicsOpacityEffect *>(widget->graphicsEffect());
        if (!effect && widget->graphicsEffect() == nullptr) {
            effect = new QGraphicsOpacityEffect(widget);
            widget->setGraphicsEffect(effect);
        }
        auto *group = new QParallelAnimationGroup(widget);
        if (effect) {
            effect->setOpacity(0.0);
            auto *fade = new QPropertyAnimation(effect, "opacity", group);
            fade->setDuration(duration);
            fade->setStartValue(0.0);
            fade->setEndValue(1.0);
            fade->setEasingCurve(QEasingCurve::OutCubic);
            group->addAnimation(fade);
        }
        const QRect endGeom = widget->geometry();
        if (widget->isVisible() && endGeom.width() > 0 && endGeom.height() > 0) {
            const int dx = qMax(1, endGeom.width() / 20);
            const int dy = qMax(1, endGeom.height() / 20);
            const QRect startGeom = endGeom.adjusted(dx, dy, -dx, -dy);
            widget->setGeometry(startGeom);
            auto *scale = new QPropertyAnimation(widget, "geometry", group);
            scale->setDuration(duration);
            scale->setStartValue(startGeom);
            scale->setEndValue(endGeom);
            scale->setEasingCurve(QEasingCurve::OutCubic);
            group->addAnimation(scale);
        }
        if (group->animationCount() > 0)
            group->start(QAbstractAnimation::DeleteWhenStopped);
        else
            group->deleteLater();
        return;
    }

    // SlideUp (toast, 120 ms) and SlideSide (drawer, 80 ms): opacity plus a
    // short positional slide that ends back on the layout position, so the
    // geometry is stable afterwards. Offsets reuse the spacing tokens.
    const QPoint endPos = widget->pos();
    const QPoint offset = kind == MotionKind::SlideUp
        ? QPoint(0, 2 * DesignTokens::SpaceM)
        : QPoint(2 * DesignTokens::SpaceL, 0);
    const QPoint startPos = endPos + offset;

    auto *group = new QParallelAnimationGroup(widget);
    if (isWindow) {
        widget->setWindowOpacity(0.0);
        auto *fade = new QPropertyAnimation(widget, "windowOpacity", group);
        fade->setDuration(duration);
        fade->setStartValue(0.0);
        fade->setEndValue(1.0);
        fade->setEasingCurve(QEasingCurve::OutCubic);
        group->addAnimation(fade);
    } else {
        // Docked drawer: fade via an opacity effect when there is no shadow
        // to preserve; the slide below runs regardless.
        auto *effect = qobject_cast<QGraphicsOpacityEffect *>(widget->graphicsEffect());
        if (!effect && widget->graphicsEffect() == nullptr) {
            effect = new QGraphicsOpacityEffect(widget);
            widget->setGraphicsEffect(effect);
        }
        if (effect) {
            effect->setOpacity(0.0);
            auto *fade = new QPropertyAnimation(effect, "opacity", group);
            fade->setDuration(duration);
            fade->setStartValue(0.0);
            fade->setEndValue(1.0);
            fade->setEasingCurve(QEasingCurve::OutCubic);
            group->addAnimation(fade);
        }
    }
    widget->move(startPos);
    auto *slide = new QPropertyAnimation(widget, "pos", group);
    slide->setDuration(duration);
    slide->setStartValue(startPos);
    slide->setEndValue(endPos);
    slide->setEasingCurve(QEasingCurve::OutCubic);
    group->addAnimation(slide);
    group->start(QAbstractAnimation::DeleteWhenStopped);
}
