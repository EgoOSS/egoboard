#include "SettingsStructure.h"

#include "UiHelpers.h"

#include <QCoreApplication>
#include <QFont>
#include <QIcon>
#include <QListView>
#include <QListWidget>

namespace SettingsStructure {

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("SettingsStructure", text);
}

} // namespace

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
    auto *sidebar = new QListWidget(parent);
    sidebar->setViewMode(QListView::ListMode);
    sidebar->setFlow(QListView::TopToBottom);
    sidebar->setMovement(QListView::Static);
    sidebar->setWrapping(false);
    sidebar->setResizeMode(QListView::Adjust);
    sidebar->setIconSize(QSize(kSidebarIconSize, kSidebarIconSize));
    sidebar->setFixedWidth(kSidebarWideWidth);
    sidebar->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    sidebar->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    UiHelpers::styleItemList(sidebar);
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
