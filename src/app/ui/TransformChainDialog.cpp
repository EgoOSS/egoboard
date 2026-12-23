#include "TransformChainDialog.h"

#include "DesignTokens.h"
#include "ScriptActionManager.h"
#include "UiHelpers.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QVBoxLayout>

TransformChainDialog::TransformChainDialog(const QString &inputText, ScriptActionManager *scripts, QWidget *parent)
    : QDialog(parent)
    , m_input(inputText)
    , m_scripts(scripts)
{
    setWindowTitle(tr("Transform Chain — live preview"));
    setAccessibleName(tr("Transform chain"));
    setAccessibleDescription(
        tr("Combine transforms in order and preview the resulting text before copying."));
    resize(860, 520);
    setMinimumSize(560, 400); // narrow windows compress instead of clipping (R1)

    auto *layout = new QVBoxLayout(this);
    UiHelpers::styleDialog(this);
    auto *splitter = new QSplitter(Qt::Horizontal, this);

    // Available
    auto *left = new QWidget(splitter);
    auto *leftLay = new QVBoxLayout(left);
    leftLay->addWidget(new QLabel(tr("Available transforms (double-click to add):"), left));
    m_available = new QListWidget(left);
    m_available->setObjectName(QStringLiteral("availableTransforms"));
    m_available->setAccessibleName(tr("Available transforms"));
    m_available->setAccessibleDescription(
        tr("Press Enter to add the highlighted transform to the chain"));
    UiHelpers::styleItemList(m_available);
    leftLay->addWidget(m_available, 1);

    // Chain
    auto *mid = new QWidget(splitter);
    auto *midLay = new QVBoxLayout(mid);
    midLay->addWidget(new QLabel(tr("Chain (in order):"), mid));
    m_chain = new QListWidget(mid);
    m_chain->setObjectName(QStringLiteral("transformChain"));
    m_chain->setAccessibleName(tr("Transform chain"));
    m_chain->setAccessibleDescription(
        tr("Applied top to bottom; Delete removes, Alt+Up and Alt+Down reorder"));
    UiHelpers::styleItemList(m_chain);
    m_chain->setDragDropMode(QAbstractItemView::InternalMove);
    // The chain list owns the keyboard reorder/remove keys (see eventFilter).
    m_chain->installEventFilter(this);
    midLay->addWidget(m_chain, 1);
    auto *upDown = new QHBoxLayout();
    auto *upBtn = new QPushButton(tr("↑ Up"), mid);
    auto *downBtn = new QPushButton(tr("↓ Down"), mid);
    auto *removeBtn = new QPushButton(tr("Remove"), mid);
    auto *clearBtn = new QPushButton(tr("Clear"), mid);
    UiHelpers::ensureControlHeight(upBtn);
    UiHelpers::ensureControlHeight(downBtn);
    UiHelpers::ensureControlHeight(removeBtn);
    UiHelpers::ensureControlHeight(clearBtn);
    upBtn->setAccessibleName(tr("Move the selected transform up"));
    downBtn->setAccessibleName(tr("Move the selected transform down"));
    removeBtn->setAccessibleName(tr("Remove the selected transform"));
    clearBtn->setAccessibleName(tr("Clear the transform chain"));
    upDown->addWidget(upBtn);
    upDown->addWidget(downBtn);
    upDown->addWidget(removeBtn);
    upDown->addWidget(clearBtn);
    upDown->addStretch(1);
    midLay->addLayout(upDown);

    splitter->addWidget(left);
    splitter->addWidget(mid);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 1);
    layout->addWidget(splitter, 1);

    // Preview
    auto *previewLabel = new QLabel(tr("Live preview:"), this);
    layout->addWidget(previewLabel);
    m_preview = new QPlainTextEdit(this);
    m_preview->setAccessibleName(tr("Transform chain live preview"));
    m_preview->setReadOnly(true);
    m_preview->setTabChangesFocus(true);
    previewLabel->setBuddy(m_preview);
    m_preview->setMinimumHeight(140);
    m_preview->setPlainText(m_input.left(8000));
    layout->addWidget(m_preview);

    m_error = new QLabel(this);
    m_error->setAccessibleName(tr("Transform error"));
    m_error->setStyleSheet(UiHelpers::warningStyle());
    m_error->setWordWrap(true);
    layout->addWidget(m_error);

    auto *hint = UiHelpers::makeHint(
        tr("Chain is applied top→bottom. Enter adds the highlighted transform, Delete removes the "
           "selected one, Alt+Up / Alt+Down reorder it. Scripts from "
           "<code>~/.local/share/egoboard/actions/*.js</code> are listed as [JS] rows if present."),
        this);
    layout->addWidget(hint);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Copy Result"));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    UiHelpers::styleDialogButtons(buttons);

    // Populate available
    for (const auto &d : TransformEngine::allDescriptors()) {
        auto *it = new QListWidgetItem(QStringLiteral("%1 — %2").arg(d.label, d.description), m_available);
        it->setData(Qt::UserRole, d.name);
        it->setData(Qt::UserRole + 1, QStringLiteral("builtin"));
        it->setToolTip(d.name);
    }
    // Scripts
    if (m_scripts) {
        for (const auto &a : m_scripts->actions()) {
            auto *it = new QListWidgetItem(tr("[JS] %1").arg(a.label), m_available);
            it->setData(Qt::UserRole, a.id);
            it->setData(Qt::UserRole + 1, QStringLiteral("script"));
            it->setToolTip(a.filePath + (a.matchPattern.isEmpty() ? QString() : tr(" — match: ") + a.matchPattern));
        }
        if (m_scripts->actions().isEmpty()) {
            auto *it = new QListWidgetItem(tr("(no JS actions — add .js files to ~/.local/share/egoboard/actions/)"), m_available);
            it->setFlags(it->flags() & ~Qt::ItemIsEnabled);
        }
    }

    connect(m_available, &QListWidget::itemActivated, this, [this](QListWidgetItem *it){
        if (!it) return;
        const QString name = it->data(Qt::UserRole).toString();
        const QString kind = it->data(Qt::UserRole + 1).toString();
        if (kind.isEmpty()) return;
        auto *ni = new QListWidgetItem(it->text(), m_chain);
        ni->setData(Qt::UserRole, name);
        ni->setData(Qt::UserRole + 1, kind);
        // Adding is a repeat action: the keyboard stays in the list to add more.
        m_available->setFocus(Qt::OtherFocusReason);
        rebuildPreview();
    });
    connect(m_chain, &QListWidget::itemActivated, this, [this](QListWidgetItem *it){
        Q_UNUSED(it)
        removeCurrent();
    });
    connect(m_chain->model(), &QAbstractItemModel::rowsMoved, this, [this](){ rebuildPreview(); });
    connect(upBtn, &QPushButton::clicked, this, &TransformChainDialog::moveUp);
    connect(downBtn, &QPushButton::clicked, this, &TransformChainDialog::moveDown);
    connect(removeBtn, &QPushButton::clicked, this, &TransformChainDialog::removeCurrent);
    connect(clearBtn, &QPushButton::clicked, this, [this]{
        m_chain->clear();
        m_chain->setFocus(Qt::OtherFocusReason);
        rebuildPreview();
    });

    rebuildPreview();
}

void TransformChainDialog::moveUp()
{
    const int row = m_chain->currentRow();
    if (row <= 0) return;
    auto *it = m_chain->takeItem(row);
    m_chain->insertItem(row - 1, it);
    m_chain->setCurrentRow(row - 1);
    // Both the buttons and Alt+Up land here: the chain list keeps the focus so
    // repeated keyboard reorders need no tabbing back.
    m_chain->setFocus(Qt::OtherFocusReason);
    rebuildPreview();
}

void TransformChainDialog::moveDown()
{
    const int row = m_chain->currentRow();
    if (row < 0 || row >= m_chain->count() - 1) return;
    auto *it = m_chain->takeItem(row);
    m_chain->insertItem(row + 1, it);
    m_chain->setCurrentRow(row + 1);
    m_chain->setFocus(Qt::OtherFocusReason);
    rebuildPreview();
}

void TransformChainDialog::removeCurrent()
{
    const int row = m_chain->currentRow();
    if (row < 0 || row >= m_chain->count())
        return;
    delete m_chain->takeItem(row);
    if (m_chain->count() > 0)
        m_chain->setCurrentRow(qMin(row, m_chain->count() - 1));
    m_chain->setFocus(Qt::OtherFocusReason);
    rebuildPreview();
}

bool TransformChainDialog::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_chain && event->type() == QEvent::KeyPress) {
        auto *keyEvent = static_cast<QKeyEvent *>(event);
        switch (keyEvent->key()) {
        case Qt::Key_Delete:
        case Qt::Key_Backspace:
            removeCurrent();
            return true;
        case Qt::Key_Up:
            if (keyEvent->modifiers() & Qt::AltModifier) {
                moveUp();
                return true;
            }
            break;
        case Qt::Key_Down:
            if (keyEvent->modifiers() & Qt::AltModifier) {
                moveDown();
                return true;
            }
            break;
        default:
            break;
        }
    }
    return QDialog::eventFilter(watched, event);
}

void TransformChainDialog::rebuildPreview()
{
    QString cur = m_input;
    QString error;
    for (int i = 0; i < m_chain->count(); ++i) {
        auto *it = m_chain->item(i);
        const QString name = it->data(Qt::UserRole).toString();
        const QString kind = it->data(Qt::UserRole + 1).toString();
        TransformEngine::Result r;
        if (kind == QLatin1String("script") && m_scripts) {
            auto sr = m_scripts->apply(name, cur);
            r.ok = sr.ok;
            r.output = sr.output;
            r.error = sr.error;
        } else {
            auto id = TransformEngine::idForName(name);
            if (!id.has_value()) {
                error = tr("Unknown transform: %1").arg(name);
                break;
            }
            r = TransformEngine::apply(*id, cur);
        }
        if (!r.ok) {
            error = r.error;
            // Keep partial preview up to failure point.
            // `cur` already holds the last successful output here.
            break;
        }
        cur = r.output;
    }
    m_preview->setPlainText(cur.left(200000)); // cap preview
    m_error->setText(error);
    m_error->setVisible(!error.isEmpty());
}

QString TransformChainDialog::resultText() const
{
    return m_preview->toPlainText();
}
