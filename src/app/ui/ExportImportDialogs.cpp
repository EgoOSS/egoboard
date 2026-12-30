#include "ExportImportDialogs.h"

#include "BookmarkManager.h"

#include "DesignTokens.h"
#include "UiHelpers.h"

#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QSpinBox>
#include <QDateEdit>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QImage>
#include <QPainter>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

namespace ExportImportDialogs {

QString canonicalSavePath(const QString &path, const QString &suggestedName)
{
    if (path.trimmed().isEmpty() || !QFileInfo(path).suffix().isEmpty())
        return path;
    const QString suffix = QFileInfo(suggestedName).suffix();
    if (suffix.isEmpty())
        return path;
    return path + QLatin1Char('.') + suffix;
}

QByteArray encodeImageForExport(const QByteArray &storedPng, qint64 entryId, int jpegQuality,
                                QString *extension, QString *error)
{
    const auto trEncode = [](const char *text) {
        return QCoreApplication::translate("ExportImportDialogs", text);
    };
    QImage image = QImage::fromData(storedPng, "PNG");
    if (image.isNull()) {
        if (error)
            *error = trEncode("Cannot convert the image of entry %1: the stored data is not a "
                              "readable image.")
                         .arg(entryId);
        return {};
    }
    // JPEG has no alpha channel: flatten translucent pixels onto white instead
    // of letting them fall back to black.
    if (image.hasAlphaChannel()) {
        QImage opaque(image.size(), QImage::Format_RGB32);
        opaque.fill(Qt::white);
        QPainter painter(&opaque);
        painter.drawImage(0, 0, image);
        painter.end();
        image = opaque;
    }
    QByteArray out;
    QBuffer buffer(&out);
    if (!buffer.open(QIODevice::WriteOnly)
        || !image.save(&buffer, "JPEG", qBound(1, jpegQuality, 100))) {
        if (error)
            *error = trEncode("Cannot convert the image of entry %1 to JPEG.").arg(entryId);
        return {};
    }
    if (extension)
        *extension = QStringLiteral("jpg");
    return out;
}

DateRangeDialog::DateRangeDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Custom date range"));
    setAccessibleName(tr("Custom date range"));

    auto *layout = new QVBoxLayout(this);
    UiHelpers::styleDialog(this);
    auto *form = new QFormLayout();

    m_from = new QDateEdit(QDate::currentDate().addDays(-7), this);
    m_from->setAccessibleName(tr("Start date"));
    UiHelpers::ensureControlHeight(m_from);
    m_from->setCalendarPopup(true);
    m_from->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
    m_to = new QDateEdit(QDate::currentDate(), this);
    m_to->setAccessibleName(tr("End date"));
    UiHelpers::ensureControlHeight(m_to);
    m_to->setCalendarPopup(true);
    m_to->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));

    form->addRow(tr("From:"), m_from);
    form->addRow(tr("To:"), m_to);
    layout->addLayout(form);

    // A reversed range is a state, not a silent failure: say so inline and
    // keep Ok disabled until the dates are in order.
    m_rangeWarning = new QLabel(this);
    m_rangeWarning->setStyleSheet(UiHelpers::warningStyle());
    m_rangeWarning->setWordWrap(true);
    m_rangeWarning->hide();
    layout->addWidget(m_rangeWarning);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_okButton = buttons->button(QDialogButtonBox::Ok);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    UiHelpers::styleDialogButtons(buttons);
    layout->addWidget(buttons);

    const auto validateRange = [this] {
        const bool valid = m_from->date() <= m_to->date();
        if (m_okButton)
            m_okButton->setEnabled(valid);
        if (m_rangeWarning) {
            m_rangeWarning->setText(tr("The start date is after the end date."));
            m_rangeWarning->setVisible(!valid);
        }
    };
    connect(m_from, &QDateEdit::dateChanged, this, [validateRange] { validateRange(); });
    connect(m_to, &QDateEdit::dateChanged, this, [validateRange] { validateRange(); });
    validateRange();
}

DateRange DateRangeDialog::range() const
{
    DateRange result;
    if (m_from->date() > m_to->date())
        return result;
    result.isValid = true;
    result.fromMs = QDateTime(m_from->date(), QTime(0, 0)).toMSecsSinceEpoch();
    result.toMs = QDateTime(m_to->date(), QTime(23, 59, 59)).toMSecsSinceEpoch();
    return result;
}

ExportDialog::ExportDialog(BookmarkManager *bookmarks, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Export history"));
    setAccessibleName(tr("Export history"));

    auto *layout = new QVBoxLayout(this);
    UiHelpers::styleDialog(this);

    auto *scopeBox = new QGroupBox(tr("What to export"), this);
    auto *scopeLayout = new QVBoxLayout(scopeBox);
    m_allRadio = new QRadioButton(tr("Everything (all entries and groups)"), scopeBox);
    m_allRadio->setChecked(true);
    m_pinnedRadio = new QRadioButton(tr("Pinned entries only"), scopeBox);
    m_groupRadio = new QRadioButton(tr("A group and its subgroups:"), scopeBox);
    m_groupCombo = new QComboBox(scopeBox);
    m_groupCombo->setAccessibleName(tr("Export group"));
    for (const BookmarkGroup &group : bookmarks->groups())
        m_groupCombo->addItem(group.name, group.id);
    UiHelpers::ensureControlHeight(m_groupCombo);
    m_groupCombo->setEnabled(false);
    connect(m_groupRadio, &QRadioButton::toggled, m_groupCombo, &QComboBox::setEnabled);
    scopeLayout->addWidget(m_allRadio);
    scopeLayout->addWidget(m_pinnedRadio);
    scopeLayout->addWidget(m_groupRadio);
    scopeLayout->addWidget(m_groupCombo);
    layout->addWidget(scopeBox);

    auto *pathRow = new QHBoxLayout();
    m_pathEdit = new QLineEdit(this);
    m_pathEdit->setAccessibleName(tr("Export file path"));
    m_pathEdit->setPlaceholderText(tr("/path/to/egoboard-export.json"));
    UiHelpers::ensureControlHeight(m_pathEdit);
    auto *browse = new QPushButton(tr("Browse…"), this);
    browse->setAccessibleName(tr("Browse for export file"));
    UiHelpers::ensureControlHeight(browse);
    connect(browse, &QPushButton::clicked, this, &ExportDialog::pickPath);
    pathRow->addWidget(m_pathEdit, 1);
    pathRow->addWidget(browse);
    layout->addLayout(pathRow);

    auto *formatRow = new QHBoxLayout();
    auto *formatLabel = new QLabel(tr("Format:"), this);
    formatRow->addWidget(formatLabel);
    m_formatCombo = new QComboBox(this);
    m_formatCombo->setAccessibleName(tr("Export format"));
    formatLabel->setBuddy(m_formatCombo);
    UiHelpers::ensureControlHeight(m_formatCombo);
    m_formatCombo->addItem(tr("JSON — full backup, can be imported again"),
                           int(ExportImportManager::ExportFormat::Json));
    m_formatCombo->addItem(tr("Markdown — readable document"), int(ExportImportManager::ExportFormat::Markdown));
    m_formatCombo->addItem(tr("CSV — spreadsheet"), int(ExportImportManager::ExportFormat::Csv));
    m_formatCombo->addItem(tr("HTML — shareable page"), int(ExportImportManager::ExportFormat::Html));
    m_formatCombo->setToolTip(tr("Only JSON files can be imported back into Egoboard; the other "
                                 "formats export the entries for reading and sharing."));
    formatRow->addWidget(m_formatCombo, 1);
    layout->addLayout(formatRow);

    m_sensitiveCheck = new QCheckBox(tr("Include entries flagged sensitive"), this);
    m_sensitiveCheck->setToolTip(tr("When unchecked (default), sensitive entries are skipped "
                                    "and reported instead of written."));
    layout->addWidget(m_sensitiveCheck);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    UiHelpers::styleDialogButtons(buttons);
    layout->addWidget(buttons);
}

void ExportDialog::setFormat(ExportImportManager::ExportFormat format)
{
    const int index = m_formatCombo->findData(int(format));
    if (index >= 0)
        m_formatCombo->setCurrentIndex(index);
}

void ExportDialog::pickPath()
{
    QString filter = tr("Egoboard export (*.json);;All files (*)");
    QString suggested = QStringLiteral("egoboard-export.json");
    switch (format()) {
    case ExportImportManager::ExportFormat::Markdown:
        filter = tr("Markdown (*.md);;All files (*)");
        suggested = QStringLiteral("egoboard-history.md");
        break;
    case ExportImportManager::ExportFormat::Csv:
        filter = tr("CSV (*.csv);;All files (*)");
        suggested = QStringLiteral("egoboard-history.csv");
        break;
    case ExportImportManager::ExportFormat::Html:
        filter = tr("HTML (*.html);;All files (*)");
        suggested = QStringLiteral("egoboard-history.html");
        break;
    case ExportImportManager::ExportFormat::Json:
        break;
    }
    const QString path = QFileDialog::getSaveFileName(this, tr("Export to file"), suggested, filter);
    if (!path.isEmpty())
        m_pathEdit->setText(canonicalSavePath(path, suggested));
}

QString ExportDialog::filePath() const
{
    return m_pathEdit->text().trimmed();
}

ExportDialog::Scope ExportDialog::scope() const
{
    if (m_pinnedRadio->isChecked())
        return PinnedOnly;
    if (m_groupRadio->isChecked())
        return GroupSubtree;
    return Everything;
}

qint64 ExportDialog::groupId() const
{
    return m_groupCombo->currentData().toLongLong();
}

ExportImportManager::ExportFormat ExportDialog::format() const
{
    return static_cast<ExportImportManager::ExportFormat>(m_formatCombo->currentData().toInt());
}

bool ExportDialog::includeSensitive() const
{
    return m_sensitiveCheck && m_sensitiveCheck->isChecked();
}

ImportDialog::ImportDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Import history"));
    setAccessibleName(tr("Import history"));

    auto *layout = new QVBoxLayout(this);
    UiHelpers::styleDialog(this);

    auto *pathRow = new QHBoxLayout();
    m_pathEdit = new QLineEdit(this);
    m_pathEdit->setAccessibleName(tr("Import file path"));
    m_pathEdit->setPlaceholderText(tr("/path/to/egoboard-export.json"));
    UiHelpers::ensureControlHeight(m_pathEdit);
    auto *browse = new QPushButton(tr("Browse…"), this);
    browse->setAccessibleName(tr("Browse for import file"));
    UiHelpers::ensureControlHeight(browse);
    connect(browse, &QPushButton::clicked, this, &ImportDialog::pickPath);
    pathRow->addWidget(m_pathEdit, 1);
    pathRow->addWidget(browse);
    layout->addLayout(pathRow);

    auto *modeBox = new QGroupBox(tr("Conflict handling"), this);
    auto *modeLayout = new QVBoxLayout(modeBox);
    m_mergeRadio = new QRadioButton(
        tr("Merge — keep the newer copy of duplicates and combine groups"), modeBox);
    m_mergeRadio->setChecked(true);
    m_overwriteRadio =
        new QRadioButton(tr("Overwrite — replace the whole local history"), modeBox);
    m_skipRadio = new QRadioButton(tr("Skip — only add entries not in the local history"),
                                   modeBox);
    modeLayout->addWidget(m_mergeRadio);
    modeLayout->addWidget(m_overwriteRadio);
    modeLayout->addWidget(m_skipRadio);
    layout->addWidget(modeBox);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    UiHelpers::styleDialogButtons(buttons);
    layout->addWidget(buttons);
}

void ImportDialog::pickPath()
{
    const QString path =
        QFileDialog::getOpenFileName(this, tr("Import from file"), QString(),
                                     tr("Egoboard export (*.json);;All files (*)"));
    if (!path.isEmpty())
        m_pathEdit->setText(path);
}

QString ImportDialog::filePath() const
{
    return m_pathEdit->text().trimmed();
}

ExportImportManager::ImportMode ImportDialog::mode() const
{
    if (m_overwriteRadio->isChecked())
        return ExportImportManager::ImportMode::Overwrite;
    if (m_skipRadio->isChecked())
        return ExportImportManager::ImportMode::SkipDuplicates;
    return ExportImportManager::ImportMode::Merge;
}

CopyQImportDialog::CopyQImportDialog(const QString &filePath,
                                     const ExportImportManager::CopyQPreview &preview,
                                     QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Import CopyQ export"));
    setAccessibleName(tr("Import CopyQ export"));

    auto *layout = new QVBoxLayout(this);
    UiHelpers::styleDialog(this);
    layout->addWidget(new QLabel(tr("File: %1").arg(QFileInfo(filePath).fileName()), this));

    auto *list = new QListWidget(this);
    list->setAccessibleName(tr("CopyQ tabs"));
    UiHelpers::styleItemList(list);
    list->setAccessibleName(tr("CopyQ tabs preview"));
    list->setSelectionMode(QAbstractItemView::NoSelection);
    list->setAlternatingRowColors(true);
    for (const QString &tab : preview.tabs) {
        const int count = preview.itemsPerTab.value(tab, 0);
        auto *item = new QListWidgetItem(
            tr("%1 — %n item(s)", nullptr, count).arg(tab), list);
        item->setToolTip(tr("%1 items in the CopyQ tab “%2”.").arg(count).arg(tab));
    }
    if (list->count() == 0)
        list->addItem(tr("No tabs found."));
    layout->addWidget(list, 1);
    auto *total = new QLabel(tr("%n item(s) in %1 tab(s).", nullptr, preview.totalItems)
                                 .arg(preview.tabs.size()),
                             this);
    layout->addWidget(total);

    auto *modeBox = new QGroupBox(tr("Conflict handling"), this);
    auto *modeLayout = new QVBoxLayout(modeBox);
    m_mergeRadio = new QRadioButton(
        tr("Merge — keep the newer copy of duplicates"), modeBox);
    m_mergeRadio->setChecked(true);
    m_overwriteRadio = new QRadioButton(
        tr("Overwrite — replace the current history (groups are kept)"), modeBox);
    m_skipRadio = new QRadioButton(tr("Skip — only add entries not in the local history"),
                                   modeBox);
    modeLayout->addWidget(m_mergeRadio);
    modeLayout->addWidget(m_overwriteRadio);
    modeLayout->addWidget(m_skipRadio);
    layout->addWidget(modeBox);
    auto *copyqNote = UiHelpers::makeHint(
        tr("Imports stay on this device. Sensitive-looking entries are flagged; encrypted "
           "CopyQ exports must be re-exported without a password first."),
        this);
    layout->addWidget(copyqNote);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    UiHelpers::styleDialogButtons(buttons);
    layout->addWidget(buttons);
}

ExportImportManager::ImportMode CopyQImportDialog::mode() const
{
    if (m_overwriteRadio->isChecked())
        return ExportImportManager::ImportMode::Overwrite;
    if (m_skipRadio->isChecked())
        return ExportImportManager::ImportMode::SkipDuplicates;
    return ExportImportManager::ImportMode::Merge;
}

RestoreBackupDialog::RestoreBackupDialog(const QStringList &backupPaths, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Restore from backup"));
    setAccessibleName(tr("Restore from backup"));

    auto *layout = new QVBoxLayout(this);
    UiHelpers::styleDialog(this);

    m_list = new QListWidget(this);
    m_list->setAccessibleName(tr("Available backups"));
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    // The shared quiet list style: the framed alternating-row look was the
    // only raw QListWidget left in the app.
    UiHelpers::styleItemList(m_list);
    for (const QString &path : backupPaths) {
        const QFileInfo info(path);
        const QString when = info.lastModified().toString(
            QLocale::system().dateTimeFormat(QLocale::ShortFormat));
        auto *item = new QListWidgetItem(
            tr("%1 — %2").arg(when, QLocale::system().formattedDataSize(info.size())), m_list);
        item->setData(Qt::UserRole, path);
    }
    if (m_list->count() > 0)
        m_list->setCurrentRow(0); // newest first
    layout->addWidget(m_list, 1);

    auto *modeBox = new QGroupBox(tr("How to apply it"), this);
    auto *modeLayout = new QVBoxLayout(modeBox);
    m_overwriteRadio = new QRadioButton(
        tr("Replace the current history with the backup"), modeBox);
    m_overwriteRadio->setChecked(true);
    m_mergeRadio = new QRadioButton(
        tr("Merge — keep the newer copy of duplicates and combine groups"), modeBox);
    modeLayout->addWidget(m_overwriteRadio);
    modeLayout->addWidget(m_mergeRadio);
    layout->addWidget(modeBox);
    m_settingsCheck = new QCheckBox(tr("Also restore settings from this backup"), this);
    m_settingsCheck->setAccessibleName(tr("Restore settings from backup"));
    m_settingsCheck->setChecked(true);
    layout->addWidget(m_settingsCheck);
    const auto updateSettingsAvailability = [this] {
        const QString path = selectedPath();
        const QString suffix = QFileInfo(path).suffix().toLower();
        const bool hasSettings = suffix == QLatin1String("zip")
            || suffix == QLatin1String("backup");
        m_settingsCheck->setEnabled(hasSettings && m_overwriteRadio->isChecked());
        if (!hasSettings)
            m_settingsCheck->setChecked(false);
    };
    connect(m_list, &QListWidget::currentRowChanged, this,
            [updateSettingsAvailability] { updateSettingsAvailability(); });
    connect(m_overwriteRadio, &QRadioButton::toggled, this,
            [updateSettingsAvailability] { updateSettingsAvailability(); });
    updateSettingsAvailability();
    // A destructive-action note gets the shared warning treatment, not the
    // quiet fine-print look of the informational hints.
    auto *restoreNote = UiHelpers::makeHint(
        tr("Replacing cannot be undone. The current history and settings are not backed "
           "up automatically before a restore."),
        this);
    restoreNote->setStyleSheet(UiHelpers::warningStyle());
    layout->addWidget(restoreNote);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    UiHelpers::styleDialogButtons(buttons);
    layout->addWidget(buttons);
}

QString RestoreBackupDialog::selectedPath() const
{
    const QListWidgetItem *item = m_list->currentItem();
    return item ? item->data(Qt::UserRole).toString() : QString();
}

ExportImportManager::ImportMode RestoreBackupDialog::mode() const
{
    return m_overwriteRadio->isChecked() ? ExportImportManager::ImportMode::Overwrite
                                         : ExportImportManager::ImportMode::Merge;
}

bool RestoreBackupDialog::restoreSettings() const
{
    return m_settingsCheck && m_settingsCheck->isChecked()
        && m_overwriteRadio->isChecked();
}

ImageExportDialog::ImageExportDialog(BookmarkManager *bookmarks, const QList<qint64> &selectedIds,
                                     const FilterSpec &currentFilter, bool filterActive,
                                     QWidget *parent)
    : QDialog(parent)
{
    Q_UNUSED(currentFilter);
    setWindowTitle(tr("Export images"));
    setAccessibleName(tr("Export images"));

    auto *layout = new QVBoxLayout(this);
    UiHelpers::styleDialog(this);

    auto *scopeBox = new QGroupBox(tr("Which images"), this);
    auto *scopeLayout = new QVBoxLayout(scopeBox);
    m_selectionRadio = new QRadioButton(
        tr("Selected entries (%n image candidates)", nullptr, selectedIds.size()), scopeBox);
    m_selectionRadio->setEnabled(!selectedIds.isEmpty());
    m_filterRadio = new QRadioButton(tr("Current list filter"), scopeBox);
    m_filterRadio->setEnabled(filterActive);
    m_allRadio = new QRadioButton(tr("Everything (all images in history)"), scopeBox);
    m_pinnedRadio = new QRadioButton(tr("Pinned entries only"), scopeBox);
    m_groupRadio = new QRadioButton(tr("A group and its subgroups:"), scopeBox);
    m_groupCombo = new QComboBox(scopeBox);
    m_groupCombo->setAccessibleName(tr("Image export group"));
    for (const BookmarkGroup &group : bookmarks->groups())
        m_groupCombo->addItem(group.name, group.id);
    UiHelpers::ensureControlHeight(m_groupCombo);
    m_groupCombo->setEnabled(false);
    connect(m_groupRadio, &QRadioButton::toggled, m_groupCombo, &QComboBox::setEnabled);
    scopeLayout->addWidget(m_selectionRadio);
    scopeLayout->addWidget(m_filterRadio);
    scopeLayout->addWidget(m_allRadio);
    scopeLayout->addWidget(m_pinnedRadio);
    scopeLayout->addWidget(m_groupRadio);
    scopeLayout->addWidget(m_groupCombo);
    layout->addWidget(scopeBox);

    auto *folderRow = new QHBoxLayout();
    auto *folderLabel = new QLabel(tr("Folder:"), this);
    folderRow->addWidget(folderLabel);
    m_folderEdit = new QLineEdit(this);
    m_folderEdit->setAccessibleName(tr("Image export folder"));
    folderLabel->setBuddy(m_folderEdit);
    m_folderEdit->setPlaceholderText(tr("/path/to/egoboard-images"));
    UiHelpers::ensureControlHeight(m_folderEdit);
    auto *browse = new QPushButton(QIcon::fromTheme(QStringLiteral("folder-open")),
                                   tr("Browse…"), this);
    browse->setAccessibleName(tr("Browse for image export folder"));
    UiHelpers::ensureControlHeight(browse);
    connect(browse, &QPushButton::clicked, this, &ImageExportDialog::pickFolder);
    folderRow->addWidget(m_folderEdit, 1);
    folderRow->addWidget(browse);
    layout->addLayout(folderRow);

    m_sensitiveCheck = new QCheckBox(tr("Include entries flagged sensitive"), this);
    m_sensitiveCheck->setToolTip(tr("When unchecked (default), sensitive images are skipped "
                                    "and reported instead of written."));
    layout->addWidget(m_sensitiveCheck);
    m_textCheck = new QCheckBox(tr("Include text payloads in manifest.json"), this);
    m_textCheck->setToolTip(tr("The manifest otherwise carries metadata only (source app, "
                               "time, tags, OCR text). Check this only when a local tool "
                               "needs the payloads for indexing."));
    layout->addWidget(m_textCheck);

    auto *formatRow = new QHBoxLayout();
    auto *formatLabel = new QLabel(tr("Format:"), this);
    formatRow->addWidget(formatLabel);
    m_formatCombo = new QComboBox(this);
    m_formatCombo->setAccessibleName(tr("Image export format"));
    formatLabel->setBuddy(m_formatCombo);
    m_formatCombo->addItem(tr("PNG — as stored"),
                           int(ExportImportManager::ImageExportRequest::ImageFileFormat::Png));
    m_formatCombo->addItem(tr("JPEG — converted"),
                           int(ExportImportManager::ImageExportRequest::ImageFileFormat::Jpeg));
    m_formatCombo->setToolTip(tr("PNG writes the stored image untouched. JPEG re-encodes it "
                                 "(transparency is flattened onto white)."));
    formatRow->addWidget(m_formatCombo, 1);
    auto *qualityLabel = new QLabel(tr("Quality:"), this);
    formatRow->addWidget(qualityLabel);
    m_qualitySpin = new QSpinBox(this);
    m_qualitySpin->setAccessibleName(tr("JPEG quality"));
    qualityLabel->setBuddy(m_qualitySpin);
    UiHelpers::ensureControlHeight(m_qualitySpin);
    UiHelpers::ensureControlHeight(m_formatCombo);
    m_qualitySpin->setRange(1, 100);
    m_qualitySpin->setValue(85);
    m_qualitySpin->setEnabled(false);
    m_qualitySpin->setToolTip(tr("JPEG quality (PNG ignores it)."));
    formatRow->addWidget(m_qualitySpin);
    connect(m_formatCombo, &QComboBox::currentIndexChanged, this, [this](int index) {
        m_qualitySpin->setEnabled(
            m_formatCombo->itemData(index).toInt()
            == int(ExportImportManager::ImageExportRequest::ImageFileFormat::Jpeg));
    });
    layout->addLayout(formatRow);

    layout->addWidget(UiHelpers::makeHint(
        tr("Writes one image file per stored image plus <code>manifest.json</code> "
           "(source app, capture time, tags, OCR text). Entries without a stored image are "
           "skipped and reported. Existing files are never overwritten; canceling writes no "
           "manifest."),
        this));

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    UiHelpers::styleDialogButtons(buttons);
    layout->addWidget(buttons);

    // Default to the widest sensible scope: the selection when there is one,
    // otherwise the whole history (callers override via setScope).
    if (!selectedIds.isEmpty())
        m_selectionRadio->setChecked(true);
    else
        m_allRadio->setChecked(true);
}

void ImageExportDialog::setScope(Scope scope)
{
    QRadioButton *target = m_allRadio;
    switch (scope) {
    case Scope::Selection:
        target = m_selectionRadio->isEnabled() ? m_selectionRadio : m_allRadio;
        break;
    case Scope::CurrentFilter:
        target = m_filterRadio->isEnabled() ? m_filterRadio : m_allRadio;
        break;
    case Scope::PinnedOnly:
        target = m_pinnedRadio;
        break;
    case Scope::GroupSubtree:
        target = m_groupRadio;
        break;
    case Scope::Everything:
        target = m_allRadio;
        break;
    }
    target->setChecked(true);
}

void ImageExportDialog::pickFolder()
{
    const QString dir = QFileDialog::getExistingDirectory(this, tr("Image export folder"),
                                                          m_folderEdit->text().trimmed());
    if (!dir.isEmpty())
        m_folderEdit->setText(dir);
}

ImageExportDialog::Scope ImageExportDialog::scope() const
{
    if (m_selectionRadio->isChecked())
        return Scope::Selection;
    if (m_filterRadio->isChecked())
        return Scope::CurrentFilter;
    if (m_pinnedRadio->isChecked())
        return Scope::PinnedOnly;
    if (m_groupRadio->isChecked())
        return Scope::GroupSubtree;
    return Scope::Everything;
}

qint64 ImageExportDialog::groupId() const
{
    return m_groupCombo->currentData().toLongLong();
}

QString ImageExportDialog::folder() const
{
    return m_folderEdit->text().trimmed();
}

ExportImportManager::ImageExportRequest::ImageFileFormat ImageExportDialog::fileFormat() const
{
    return static_cast<ExportImportManager::ImageExportRequest::ImageFileFormat>(
        m_formatCombo->currentData().toInt());
}

int ImageExportDialog::jpegQuality() const
{
    return m_qualitySpin->value();
}

bool ImageExportDialog::includeSensitive() const
{
    return m_sensitiveCheck->isChecked();
}

bool ImageExportDialog::includeText() const
{
    return m_textCheck->isChecked();
}

} // namespace ExportImportDialogs
