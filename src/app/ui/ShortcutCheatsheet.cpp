#include "ShortcutCheatsheet.h"

#include "DesignTokens.h"
#include "UiHelpers.h"

#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QTableWidget>
#include <QVBoxLayout>

namespace {
// Section title rows are separators, not shortcuts. QTableWidget's default
// navigation stops on every visual row, so Up/Down step over titles and every
// keyboard stop is a real shortcut row.
class ShortcutTable : public QTableWidget {
public:
    using QTableWidget::QTableWidget;

protected:
    void keyPressEvent(QKeyEvent *event) override
    {
        if (event->key() == Qt::Key_Home) {
            const int target = nearestShortcutRow(0, 1);
            if (target >= 0)
                setCurrentCell(target, 0);
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_End) {
            const int target = nearestShortcutRow(rowCount() - 1, -1);
            if (target >= 0)
                setCurrentCell(target, 0);
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_PageDown || event->key() == Qt::Key_PageUp) {
            const int dir = event->key() == Qt::Key_PageDown ? 1 : -1;
            QTableWidget::keyPressEvent(event);
            if (!isShortcutRow(currentRow())) {
                int target = nearestShortcutRow(currentRow() + dir, dir);
                if (target < 0)
                    target = nearestShortcutRow(currentRow() - dir, -dir);
                if (target >= 0)
                    setCurrentCell(target, 0);
            }
            return;
        }
        int delta = 0;
        switch (event->key()) {
        case Qt::Key_Down:
            delta = 1;
            break;
        case Qt::Key_Up:
            delta = -1;
            break;
        default:
            QTableWidget::keyPressEvent(event);
            return;
        }
        const int target = nearestShortcutRow(currentRow() + delta, delta);
        if (target >= 0)
            setCurrentCell(target, 0); // edges keep the current row: no wrap
    }

private:
    int nearestShortcutRow(int start, int delta) const
    {
        int row = start;
        while (row >= 0 && row < rowCount() && !isShortcutRow(row))
            row += delta;
        return (row >= 0 && row < rowCount()) ? row : -1;
    }

    bool isShortcutRow(int row) const
    {
        const QTableWidgetItem *item = this->item(row, 0);
        return item && (item->flags() & Qt::ItemIsSelectable);
    }
};
} // namespace

QList<ShortcutCheatsheet::Section> ShortcutCheatsheet::defaultSections()
{
    return {
        {tr("System shortcuts (change in Plasma's shortcut editor)"),
         {
             {QStringLiteral("Meta+V"), tr("Quick-paste popup")},
             {QStringLiteral("Meta+Shift+V"), tr("Show/hide the history window")},
             {QStringLiteral("Meta+Shift+D"), tr("Delete the newest capture")},
             {QStringLiteral("Meta+Shift+P"), tr("Pause/resume clipboard capture")},
         }},
        {tr("History window"),
         {
             {QStringLiteral("Ctrl+K"), tr("Command palette")},
             {QStringLiteral("Ctrl+F or /"), tr("Focus the search field")},
             {QStringLiteral("1–9"), tr("Paste the Nth visible entry")},
             {QStringLiteral("Alt+1…5"),
              tr("Focus search, list, preview, groups, timeline")},
             {QStringLiteral("Enter"), tr("Paste the selected entry (in search: the first match)")},
             {QStringLiteral("Shift+Enter"), tr("Paste and keep the history window open")},
             {QStringLiteral("Ctrl+C"), tr("Copy the selected entry without pasting")},
             {QStringLiteral("Delete"), tr("Move the selected entries to the trash")},
             {QStringLiteral("Esc"), tr("Clear search, then filters, then close")},
             {QStringLiteral("Enter/Space"), tr("On a focused filter chip: remove that one filter")},
             {QStringLiteral("?"), tr("This cheatsheet")},
         }},
        {tr("Quick-paste popup"),
         {
             {QStringLiteral("↑ / ↓"), tr("Move the selection")},
             {QStringLiteral("1–9"), tr("Paste by number")},
             {QStringLiteral("Enter"), tr("Paste the selected entry")},
             {QStringLiteral("Ctrl+C"), tr("Copy the selected entry without pasting")},
             {QStringLiteral("Esc"), tr("Close the popup")},
         }},
        {tr("Command palette"),
         {
             {QStringLiteral(">"), tr("Command mode (>tag, >export, >pause…)")},
             {QStringLiteral(">export"), tr("Export history by format")},
             {QStringLiteral(">dashboard"), tr("Usage dashboard (local aggregates)")},
             {QStringLiteral("Tab"), tr("Complete the suggestion")},
             {QStringLiteral("Enter"), tr("Run / paste")},
             {QStringLiteral("Esc"), tr("Close the palette")},
         }},
        {tr("Settings"),
         {
             {QStringLiteral("Settings ▸ Storage"),
              tr("ZIP/multi-file backup and restore; unencrypted CopyQ .cpq import")},
             {QStringLiteral("Ctrl+F (in Settings)"), tr("Focus the settings search")},
         }},
        {tr("Timeline strip"),
         {
             {QStringLiteral("← / →"), tr("Move the day cursor")},
             {QStringLiteral("Home / End"), tr("Oldest / newest day")},
             {QStringLiteral("Enter"), tr("Filter by the day (again: clear)")},
             {QStringLiteral("Esc"), tr("Clear the day filter")},
         }},
    };
}

ShortcutCheatsheet::ShortcutCheatsheet(const QList<Section> &sections, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Keyboard shortcuts"));
    setAccessibleName(tr("Keyboard shortcuts"));
    auto *layout = new QVBoxLayout(this);
    UiHelpers::styleDialog(this);

    int totalRows = 0;
    for (const Section &section : sections)
        totalRows += 1 + section.rows.size(); // title row + its shortcuts

    m_table = new ShortcutTable(totalRows, 2, this);
    m_table->setAccessibleName(tr("Keyboard shortcuts"));
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setFocusPolicy(Qt::StrongFocus);
    m_table->setAccessibleDescription(tr("Keyboard shortcuts reference table"));
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setVisible(false);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_table->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    UiHelpers::styleReferenceTable(m_table);

    const QFont keysFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    int row = 0;
    int firstShortcutRow = -1;
    for (const Section &section : sections) {
        auto *title = new QTableWidgetItem(section.title);
        QFont titleFont = title->font();
        titleFont.setWeight(QFont::DemiBold);
        title->setFont(titleFont);
        // Section titles are separators, not shortcuts: keyboard navigation
        // steps over them, so every stop on the way is a real row.
        title->setFlags(Qt::ItemIsEnabled);
        m_table->setItem(row, 0, title);
        m_table->setSpan(row, 0, 1, 2);
        if (firstShortcutRow < 0 && !section.rows.isEmpty())
            firstShortcutRow = row + 1;
        ++row;
        for (const auto &[keys, action] : section.rows) {
            auto *keysItem = new QTableWidgetItem(keys);
            keysItem->setFont(keysFont);
            m_table->setItem(row, 0, keysItem);
            m_table->setItem(row, 1, new QTableWidgetItem(action));
            ++row;
        }
    }

    layout->addWidget(m_table, 1);
    // The table is the dialog's focus target and starts on the first shortcut,
    // so arrow keys work the moment the cheatsheet opens.
    setFocusProxy(m_table);
    if (firstShortcutRow >= 0)
        m_table->setCurrentCell(firstShortcutRow, 0);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    UiHelpers::styleDialogButtons(buttons);
    layout->addWidget(buttons);
    resize(520, 480);
}

void ShortcutCheatsheet::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    if (m_table)
        m_table->setFocus(Qt::OtherFocusReason);
}
