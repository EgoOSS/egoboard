#pragma once

#include "ExportImportManager.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QDateEdit;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QRadioButton;
class QSpinBox;

// Small dialogs for JSON export/import and custom date-range filtering.
namespace ExportImportDialogs {

// Converts one stored PNG blob into JPEG bytes for the image export flow
// (core stays GUI-free, so this QImage-based step lives here). Sets
// *extension to "jpg"; an empty return with *error set aborts the run.
QByteArray encodeImageForExport(const QByteArray &storedPng, qint64 entryId, int jpegQuality,
                                QString *extension, QString *error);

// Canonical save path: appends the suggested name's extension (".json",
// ".csv", ...) when the user typed a path with no extension of its own.
// Pure and deterministic (QFileDialog::getSaveFileName does not guarantee one).
QString canonicalSavePath(const QString &path, const QString &suggestedName);

struct DateRange {
    bool isValid = false;
    qint64 fromMs = 0;
    qint64 toMs = 0;
};

class DateRangeDialog : public QDialog {
    Q_OBJECT
public:
    explicit DateRangeDialog(QWidget *parent = nullptr);

    DateRange range() const;

private:
    QDateEdit *m_from = nullptr;
    QDateEdit *m_to = nullptr;
    QLabel *m_rangeWarning = nullptr; // reversed-range note, shown while invalid
    QPushButton *m_okButton = nullptr; // disabled while the range is reversed
};

class ExportDialog : public QDialog {
    Q_OBJECT
public:
    enum Scope {
        Everything,
        PinnedOnly,
        GroupSubtree,
    };

    ExportDialog(class BookmarkManager *bookmarks, QWidget *parent);

    QString filePath() const;
    Scope scope() const;
    ExportImportManager::ExportFormat format() const;
    qint64 groupId() const;
    // Unchecked by default: sensitive entries are skipped and reported.
    bool includeSensitive() const;
    // Preselects a format (used by the palette's ">export markdown").
    void setFormat(ExportImportManager::ExportFormat format);

private:
    void pickPath();

    QLineEdit *m_pathEdit = nullptr;
    QRadioButton *m_allRadio = nullptr;
    QRadioButton *m_pinnedRadio = nullptr;
    QRadioButton *m_groupRadio = nullptr;
    QComboBox *m_groupCombo = nullptr;
    QComboBox *m_formatCombo = nullptr;
    QCheckBox *m_sensitiveCheck = nullptr;
};

// Image-only export (U17): dumps the stored PNG blobs of a scope into a
// folder plus a small manifest.json (metadata only, unless text is opted in).
// Entries without a stored blob are skipped and reported, never written as
// empty files; existing files are never overwritten.
class ImageExportDialog : public QDialog {
    Q_OBJECT
public:
    using Scope = ExportImportManager::ImageExportRequest::Scope;

    ImageExportDialog(class BookmarkManager *bookmarks, const QList<qint64> &selectedIds,
                      const FilterSpec &currentFilter, bool filterActive, QWidget *parent);

    Scope scope() const;
    qint64 groupId() const;
    QString folder() const;
    ExportImportManager::ImageExportRequest::ImageFileFormat fileFormat() const;
    int jpegQuality() const;
    bool includeSensitive() const;
    bool includeText() const;
    // Preselects a scope (the bulk bar starts on Selection, ">export images"
    // on the current filter).
    void setScope(Scope scope);

private:
    void pickFolder();

    QRadioButton *m_selectionRadio = nullptr;
    QRadioButton *m_filterRadio = nullptr;
    QRadioButton *m_allRadio = nullptr;
    QRadioButton *m_pinnedRadio = nullptr;
    QRadioButton *m_groupRadio = nullptr;
    QComboBox *m_groupCombo = nullptr;
    QLineEdit *m_folderEdit = nullptr;
    QComboBox *m_formatCombo = nullptr;
    QSpinBox *m_qualitySpin = nullptr;
    QCheckBox *m_sensitiveCheck = nullptr;
    QCheckBox *m_textCheck = nullptr;
};

class ImportDialog : public QDialog {
    Q_OBJECT
public:
    explicit ImportDialog(QWidget *parent);

    QString filePath() const;
    ExportImportManager::ImportMode mode() const;

private:
    void pickPath();

    QLineEdit *m_pathEdit = nullptr;
    QRadioButton *m_mergeRadio = nullptr;
    QRadioButton *m_overwriteRadio = nullptr;
    QRadioButton *m_skipRadio = nullptr;
};

// CopyQ `.cpq` scope preview (P2-C): shows the tabs + item counts found in
// the file so the user can confirm the scope before merging. No payload
// text is shown.
class CopyQImportDialog : public QDialog {
    Q_OBJECT
public:
    CopyQImportDialog(const QString &filePath,
                      const ExportImportManager::CopyQPreview &preview, QWidget *parent);

    ExportImportManager::ImportMode mode() const;

private:
    QRadioButton *m_mergeRadio = nullptr;
    QRadioButton *m_overwriteRadio = nullptr;
    QRadioButton *m_skipRadio = nullptr;
};

// Picks one of the automatic backups (newest first) and how to apply it.
class RestoreBackupDialog : public QDialog {
    Q_OBJECT
public:
    RestoreBackupDialog(const QStringList &backupPaths, QWidget *parent);

    QString selectedPath() const;
    ExportImportManager::ImportMode mode() const;
    bool restoreSettings() const;

private:
    QListWidget *m_list = nullptr;
    QRadioButton *m_overwriteRadio = nullptr;
    QRadioButton *m_mergeRadio = nullptr;
    QCheckBox *m_settingsCheck = nullptr;
};

} // namespace ExportImportDialogs
