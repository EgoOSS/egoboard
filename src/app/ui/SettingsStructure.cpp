#include "SettingsStructure.h"

#include "UiHelpers.h"
#include "DesignTokens.h"

#include <QAbstractButton>
#include <QCheckBox>
#include <QCoreApplication>
#include <QEvent>
#include <QFont>
#include <QFontMetrics>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QListView>
#include <QListWidget>
#include <QPushButton>
#include <QRadioButton>
#include <QResizeEvent>
#include <QStyle>
#include <QTimer>
#include <QToolButton>

namespace SettingsStructure {

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("SettingsStructure", text);
}

// Reflow bookkeeping: the text an option label was built from and the form we
// last applied, so resizes stay idempotent and a text set by the page wins.
constexpr char kReflowSource[] = "egoboardReflowSource";
constexpr char kReflowApplied[] = "egoboardReflowApplied";
constexpr char kReflowStacked[] = "egoboardReflowStacked";

// Room around a page's content that is not available to its text: the small
// page inset each side (makeScrollable) plus the group-box frame. Kept
// conservative so a wrapped row never still overflows.
constexpr int kPageContentInset =
    2 * DesignTokens::SpaceS + 2 * DesignTokens::SpaceM + 2 * DesignTokens::SpaceS;

int buttonTextInset(QAbstractButton *button)
{
    if (qobject_cast<QPushButton *>(button))
        return 2 * DesignTokens::SpaceS; // button bezel + focus padding
    if (!qobject_cast<QCheckBox *>(button) && !qobject_cast<QRadioButton *>(button))
        return 0;
    const int indicator = button->style()
        ? button->style()->pixelMetric(QStyle::PM_IndicatorWidth, nullptr, button)
        : 0;
    return indicator + 2 * DesignTokens::SpaceXs;
}

// Greedy word wrap at width. A single word wider than the line stays whole:
// the text is never lost, it only overflows in that one unbreakable case.
QString wrappedText(const QString &text, const QFontMetrics &metrics, int width)
{
    QStringList lines;
    for (const QString &paragraph : text.split(QLatin1Char('\n'))) {
        QString line;
        const QStringList words = paragraph.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        for (const QString &word : words) {
            const QString candidate =
                line.isEmpty() ? word : line + QLatin1Char(' ') + word;
            if (!line.isEmpty() && metrics.horizontalAdvance(candidate) > width) {
                lines.append(line);
                line = word;
            } else {
                line = candidate;
            }
        }
        lines.append(line);
    }
    return lines.join(QLatin1Char('\n'));
}

// Watches the width the page has to fit into. Inside a scroll area that is
// the viewport, not the page: the page itself never gets narrower than its
// current minimum width, so binding the reflow to the page would never see a
// narrow width after a wide first pass.
class PageReflowFilter : public QObject {
public:
    PageReflowFilter(QWidget *page, QWidget *watched)
        : QObject(page)
        , m_page(page)
        , m_watched(watched)
    {
    }

protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (object != m_watched)
            return false;
        switch (event->type()) {
        case QEvent::Resize: {
            SettingsStructure::reflowPage(
                m_page, static_cast<QResizeEvent *>(event)->size().width());
            // Wrapped labels only invalidate their layouts, so the shrink of a
            // page that was wider before needs one more event-loop turn; do it
            // here so no stale horizontal scrollbar survives the resize.
            QWidget *page = m_page;
            QWidget *watched = m_watched;
            QTimer::singleShot(0, page, [page, watched] {
                SettingsStructure::reflowPage(page, watched->width());
            });
            break;
        }
        case QEvent::FontChange:
        case QEvent::ApplicationFontChange:
            // Text size changes live: the same width now needs other breaks.
            SettingsStructure::reflowPage(m_page, m_watched->width());
            break;
        default:
            break;
        }
        return false;
    }

private:
    QWidget *m_page;
    QWidget *m_watched;
};

// Sidebar list whose keyboard navigation steps over non-selectable section
// headers ("Advanced") and hidden rows (active settings search), so every
// keyboard stop activates a real settings page.
class SettingsSidebarList : public QListWidget {
public:
    using QListWidget::QListWidget;

protected:
    void keyPressEvent(QKeyEvent *event) override
    {
        const bool horizontal = flow() == QListView::LeftToRight;
        const int key = event->key();
        if (key == Qt::Key_Home) {
            const int target = nearestContentRow(0, 1);
            if (target >= 0)
                setCurrentRow(target);
            event->accept();
            return;
        }
        if (key == Qt::Key_End) {
            const int target = nearestContentRow(count() - 1, -1);
            if (target >= 0)
                setCurrentRow(target);
            event->accept();
            return;
        }
        int delta = 0;
        if ((!horizontal && key == Qt::Key_Down) || (horizontal && key == Qt::Key_Right))
            delta = 1;
        else if ((!horizontal && key == Qt::Key_Up) || (horizontal && key == Qt::Key_Left))
            delta = -1;
        if (delta != 0) {
            const int target = nearestContentRow(currentRow() + delta, delta);
            if (target >= 0)
                setCurrentRow(target);
            event->accept();
            return;
        }
        QListWidget::keyPressEvent(event);
    }

private:
    bool isContentRow(int row) const
    {
        if (row < 0 || row >= count() || isRowHidden(row))
            return false;
        const QListWidgetItem *entry = item(row);
        return entry && (entry->flags() & Qt::ItemIsSelectable);
    }

    int nearestContentRow(int start, int delta) const
    {
        int row = start;
        while (row >= 0 && row < count() && !isContentRow(row))
            row += delta;
        return (row >= 0 && row < count()) ? row : -1;
    }
};

} // namespace

void reflowPage(QWidget *page, int availableWidth)
{
    if (!page || availableWidth <= 0)
        return;
    // A label + field pair that cannot fit stacks instead of widening the page.
    const auto forms = page->findChildren<QFormLayout *>();
    for (QFormLayout *form : forms) {
        if (form->rowWrapPolicy() != QFormLayout::WrapLongRows)
            form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    }

    const int budget = availableWidth - kPageContentInset;
    for (QAbstractButton *button : page->findChildren<QAbstractButton *>()) {
        // Short buttons keep their own size; long button labels (such as the
        // shortcut reset note) wrap instead of forcing a horizontal scrollbar.
        if (qobject_cast<QToolButton *>(button) || button->text().trimmed().isEmpty())
            continue;
        const QString applied = button->property(kReflowApplied).toString();
        QString source = button->property(kReflowSource).toString();
        if (source.isEmpty() || button->text() != applied)
            source = button->text(); // first visit, or the page set a new text
        const QFontMetrics metrics(button->font());
        const int lineBudget = budget - buttonTextInset(button);
        QString desired = source;
        if (lineBudget > 0 && metrics.horizontalAdvance(source) > lineBudget)
            desired = wrappedText(source, metrics, lineBudget);
        button->setProperty(kReflowSource, source);
        button->setProperty(kReflowApplied, desired);
        if (button->text() != desired)
            button->setText(desired);
    }

    // Plain labels (bold section lines, form labels) wrap instead of pushing
    // the page wider; hints and status panels already word-wrap.
    const auto labels = page->findChildren<QLabel *>();
    for (QLabel *label : labels) {
        if (label && !label->wordWrap() && !label->text().isEmpty())
            label->setWordWrap(true);
    }

    // Horizontal control rows (redaction-kind toggles, backup folder/actions)
    // cannot word-wrap their way below the budget, so stack them vertically at
    // narrow widths and restore the row when space returns. Measure in the
    // horizontal orientation every time so a font or width change is truthful.
    for (QHBoxLayout *row : page->findChildren<QHBoxLayout *>()) {
        row->setDirection(QBoxLayout::LeftToRight);
        row->invalidate();
        row->activate();
        const bool stack = budget > 0 && row->minimumSize().width() > budget;
        row->setDirection(stack ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
        row->setProperty(kReflowStacked, stack);
    }

    // A page that was laid out before the wrap (or with a larger font) keeps
    // its old width, and a scroll area only shrinks it on a viewport resize —
    // so the horizontal scrollbar would stay even though the content now fits.
    // Shrink it here; the scroll area re-evaluates its ranges on the resize.
    // Text changes only mark the layout dirty; activate it so the minimum
    // width below reflects the wrapped labels instead of the old one.
    if (page->layout())
        page->layout()->activate();
    if (page->width() > availableWidth
        && page->minimumSizeHint().width() <= availableWidth) {
        page->resize(availableWidth, page->height());
    }
}

void installResponsiveReflow(QWidget *page)
{
    if (!page)
        return;
    QWidget *watched = page->parentWidget() ? page->parentWidget() : page;
    watched->installEventFilter(new PageReflowFilter(page, watched));
    reflowPage(page, watched->width());
}

QVector<SidebarRow> sidebarRows()
{
    // Builder order (the dialog's page vector): General, Appearance, Capture,
    // History, Usage, Shortcuts, Storage, Privacy, Search & Preview,
    // Automation, Diagnostics, About.
    return {
        {false, QStringLiteral("configure"), tr("General"), 0},
        {false, QStringLiteral("preferences-desktop-theme"), tr("Appearance"), 1},
        {false, QStringLiteral("edit-copy"), tr("Capture"), 2},
        {false, QStringLiteral("document-open-recent"), tr("History"), 3},
        {false, QStringLiteral("view-statistics"), tr("Usage"), 4},
        {false, QStringLiteral("preferences-desktop-keyboard"), tr("Shortcuts"), 5},
        {false, QStringLiteral("drive-harddisk"), tr("Storage"), 6},
        {true, {}, tr("Advanced"), -1},
        {false, QStringLiteral("security-medium"), tr("Privacy"), 7},
        {false, QStringLiteral("system-search"), tr("Search & Preview"), 8},
        {false, QStringLiteral("applications-engineering"), tr("Automation"), 9},
        {false, QStringLiteral("utilities-system-monitor"), tr("Diagnostics"), 10},
        {false, QStringLiteral("help-about"), tr("About"), 11},
    };
}

QVector<bool> filterSidebarRows(const QVector<QStringList> &rowTexts,
                                const QVector<SidebarRow> &rows, const QString &query)
{
    QVector<bool> visible;
    visible.reserve(rows.size());
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).header) {
            visible.append(false); // decided below, from the member pages
            continue;
        }
        const QStringList texts = i < rowTexts.size() ? rowTexts.at(i) : QStringList{};
        visible.append(UiHelpers::settingQueryMatches(texts, query));
    }
    // A header stays while any member page below it (up to the next header)
    // matches; trailing rows after the last header (About) stand alone.
    for (int h = 0; h < rows.size(); ++h) {
        if (!rows.at(h).header)
            continue;
        bool any = false;
        for (int j = h + 1; j < rows.size() && !rows.at(j).header; ++j) {
            if (j < visible.size() && visible.at(j)) {
                any = true;
                break;
            }
        }
        visible[h] = any;
    }
    return visible;
}

int firstContentRow(const QVector<bool> &visible, const QVector<SidebarRow> &rows)
{
    const int n = qMin(visible.size(), rows.size());
    for (int i = 0; i < n; ++i) {
        if (visible.at(i) && !rows.at(i).header)
            return i;
    }
    return -1;
}

AboutInfo aboutInfo(const QString &version, const QString &gitCommit)
{
    AboutInfo info;
    info.title = tr("Egoboard");
    info.version = version;
    info.gitCommit = gitCommit;
    info.paragraphs = {
        tr("Local-first clipboard history for KDE Plasma."),
        tr("Free software released under the MIT License."),
        tr("Private by default: everything stays on this machine — no network, "
           "no telemetry, no accounts."),
    };
    return info;
}

QStringList diagnosticsLines(const DiagnosticsSnapshot &snapshot)
{
    constexpr qsizetype kMaxDiagnosticOcrLanguageChars = 32; // Bound the copied report's setting value.
    const auto onOff = [](bool enabled) { return enabled ? tr("on") : tr("off"); };
    const auto availability = [](bool available) {
        return available ? tr("available") : tr("unavailable");
    };
    QString ocrLanguage = snapshot.ocrLanguage.left(kMaxDiagnosticOcrLanguageChars);
    for (QChar &character : ocrLanguage) {
        if (!character.isLetterOrNumber() && character != QLatin1Char('-')
            && character != QLatin1Char('_') && character != QLatin1Char('+'))
            character = QLatin1Char('_');
    }
    if (ocrLanguage.isEmpty())
        ocrLanguage = tr("unknown");

    QStringList lines;
    lines.reserve(7);
    if (snapshot.ftsAvailable)
        lines.append(tr("FTS: available rows=%1").arg(snapshot.ftsRows));
    else
        lines.append(tr("FTS: unavailable; searchFallback=LIKE"));
    lines.append(tr("Capture: text=%1 rich=%2 image=%3 files=%4 primarySelection=%5 "
                    "pauseOnLock=%6")
                     .arg(onOff(snapshot.captureText), onOff(snapshot.captureRichText),
                          onOff(snapshot.captureImages), onOff(snapshot.captureFiles),
                          onOff(snapshot.monitorPrimarySelection), onOff(snapshot.pauseOnLock)));
    lines.append(tr("Privacy: sensitiveMode=%1 blur=%2 expireRules=%3")
                     .arg(snapshot.sensitiveMode.isEmpty() ? tr("unknown")
                                                          : snapshot.sensitiveMode,
                          onOff(snapshot.privacyBlur))
                     .arg(snapshot.expireRuleCount));
    lines.append(tr("OCR: enabled=%1 availability=%2 language=%3 maxChars=%4")
                     .arg(onOff(snapshot.ocrEnabled), availability(snapshot.ocrAvailable),
                          ocrLanguage)
                     .arg(snapshot.ocrMaxChars));
    lines.append(tr("Backups: automatic=%1 keep=%2 zip=%3 databaseSnapshot=%4 fallback=%5")
                     .arg(onOff(snapshot.automaticBackupsEnabled))
                     .arg(snapshot.backupKeep)
                     .arg(availability(snapshot.zipBackupsAvailable),
                          availability(snapshot.databaseSnapshotAvailable),
                          snapshot.databaseSnapshotAvailable ? tr("SQLite bundle")
                                                            : tr("history JSON")));
    lines.append(tr("PortalPaste: requested=%1 service=%2 fallback=notification")
                     .arg(onOff(snapshot.portalPasteEnabled),
                          availability(snapshot.portalAvailable)));
    lines.append(tr("Screencast: PipeWire probe=%1; detection is best-effort")
                     .arg(snapshot.pipeWireProbeBuilt ? tr("compiled") : tr("not built")));
    return lines;
}

QListWidget *createSidebar(QWidget *parent)
{
    auto *sidebar = new SettingsSidebarList(parent);
    sidebar->setAccessibleName(tr("Settings sections"));
    sidebar->setAccessibleDescription(
        tr("Choose a settings page; arrow keys move between sections."));
    sidebar->setViewMode(QListView::ListMode);
    sidebar->setFlow(QListView::TopToBottom);
    sidebar->setMovement(QListView::Static);
    sidebar->setWrapping(false);
    sidebar->setResizeMode(QListView::Adjust);
    sidebar->setIconSize(QSize(kSidebarIconSize, kSidebarIconSize));
    sidebar->setFixedWidth(kSidebarWideWidth);
    sidebar->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    sidebar->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    UiHelpers::styleSidebar(sidebar);
    return sidebar;
}

void populateSidebar(QListWidget *sidebar)
{
    if (!sidebar)
        return;
    // Last-resort icon when the active theme lacks a page icon: a blank
    // hole in the list reads as broken, so fall back instead of showing
    // nothing.
    const QIcon missingIcon =
        QIcon::fromTheme(QStringLiteral("preferences-other"));
    for (const SidebarRow &row : sidebarRows()) {
        if (row.header) {
            auto *header = new QListWidgetItem(row.label, sidebar);
            // Enabled but never selectable/current: NoItemFlags would render
            // the title with the disabled (washed-out) palette.
            header->setFlags(Qt::ItemIsEnabled);
            QFont headerFont = header->font();
            headerFont.setWeight(QFont::DemiBold);
            header->setFont(headerFont);
            continue;
        }
        QIcon icon = QIcon::fromTheme(row.iconName);
        if (icon.isNull())
            icon = missingIcon;
        // ListMode rows are icon-left/label-right with the default (left)
        // alignment — full-width rows on every style.
        new QListWidgetItem(icon, row.label, sidebar);
    }
}

} // namespace SettingsStructure
