#include <QtTest>
#include "SnippetDialog.h"
#include "SnippetManager.h"
#include "DesignTokens.h"
#include "UiHelpers.h"
#include "StorageManager.h"
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QDialogButtonBox>
#include <QBoxLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <KKeySequenceWidget>
#include <QRandomGenerator>

class TestSnippets : public QObject {
    Q_OBJECT
private slots:
    void init();
    void createAndFetch();
    void expandPlaceholders();
    void expandCaseInsensitiveAndWhitespace();
    void updateAndDelete();
    void expandSnippet();
    void validatesWritesAndEmitsChanges();
    void preservesUnknownPlaceholders();
    void doesNotRescanClipboardText();
    void enforcesTemplateAndOutputCaps();
    void cleanupTestCase();
    void dialogPolishHeightsAndShell();
    void dialogCreatePreviewAndInsertFlow();
    void expandCapsBeforeAppendingClipboard();

private:
    QTemporaryDir m_dir;
    StorageManager *m_storage = nullptr;
    SnippetManager *m_mgr = nullptr;
};

void TestSnippets::init()
{
    delete m_mgr;
    delete m_storage;
    const QString path = m_dir.filePath(QStringLiteral("snip-%1.db").arg(QRandomGenerator::global()->generate64()));
    m_storage = new StorageManager(path);
    m_mgr = new SnippetManager(m_storage->database());
}

void TestSnippets::cleanupTestCase()
{
    delete m_mgr;
    m_mgr = nullptr;
    delete m_storage; // final fixture; without this LSAN flags it at exit
    m_storage = nullptr;
}

void TestSnippets::createAndFetch()
{
    const qint64 id = m_mgr->createSnippet(QStringLiteral("git commit"), QStringLiteral("git commit -m \"{{clipboard}}\" [{{date}}]"), QStringLiteral("gcm"));
    QVERIFY(id != 0);
    auto s = m_mgr->snippet(id);
    QVERIFY(s.has_value());
    QCOMPARE(s->name, QStringLiteral("git commit"));
    QCOMPARE(s->templateText, QStringLiteral("git commit -m \"{{clipboard}}\" [{{date}}]"));
    QCOMPARE(m_mgr->snippets().size(), 1);
}

void TestSnippets::expandPlaceholders()
{
    const QString out = SnippetManager::expand(QStringLiteral("hi {{clipboard}} [{{date}}] {{time}} {{datetime}} {{timestamp}}"), QStringLiteral("world"));
    QVERIFY(out.startsWith(QStringLiteral("hi world [")));
    QVERIFY(out.contains(QStringLiteral("world")));
    // timestamp is numeric
    QVERIFY(out.contains(QRegularExpression(QStringLiteral("\\d{13}"))));
}

void TestSnippets::expandCaseInsensitiveAndWhitespace()
{
    QCOMPARE(SnippetManager::expand(QStringLiteral("x{{ clipboard }}y"), QStringLiteral("A")), QStringLiteral("xAy"));
    QCOMPARE(SnippetManager::expand(QStringLiteral("{{TEXT}}"), QStringLiteral("hi")), QStringLiteral("hi"));
    QCOMPARE(SnippetManager::expand(QStringLiteral("{{selection}}"), QStringLiteral("foo")), QStringLiteral("foo"));
}

void TestSnippets::updateAndDelete()
{
    const qint64 id = m_mgr->createSnippet(QStringLiteral("a"), QStringLiteral("t1"), {});
    QVERIFY(m_mgr->updateSnippet(id, QStringLiteral("a2"), QStringLiteral("t2"), QStringLiteral("s")));
    QCOMPARE(m_mgr->snippet(id)->name, QStringLiteral("a2"));
    QVERIFY(m_mgr->deleteSnippet(id));
    QVERIFY(!m_mgr->snippet(id).has_value());
    QCOMPARE(m_mgr->snippets().size(), 0);
}

void TestSnippets::expandSnippet()
{
    const qint64 id = m_mgr->createSnippet(QStringLiteral("wrap"), QStringLiteral("[{{clipboard}}]"), {});
    const QString out = m_mgr->expandSnippet(id, QStringLiteral("hello"));
    QCOMPARE(out, QStringLiteral("[hello]"));
    QVERIFY(m_mgr->expandSnippet(99999, QStringLiteral("hi")).isEmpty());
}

void TestSnippets::validatesWritesAndEmitsChanges()
{
    QSignalSpy changedSpy(m_mgr, &SnippetManager::snippetsChanged);

    QCOMPARE(m_mgr->createSnippet(QStringLiteral("   "), QStringLiteral("template")), qint64(0));
    QCOMPARE(m_mgr->createSnippet(QStringLiteral("name"), QString()), qint64(0));
    QCOMPARE(changedSpy.count(), 0);

    const qint64 id = m_mgr->createSnippet(QStringLiteral("  trimmed name  "), QStringLiteral("template"),
                                           QStringLiteral("  shortcut  "));
    QVERIFY(id > 0);
    QCOMPARE(changedSpy.count(), 1);
    const auto created = m_mgr->snippet(id);
    QVERIFY(created.has_value());
    QCOMPARE(created->name, QStringLiteral("trimmed name"));
    QCOMPARE(created->shortcut, QStringLiteral("shortcut"));

    QVERIFY(m_mgr->updateSnippet(id, QStringLiteral("  updated  "), QStringLiteral("new template"),
                                 QStringLiteral("  new  ")));
    QCOMPARE(changedSpy.count(), 2);
    const auto updated = m_mgr->snippet(id);
    QVERIFY(updated.has_value());
    QCOMPARE(updated->name, QStringLiteral("updated"));
    QCOMPARE(updated->shortcut, QStringLiteral("new"));

    QVERIFY(!m_mgr->updateSnippet(99999, QStringLiteral("missing"), QStringLiteral("template"), {}));
    QVERIFY(!m_mgr->deleteSnippet(99999));
    QCOMPARE(changedSpy.count(), 2);
    QVERIFY(m_mgr->deleteSnippet(id));
    QCOMPARE(changedSpy.count(), 3);
}

void TestSnippets::preservesUnknownPlaceholders()
{
    QCOMPARE(SnippetManager::expand(QStringLiteral("{{unknown}} / {{ clipboard }} / {{x-y}}"),
                                    QStringLiteral("value")),
             QStringLiteral("{{unknown}} / value / {{x-y}}"));
    QCOMPARE(SnippetManager::expand(QString(), QStringLiteral("ignored")), QString());
    QCOMPARE(SnippetManager::expand(QStringLiteral("literal text"), QStringLiteral("ignored")),
             QStringLiteral("literal text"));
}

void TestSnippets::doesNotRescanClipboardText()
{
    // The clipboard payload is user content: a placeholder-looking string in
    // it must pass through untouched, not expand as if it were template text.
    QCOMPARE(SnippetManager::expand(QStringLiteral("{{clipboard}}"), QStringLiteral("{{date}}")),
             QStringLiteral("{{date}}"));
    QCOMPARE(SnippetManager::expand(QStringLiteral("[{{text}}]"), QStringLiteral("{{selection}}")),
             QStringLiteral("[{{selection}}]"));
    // A template with only literal braces is returned unchanged.
    QCOMPARE(SnippetManager::expand(QStringLiteral("literal {{clipboard}}"), QStringLiteral("{{ts}}")),
             QStringLiteral("literal {{ts}}"));
}

void TestSnippets::enforcesTemplateAndOutputCaps()
{
    // Template cap: create/update refuse templates above 64 kB.
    const QString huge(SnippetManager::kMaxTemplateBytes + 1, QLatin1Char('a'));
    QCOMPARE(m_mgr->createSnippet(QStringLiteral("huge"), huge), 0);
    const qint64 id =
        m_mgr->createSnippet(QStringLiteral("ok"), QStringLiteral("{{clipboard}}"));
    QVERIFY(id != 0);
    QVERIFY(!m_mgr->updateSnippet(id, QStringLiteral("ok"), huge, {}));

    // Output cap: expansion truncates at 1 MiB whatever the clipboard holds.
    const QString bigClipboard(SnippetManager::kMaxExpandedChars + 100, QLatin1Char('x'));
    const QString out =
        SnippetManager::expand(QStringLiteral("{{clipboard}}"), bigClipboard);
    QCOMPARE(out.size(), SnippetManager::kMaxExpandedChars);
}

namespace {
QPushButton *buttonByText(QWidget *root, const QString &needle)
{
    for (QPushButton *button : root->findChildren<QPushButton *>()) {
        if (button->text().contains(needle, Qt::CaseInsensitive))
            return button;
    }
    return nullptr;
}
QPlainTextEdit *editableTemplate(QWidget *root)
{
    for (QPlainTextEdit *edit : root->findChildren<QPlainTextEdit *>()) {
        if (!edit->isReadOnly())
            return edit;
    }
    return nullptr;
}
QPlainTextEdit *readOnlyPreview(QWidget *root)
{
    for (QPlainTextEdit *edit : root->findChildren<QPlainTextEdit *>()) {
        if (edit->isReadOnly())
            return edit;
    }
    return nullptr;
}
} // namespace

void TestSnippets::dialogPolishHeightsAndShell()
{
    // The polished dialog shell: shared window margin/section gap and the
    // 32 px floor on every form control and button (UiHelpers helpers).
    SnippetDialog dialog(m_mgr, QStringLiteral("WORLD"));
    dialog.resize(780, 480);
    dialog.show();
    QVERIFY(dialog.layout());
    QCOMPARE(dialog.layout()->contentsMargins().left(), DesignTokens::windowMargin());
    QCOMPARE(dialog.layout()->contentsMargins().top(), DesignTokens::windowMargin());
    auto *box = qobject_cast<QBoxLayout *>(dialog.layout());
    QVERIFY(box);
    QCOMPARE(box->spacing(), DesignTokens::sectionSpacing());

    for (const QString &label :
         {QStringLiteral("Create"), QStringLiteral("Save"), QStringLiteral("Delete"),
          QStringLiteral("Copy Expanded")}) {
        QPushButton *button = buttonByText(&dialog, label);
        QVERIFY2(button, qPrintable(label));
        QVERIFY2(button->minimumHeight() >= DesignTokens::TouchTargetCompact,
                 qPrintable(label));
    }
    for (QAbstractButton *button :
         dialog.findChild<QDialogButtonBox *>()->buttons())
        QVERIFY(button->minimumHeight() >= DesignTokens::TouchTargetCompact);

    auto *name = dialog.findChild<QLineEdit *>();
    QVERIFY(name);
    QVERIFY(!dialog.accessibleName().isEmpty());
    QVERIFY(!name->accessibleName().isEmpty());
    QVERIFY(name->minimumHeight() >= DesignTokens::TouchTargetCompact);
    auto *shortcut = dialog.findChild<KKeySequenceWidget *>();
    QVERIFY(shortcut);
    QVERIFY(!shortcut->accessibleName().isEmpty());
    QVERIFY(shortcut->minimumHeight() >= DesignTokens::TouchTargetCompact);
    auto *list = dialog.findChild<QListWidget *>();
    QVERIFY(list);
    QVERIFY(!list->accessibleName().isEmpty());
    QVERIFY(editableTemplate(&dialog));
    QVERIFY(!editableTemplate(&dialog)->accessibleName().isEmpty());
    QVERIFY(readOnlyPreview(&dialog));
    QVERIFY(readOnlyPreview(&dialog)->isReadOnly());
    QVERIFY(readOnlyPreview(&dialog)->tabChangesFocus());
    QVERIFY(!readOnlyPreview(&dialog)->accessibleName().isEmpty());
    dialog.close();
}

void TestSnippets::dialogCreatePreviewAndInsertFlow()
{
    // Same entry path as the app: fill the form, preview follows the
    // template ({{clipboard}} expanded), Create stores the snippet, Save
    // updates it, and Copy Expanded emits the expanded text.
    SnippetDialog dialog(m_mgr, QStringLiteral("WORLD"));
    dialog.show();
    auto *name = dialog.findChild<QLineEdit *>();
    auto *tmpl = editableTemplate(&dialog);
    auto *preview = readOnlyPreview(&dialog);
    QVERIFY(name && tmpl && preview);

    name->setText(QStringLiteral("greet"));
    tmpl->setPlainText(QStringLiteral("hi {{clipboard}}"));
    QCOMPARE(preview->toPlainText(), QStringLiteral("hi WORLD"));

    QPushButton *create = buttonByText(&dialog, QStringLiteral("Create"));
    QVERIFY(create);
    create->click();
    QCOMPARE(m_mgr->snippets().size(), 1);
    QCOMPARE(m_mgr->snippets().first().name, QStringLiteral("greet"));
    QCOMPARE(m_mgr->snippets().first().templateText, QStringLiteral("hi {{clipboard}}"));
    auto *list = dialog.findChild<QListWidget *>();
    QVERIFY(list);
    QCOMPARE(list->count(), 1);

    name->setText(QStringLiteral("greet2"));
    tmpl->setPlainText(QStringLiteral("yo {{clipboard}}"));
    QCOMPARE(preview->toPlainText(), QStringLiteral("yo WORLD"));
    QPushButton *save = buttonByText(&dialog, QStringLiteral("Save"));
    QVERIFY(save);
    save->click();
    QCOMPARE(m_mgr->snippets().size(), 1);
    QCOMPARE(m_mgr->snippets().first().name, QStringLiteral("greet2"));

    QSignalSpy spy(&dialog, &SnippetDialog::insertRequested);
    QPushButton *copy = buttonByText(&dialog, QStringLiteral("Copy Expanded"));
    QVERIFY(copy);
    copy->click();
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.first().at(0).toString(), QStringLiteral("yo WORLD"));
    dialog.close();
    // The stored row survives the dialog: a fresh dialog over the same
    // manager lists it (reload path, not just in-memory state).
    SnippetDialog again(m_mgr);
    auto *againList = again.findChild<QListWidget *>();
    QVERIFY(againList);
    QCOMPARE(againList->count(), 1);
    dialog.close();
}

void TestSnippets::expandCapsBeforeAppendingClipboard()
{
    // Huge clipboard + repeated aliases must produce at most the 1 MiB output
    // cap without building multi-MiB intermediate strings first.
    const QString huge(4 * 1024 * 1024, QLatin1Char('x'));
    const QString out = SnippetManager::expand(
        QStringLiteral("pre-{{clipboard}}-{{text}}-post"), huge);
    QCOMPARE(out.size(), qsizetype(1024 * 1024));
    QVERIFY(out.startsWith(QStringLiteral("pre-")));
    QVERIFY(!out.contains(QStringLiteral("post")));

    // Template not using clipboard at all returns small output immediately.
    const QString dateOnly = SnippetManager::expand(QStringLiteral("{{date}}"), huge);
    QVERIFY(dateOnly.size() < 64);
}

QTEST_MAIN(TestSnippets)
#include "tst_snippets.moc"
