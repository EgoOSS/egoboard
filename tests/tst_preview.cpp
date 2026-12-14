// P9-30: plain-text-only entry previews are on by default.
//
// The pane must render text, HTML, images, files and missing payloads without
// embedding rendered HTML or image widgets, fall back to a translated summary
// when an image has no OCR text, re-render live when the setting flips, and
// keep sensitive blur independent of the mode. Stored records never change.

#include <QtTest>

#include "ClipboardRecord.h"
#include "DesignTokens.h"
#include "PreviewPane.h"
#include "SettingsManager.h"

#include <QBuffer>
#include <QDateTime>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSlider>
#include <QToolButton>
#include <QStackedWidget>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextLayout>

#include <QTemporaryDir>

namespace {

// Isolates egoboardrc so the test never reads or writes the user's settings.
struct XdgConfigHomeRestore {
    explicit XdgConfigHomeRestore(const QString &home)
        : previous(qgetenv("XDG_CONFIG_HOME"))
    {
        qputenv("XDG_CONFIG_HOME", home.toUtf8());
    }
    ~XdgConfigHomeRestore() { qputenv("XDG_CONFIG_HOME", previous); }
    QByteArray previous;
};

ClipboardRecord makeRecord(ContentType type, const QString &text)
{
    ClipboardRecord record;
    record.id = 1;
    record.type = type;
    record.textData = text;
    record.preview = text.left(80);
    record.sizeBytes = text.toUtf8().size();
    record.timestamp = QDateTime::currentMSecsSinceEpoch();
    record.hash = record.computeHash();
    return record;
}

QByteArray makePng(int width, int height)
{
    QImage image(width, height, QImage::Format_RGB32);
    image.fill(QColor(Qt::red));
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    buffer.close(); // flush the encoder into the byte array
    return bytes;
}

} // namespace

class TestPreview : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void plainTextAndHtmlRenderAsText();
    void imageShowsOcrTextOrSizeSummary();
    void filesAndMissingPayloadStayTextual();
    void toggleAppliesLiveWithoutChangingStoredData();
    void sensitiveBlurStaysIndependent();
    void previewButtonsReachTouchFloor();

private:
    QTemporaryDir m_tempDir;
};

void TestPreview::initTestCase()
{
    QVERIFY(m_tempDir.isValid());
    qputenv("XDG_CONFIG_HOME", m_tempDir.path().toUtf8());
    // The pane reports OCR availability through tesseract; no window server.
    qputenv("QT_QPA_PLATFORM", "offscreen");
}

void TestPreview::plainTextAndHtmlRenderAsText()
{
    SettingsManager settings;
    QVERIFY(settings.previewPlainTextOnly());
    settings.setPreviewCodeHighlight(true);
    settings.setPreviewLinkify(true);
    settings.setPreviewColorSwatches(true);

    PreviewPane pane;
    pane.setSettingsManager(&settings);
    pane.resize(420, 320);
    pane.show();

    auto *stack = pane.findChild<QStackedWidget *>();
    auto *edit = pane.findChild<QPlainTextEdit *>();
    auto *browser = pane.findChild<QTextBrowser *>();
    QVERIFY(stack);
    QVERIFY(edit);
    QVERIFY(browser);

    const QString text = QStringLiteral(
        "{\"name\":\"egoboard\"} #ff0000 https://example.com");
    const ClipboardRecord plain = makeRecord(ContentType::Text, text);
    pane.showRecord(plain);
    QCOMPARE(stack->currentWidget(), edit->parentWidget());
    QCOMPARE(edit->toPlainText(), text);
    // No syntax colours, link or swatch footers in text-only mode.
    QCOMPARE(edit->document()->begin().layout()->formats().size(), 0);
    for (const QLabel *label : pane.findChildren<QLabel *>()) {
        QVERIFY2(!label->text().contains(QStringLiteral("🔗")), qPrintable(label->text()));
        QVERIFY2(!label->text().contains(QStringLiteral("🎨")), qPrintable(label->text()));
    }

    const ClipboardRecord rich = makeRecord(
        ContentType::RichText, QStringLiteral("<b>Bold</b> &amp; <i>italic</i>"));
    pane.showRecord(rich);
    QCOMPARE(stack->currentWidget(), edit->parentWidget());
    QCOMPARE(edit->toPlainText(), QStringLiteral("Bold & italic"));
    QVERIFY(stack->currentWidget() != browser);
}

void TestPreview::imageShowsOcrTextOrSizeSummary()
{
    SettingsManager settings;
    settings.setPreviewPlainTextOnly(true);
    PreviewPane pane;
    pane.setSettingsManager(&settings);
    pane.resize(420, 320);
    pane.show();

    auto *stack = pane.findChild<QStackedWidget *>();
    auto *edit = pane.findChild<QPlainTextEdit *>();
    QVERIFY(stack);
    QVERIFY(edit);

    ClipboardRecord withOcr = makeRecord(ContentType::Image, QString());
    withOcr.blobData = makePng(8, 4);
    withOcr.hasBlob = true;
    withOcr.sizeBytes = withOcr.blobData.size();
    withOcr.ocrText = QStringLiteral("invoice 42");
    withOcr.hash = withOcr.computeHash();
    pane.showRecord(withOcr);
    QCOMPARE(stack->currentWidget(), edit->parentWidget());
    QVERIFY2(edit->toPlainText().contains(QStringLiteral("8 × 4")),
             qPrintable(edit->toPlainText()));
    QVERIFY(edit->toPlainText().contains(QStringLiteral("invoice 42")));

    ClipboardRecord withoutOcr = withOcr;
    withoutOcr.ocrText.clear();
    pane.showRecord(withoutOcr);
    QCOMPARE(stack->currentWidget(), edit->parentWidget());
    QVERIFY2(edit->toPlainText().contains(QStringLiteral("No OCR text")),
             qPrintable(edit->toPlainText()));
    QVERIFY(edit->toPlainText().contains(QStringLiteral("8 × 4")));

    // Fully rendered mode restores the image page.
    settings.setPreviewPlainTextOnly(false);
    QTRY_VERIFY(stack->currentWidget() != edit->parentWidget());
}

void TestPreview::filesAndMissingPayloadStayTextual()
{
    SettingsManager settings;
    settings.setPreviewPlainTextOnly(true);
    PreviewPane pane;
    pane.setSettingsManager(&settings);
    pane.resize(420, 320);
    pane.show();

    auto *stack = pane.findChild<QStackedWidget *>();
    auto *edit = pane.findChild<QPlainTextEdit *>();
    auto *filesList = pane.findChild<QListWidget *>();
    QVERIFY(stack);
    QVERIFY(edit);
    QVERIFY(filesList);

    const QJsonArray files{QStringLiteral("/tmp/a.txt"), QStringLiteral("/tmp/b.pdf")};
    ClipboardRecord filesRecord = makeRecord(
        ContentType::Files, QString::fromUtf8(QJsonDocument(files).toJson(QJsonDocument::Compact)));
    pane.showRecord(filesRecord);
    QCOMPARE(stack->currentWidget(), filesList);
    QCOMPARE(filesList->count(), 2);
    QCOMPARE(filesList->item(0)->text(), QStringLiteral("/tmp/a.txt"));

    // An image whose payload exceeded the size ceiling falls back to the
    // existing empty state, never to a blank or rendered widget.
    ClipboardRecord missing = makeRecord(ContentType::Image, QString());
    missing.hasBlob = false;
    pane.showRecord(missing);
    QVERIFY(stack->currentWidget() != edit->parentWidget());
    bool foundMessage = false;
    for (const QLabel *label : pane.findChildren<QLabel *>()) {
        if (label->text().contains(QStringLiteral("not stored")))
            foundMessage = true;
    }
    QVERIFY(foundMessage);
}

void TestPreview::toggleAppliesLiveWithoutChangingStoredData()
{
    SettingsManager settings;
    settings.setPreviewPlainTextOnly(true);
    PreviewPane pane;
    pane.setSettingsManager(&settings);
    pane.resize(420, 320);
    pane.show();

    auto *stack = pane.findChild<QStackedWidget *>();
    auto *edit = pane.findChild<QPlainTextEdit *>();
    auto *browser = pane.findChild<QTextBrowser *>();
    QVERIFY(stack);
    QVERIFY(edit);
    QVERIFY(browser);

    const ClipboardRecord rich = makeRecord(
        ContentType::RichText, QStringLiteral("<b>Bold</b> &amp; <i>italic</i>"));
    pane.showRecord(rich);
    QCOMPARE(stack->currentWidget(), edit->parentWidget());

    settings.setPreviewPlainTextOnly(false);
    QTRY_COMPARE(stack->currentWidget(), browser);

    settings.setPreviewPlainTextOnly(true);
    QTRY_COMPARE(stack->currentWidget(), edit->parentWidget());
    QCOMPARE(edit->toPlainText(), QStringLiteral("Bold & italic"));

    // Showing a preview never mutates the record it was given.
    QCOMPARE(rich.textData, QStringLiteral("<b>Bold</b> &amp; <i>italic</i>"));
    QCOMPARE(rich.computeHash(), ClipboardRecord::hashPayload(ContentType::RichText,
                                                              rich.textData.toUtf8()));
}

void TestPreview::sensitiveBlurStaysIndependent()
{
    SettingsManager settings;
    settings.setPreviewPlainTextOnly(true);
    settings.setPrivacyBlur(true);
    PreviewPane pane;
    pane.setSettingsManager(&settings);
    pane.resize(420, 320);
    pane.show();

    ClipboardRecord secret = makeRecord(ContentType::Text, QStringLiteral("hunter2"));
    secret.sensitive = true;
    pane.showRecord(secret);

    const auto blurred = [&pane]() {
        for (const QLabel *label : pane.findChildren<QLabel *>()) {
            if (label->isVisible() && label->text().startsWith(QStringLiteral("Blurred")))
                return true;
        }
        return false;
    };
    QTRY_VERIFY(blurred());

    // Turning text-only mode off must not drop the sensitive blur.
    settings.setPreviewPlainTextOnly(false);
    QTRY_VERIFY(blurred());
}

void TestPreview::previewButtonsReachTouchFloor()
{
    // Every header, transform and image control sits on the shared 32 px
    // floor, including the ones that only appear while editing/transforming.
    PreviewPane pane;
    pane.resize(560, 420);
    pane.show();
    QTest::qWait(20);
    for (QToolButton *button : pane.findChildren<QToolButton *>())
        QVERIFY2(button->minimumHeight() >= DesignTokens::TouchTargetCompact,
                 qPrintable(button->text()));
    bool hasZoomSlider = false;
    for (QSlider *slider : pane.findChildren<QSlider *>())
        hasZoomSlider = hasZoomSlider || slider->accessibleName() == QStringLiteral("Image zoom");
    QVERIFY(hasZoomSlider);
}

QTEST_MAIN(TestPreview)
#include "tst_preview.moc"
