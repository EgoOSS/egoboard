#include "SnippetDialog.h"

#include "DesignTokens.h"
#include "HotkeyManager.h"
#include "SnippetManager.h"
#include "UiHelpers.h"

#include <KKeySequenceWidget>

#include <QApplication>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QResizeEvent>
#include <QSplitter>
#include <QVBoxLayout>

#include <limits>

SnippetDialog::SnippetDialog(SnippetManager *manager, const QString &clipboardText, QWidget *parent)
    : QDialog(parent)
    , m_manager(manager)
    , m_clipboard(clipboardText)
{
    setWindowTitle(tr("Snippets"));
    setAccessibleName(tr("Snippets"));
    setAccessibleDescription(tr("Create, edit, and expand reusable clipboard snippet templates."));
    resize(780, 480);
    setMinimumSize(480, 360); // narrow windows stack instead of clipping (R1)
    auto *layout = new QVBoxLayout(this);
    UiHelpers::styleDialog(this);

    m_splitter = new QSplitter(Qt::Horizontal, this);
    // Children stay whole: a pane collapsed to zero width has no way back.
    m_splitter->setChildrenCollapsible(false);
    auto *splitter = m_splitter;
    m_list = new QListWidget(splitter);
    m_list->setAccessibleName(tr("Saved snippets"));
    m_list->setMinimumWidth(160);
    UiHelpers::styleItemList(m_list);
    splitter->addWidget(m_list);

    // U13 empty state overlay for the snippet list.
    m_emptyState = UiHelpers::makeEmptyState(
        QStringLiteral("document-edit"), tr("No snippets yet"), tr("Fill the form and press Create."),
        m_list->viewport());
    m_emptyState->setAccessibleName(tr("Snippets empty state"));
    m_emptyState->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_emptyState->hide();
    m_list->viewport()->installEventFilter(this);

    auto *right = new QWidget(splitter);
    auto *form = new QVBoxLayout(right);
    auto *nameLabel = new QLabel(tr("Name:"), right);
    form->addWidget(nameLabel);
    m_name = new QLineEdit(right);
    m_name->setAccessibleName(tr("Snippet name"));
    m_name->setPlaceholderText(tr("e.g. git commit"));
    nameLabel->setBuddy(m_name);
    form->addWidget(m_name);

    auto *shortcutLabel = new QLabel(tr("Global shortcut (optional):"), right);
    form->addWidget(shortcutLabel);
    m_shortcut = new KKeySequenceWidget(right);
    m_shortcut->setAccessibleName(tr("Snippet global shortcut"));
    shortcutLabel->setBuddy(m_shortcut);
    m_shortcut->setToolTip(tr("Pressed anywhere: the snippet is expanded with the current "
                              "clipboard text and pasted into the focused window."));
    form->addWidget(m_shortcut);
    m_shortcutNote = UiHelpers::makeHint(QString(), right);
    form->addWidget(m_shortcutNote);

    auto *templateLabel = new QLabel(tr("Template (use {{clipboard}}, {{date}}, {{time}}, {{datetime}}):"), right);
    form->addWidget(templateLabel);
    m_template = new QPlainTextEdit(right);
    m_template->setAccessibleName(tr("Snippet template"));
    templateLabel->setBuddy(m_template);
    m_template->setPlaceholderText(tr("git commit -m \"{{clipboard}}\" [{{date}}]"));
    m_template->setMinimumHeight(100);
    form->addWidget(m_template);

    auto *previewLabel = new QLabel(tr("Preview (with current clipboard):"), right);
    form->addWidget(previewLabel);
    m_preview = new QPlainTextEdit(right);
    m_preview->setAccessibleName(tr("Expanded snippet preview"));
    previewLabel->setBuddy(m_preview);
    m_preview->setReadOnly(true);
    m_preview->setTabChangesFocus(true);
    m_preview->setMinimumHeight(100);
    form->addWidget(m_preview);

    auto *btnRow = new QHBoxLayout();
    auto *createBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("list-add")), tr("Create"), right);
    auto *updateBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("document-save")), tr("Save"), right);
    auto *deleteBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("edit-delete")), tr("Delete"), right);
    auto *insertBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("edit-paste")), tr("Copy Expanded"), right);
    insertBtn->setToolTip(tr("Expand with current clipboard and copy to clipboard"));
    UiHelpers::ensureControlHeight(createBtn);
    UiHelpers::ensureControlHeight(updateBtn);
    UiHelpers::ensureControlHeight(deleteBtn);
    UiHelpers::ensureControlHeight(insertBtn);
    UiHelpers::ensureControlHeight(m_name);
    UiHelpers::ensureControlHeight(m_shortcut);
    // Fix: capture text before emitting
    btnRow->addWidget(createBtn);
    btnRow->addWidget(updateBtn);
    btnRow->addWidget(deleteBtn);
    btnRow->addStretch(1);
    btnRow->addWidget(insertBtn);
    form->addLayout(btnRow);

    splitter->addWidget(right);
    splitter->setStretchFactor(1, 1);
    layout->addWidget(splitter, 1);

    auto *hint = UiHelpers::makeHint(
        tr("Placeholders: <code>{{clipboard}}</code> (current text, also {{text}}/{{selection}}), "
           "<code>{{date}}</code> YYYY-MM-DD, <code>{{time}}</code> HH:mm, "
           "<code>{{datetime}}</code> YYYY-MM-DD HH:mm:ss, <code>{{timestamp}}</code> ms. "
           "All local — no network."),
        this);
    layout->addWidget(hint);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    UiHelpers::styleDialogButtons(buttons);
    layout->addWidget(buttons);

    connect(m_list, &QListWidget::currentRowChanged, this, [this](int){ onSelectionChanged(); });
    connect(createBtn, &QPushButton::clicked, this, &SnippetDialog::onCreate);
    connect(updateBtn, &QPushButton::clicked, this, &SnippetDialog::onUpdate);
    connect(deleteBtn, &QPushButton::clicked, this, &SnippetDialog::onDelete);
    connect(insertBtn, &QPushButton::clicked, this, &SnippetDialog::onInsert);
    connect(m_template, &QPlainTextEdit::textChanged, this, &SnippetDialog::updatePreview);
    connect(m_name, &QLineEdit::textChanged, this, &SnippetDialog::updatePreview);
    connect(m_shortcut, &KKeySequenceWidget::keySequenceChanged, this,
            &SnippetDialog::updateShortcutNote);

    reload();
    if (m_list->count() > 0) m_list->setCurrentRow(0);
    applyLayoutForWidth(width());
}

void SnippetDialog::resizeEvent(QResizeEvent *event)
{
    QDialog::resizeEvent(event);
    applyLayoutForWidth(event->size().width());
}

void SnippetDialog::applyLayoutForWidth(int width)
{
    if (!m_splitter || !m_list)
        return;
    const bool stacked = DesignTokens::snippetStackedLayoutForWidth(width);
    if (stacked == m_stacked)
        return;
    m_stacked = stacked;
    m_splitter->setOrientation(stacked ? Qt::Vertical : Qt::Horizontal);
    // Stacked: the list becomes a short index above the form and the dialog
    // grows in height, because the form's minimums cannot fit into 480 px.
    m_list->setMinimumWidth(stacked ? 0 : 160);
    m_list->setMaximumHeight(stacked ? 120 : QWIDGETSIZE_MAX);
    if (m_template)
        m_template->setMinimumHeight(stacked ? 70 : 100);
    if (m_preview)
        m_preview->setMinimumHeight(stacked ? 70 : 100);
    setMinimumSize(stacked ? 420 : 480, stacked ? 600 : 360);
    m_splitter->setSizes(stacked ? QList<int>{120, 420} : QList<int>{200, 560});
}

void SnippetDialog::reload()
{
    m_list->clear();
    if (!m_manager) return;
    for (const auto &s : m_manager->snippets()) {
        auto *it = new QListWidgetItem(s.name, m_list);
        it->setData(Qt::UserRole, s.id);
        it->setToolTip(s.templateText);
    }
    if (m_list->count() == 0) {
        m_emptyState->setGeometry(m_list->viewport()->rect());
        m_emptyState->show();
    } else {
        m_emptyState->hide();
    }
}

void SnippetDialog::onSelectionChanged()
{
    auto *it = m_list->currentItem();
    if (!it) {
        m_currentId = 0;
        m_name->clear();
        m_template->clear();
        m_shortcut->setKeySequence(QKeySequence());
        updatePreview();
        updateShortcutNote();
        return;
    }
    const qint64 id = it->data(Qt::UserRole).toLongLong();
    m_currentId = id;
    if (auto s = m_manager->snippet(id)) {
        QSignalBlocker b1(m_name), b2(m_template), b3(m_shortcut);
        m_name->setText(s->name);
        m_template->setPlainText(s->templateText);
        m_shortcut->setKeySequence(QKeySequence::fromString(s->shortcut, QKeySequence::PortableText));
    }
    updatePreview();
    updateShortcutNote();
}

void SnippetDialog::updateShortcutNote()
{
    if (!m_shortcutNote)
        return;
    const QKeySequence sequence = m_shortcut->keySequence();
    if (sequence.isEmpty()) {
        m_shortcutNote->setText(tr("Not bound — the snippet is only reachable from the menu."));
        m_shortcutNote->setStyleSheet(QString()); // back to the hint role
        return;
    }

    // Check the editor's sequence against the stored snippets (this one
    // replaced), so duplicates, reserved keys and unusable sequences are
    // reported before saving.
    QVector<Snippet> snapshot = m_manager ? m_manager->snippets() : QVector<Snippet>{};
    const QString portable = sequence.toString(QKeySequence::PortableText);
    bool replaced = false;
    for (Snippet &snippet : snapshot) {
        if (snippet.id == m_currentId) {
            snippet.shortcut = portable;
            replaced = true;
        }
    }
    if (!replaced) {
        // Unsaved snippet: entered last, so a stored snippet keeps the sequence.
        Snippet draft;
        draft.id = std::numeric_limits<qint64>::max();
        draft.name = m_name->text().trimmed().isEmpty() ? tr("New snippet") : m_name->text().trimmed();
        draft.shortcut = portable;
        snapshot.append(draft);
    }
    const QVector<HotkeyManager::SnippetBinding> bindings =
        HotkeyManager::resolveSnippetShortcuts(snapshot, HotkeyManager::reservedSequences());
    QString problem;
    for (const HotkeyManager::SnippetBinding &binding : bindings) {
        if (binding.sequence.toString(QKeySequence::PortableText) != portable)
            continue;
        if (!binding.problem.isEmpty()) {
            problem = binding.problem;
            break;
        }
    }
    if (problem.isEmpty()) {
        m_shortcutNote->setText(tr("Pastes the expanded snippet into the focused window."));
        m_shortcutNote->setStyleSheet(QString()); // back to the hint role
    } else {
        m_shortcutNote->setText(problem);
        m_shortcutNote->setStyleSheet(UiHelpers::warningStyle());
    }
}

void SnippetDialog::updatePreview()
{
    const QString tmpl = m_template->toPlainText();
    const QString expanded = SnippetManager::expand(tmpl, m_clipboard);
    m_preview->setPlainText(expanded);
}

QString SnippetDialog::shortcutText() const
{
    return m_shortcut->keySequence().toString(QKeySequence::PortableText).trimmed();
}

void SnippetDialog::onCreate()
{
    const QString name = m_name->text().trimmed();
    const QString tmpl = m_template->toPlainText();
    if (name.isEmpty() || tmpl.isEmpty()) {
        QMessageBox::warning(this, tr("Snippet"), tr("Name and template are required."));
        return;
    }
    const qint64 id = m_manager->createSnippet(name, tmpl, shortcutText());
    if (id == 0) {
        QMessageBox::warning(this, tr("Snippet"), tr("Failed to create snippet."));
        return;
    }
    reload();
    for (int i = 0; i < m_list->count(); ++i) {
        if (m_list->item(i)->data(Qt::UserRole).toLongLong() == id) {
            m_list->setCurrentRow(i);
            break;
        }
    }
}

void SnippetDialog::onUpdate()
{
    // reload() clears the list, which fires currentRowChanged -> 
    // onSelectionChanged() and zeroes m_currentId. Remember the row (and its
    // form values) so the save can re-select it below; without this the form
    // is cleared by that first selection change.
    const qint64 savedId = m_currentId;
    if (savedId == 0) {
        onCreate();
        return;
    }
    const QString name = m_name->text().trimmed();
    const QString tmpl = m_template->toPlainText();
    if (name.isEmpty() || tmpl.isEmpty()) {
        QMessageBox::warning(this, tr("Snippet"), tr("Name and template are required."));
        return;
    }
    if (!m_manager->updateSnippet(savedId, name, tmpl, shortcutText())) {
        QMessageBox::warning(this, tr("Snippet"), tr("Update failed."));
        return;
    }
    reload();
    // Re-select the saved row and reload its form from storage. Blocking the
    // row change keeps onSelectionChanged() out; without this the form is
    // cleared by reload() and Copy Expanded reports an empty preview.
    for (int i = 0; i < m_list->count(); ++i) {
        if (m_list->item(i)->data(Qt::UserRole).toLongLong() == savedId) {
            QSignalBlocker b(m_list);
            m_list->setCurrentRow(i);
            break;
        }
    }
    onSelectionChanged();
}

void SnippetDialog::onDelete()
{
    if (m_currentId == 0) return;
    if (QMessageBox::question(this, tr("Snippet"), tr("Delete this snippet?")) != QMessageBox::Yes) return;
    if (!m_manager->deleteSnippet(m_currentId)) {
        QMessageBox::warning(this, tr("Snippet"), tr("Delete failed."));
        return;
    }
    m_currentId = 0;
    reload();
    if (m_list->count() > 0) m_list->setCurrentRow(0);
    else { m_name->clear(); m_template->clear(); m_shortcut->setKeySequence(QKeySequence()); updatePreview(); updateShortcutNote(); }
}

void SnippetDialog::onInsert()
{
    const QString expanded = SnippetManager::expand(m_template->toPlainText(), m_clipboard);
    if (expanded.isEmpty()) {
        QMessageBox::information(this, tr("Snippet"), tr("Preview is empty."));
        return;
    }
    emit insertRequested(expanded);
}

bool SnippetDialog::eventFilter(QObject *watched, QEvent *event)
{
    if (m_emptyState && watched == m_list->viewport() && event->type() == QEvent::Resize)
        m_emptyState->setGeometry(m_list->viewport()->rect());
    return QDialog::eventFilter(watched, event);
}
