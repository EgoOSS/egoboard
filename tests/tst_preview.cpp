// P9-30: plain-text-only entry previews are on by default.
//
// The pane must render text, HTML, images, files and missing payloads without
// embedding rendered HTML, keep image pixels primary with OCR as optional
// metadata, re-render live when the setting flips, and keep sensitive blur
// independent of the mode. Stored records never change.

#include <QtTest>

#include "ClipboardRecord.h"
#include "DesignTokens.h"
#include "PreviewPane.h"
#include "SettingsManager.h"
#include "ThemeManager.h"
#include "UiHelpers.h"

#include <QBuffer>
#include <QApplication>
#include <QDateTime>
#include <QFont>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPalette>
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
    void imageRemainsPrimaryWithOptionalOcrFooter();
    void activeThemeReachesExistingPreviewPane();
    void filesAndMissingPayloadStayTextual();
    void toggleAppliesLiveWithoutChangingStoredData();
    void sensitiveBlurStaysIndependent();
    void previewButtonsReachTouchFloor();
    void previewBarsShareTheHairlineStyle();
    void blurOverlayRevealsOnKeyboardFocusAndControlsExposeNames();
    void zoomControlsNeverLieAboutFitState();
    void oversizedPayloadsArePreviewedBoundedAndHonestly();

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

void TestPreview::imageRemainsPrimaryWithOptionalOcrFooter()
{
    SettingsManager settings;
    settings.setPreviewPlainTextOnly(true);
    PreviewPane pane;
    pane.setSettingsManager(&settings);
    pane.resize(420, 320);
    pane.show();

    auto *stack = pane.findChild<QStackedWidget *>();
    auto *imagePage = pane.findChild<QWidget *>(QStringLiteral("previewImagePage"));
    auto *imageLabel = pane.findChild<QLabel *>(QStringLiteral("previewImageLabel"));
    auto *metadata = pane.findChild<QLabel *>(QStringLiteral("previewMetadata"));
    QVERIFY(stack);
    QVERIFY(imagePage);
    QVERIFY(imageLabel);
    QVERIFY(metadata);

    ClipboardRecord withOcr = makeRecord(ContentType::Image, QString());
    withOcr.blobData = makePng(8, 4);
    withOcr.hasBlob = true;
    withOcr.sizeBytes = withOcr.blobData.size();
    withOcr.ocrText = QStringLiteral("invoice 42");
    withOcr.hash = withOcr.computeHash();
    pane.showRecord(withOcr);
    QCOMPARE(stack->currentWidget(), imagePage);
    const QImage rendered = imageLabel->pixmap(Qt::ReturnByValue).toImage();
    QVERIFY(!rendered.isNull());
    QCOMPARE(rendered.pixelColor(rendered.width() / 2, rendered.height() / 2), QColor(Qt::red));
    QVERIFY(metadata->text().contains(QStringLiteral("invoice 42")));

    ClipboardRecord withoutOcr = withOcr;
    withoutOcr.ocrText.clear();
    pane.showRecord(withoutOcr);
    QCOMPARE(stack->currentWidget(), imagePage);
    QVERIFY(!imageLabel->pixmap(Qt::ReturnByValue).isNull());
    QVERIFY(!metadata->text().contains(QStringLiteral("invoice 42")));

    // This setting controls text/HTML rendering only; images stay primary.
    settings.setPreviewPlainTextOnly(false);
    QTRY_COMPARE(stack->currentWidget(), imagePage);
}

void TestPreview::activeThemeReachesExistingPreviewPane()
{
    struct AppearanceRestore {
        QPalette palette = QApplication::palette();
        QFont font = QApplication::font();
        ~AppearanceRestore()
        {
            QApplication::setPalette(palette);
            QApplication::setFont(font);
        }
    } restore;

    SettingsManager settings;
    PreviewPane pane;
    pane.setSettingsManager(&settings);
    pane.resize(420, 320);
    pane.show();
    QLabel *metadata = pane.findChild<QLabel *>(QStringLiteral("previewMetadata"));
    QVERIFY(metadata);

    ClipboardRecord image = makeRecord(ContentType::Image, QString());
    image.blobData = makePng(8, 4);
    image.hasBlob = true;
    image.sizeBytes = image.blobData.size();
    image.ocrText = QStringLiteral("theme preview fixture");
    image.hash = image.computeHash();
    pane.showRecord(image);
    QApplication::processEvents();

    QPalette stalePalette = QApplication::palette();
    stalePalette.setColor(QPalette::Window, QColor(245, 0, 180));
    stalePalette.setColor(QPalette::Base, QColor(245, 0, 180));
    pane.setPalette(stalePalette);

    for (const QString &themeId : {QStringLiteral("dark"), QStringLiteral("light")}) {
        ThemeManager::apply(themeId);
        const QPalette activePalette = QApplication::palette();
        QCOMPARE(pane.palette().color(QPalette::Window), activePalette.color(QPalette::Window));
        QCOMPARE(pane.palette().color(QPalette::Base), activePalette.color(QPalette::Base));
        QCOMPARE(metadata->palette().color(QPalette::Base), activePalette.color(QPalette::Base));
        QVERIFY(pane.palette().color(QPalette::Base) != stalePalette.color(QPalette::Base));
        QVERIFY(!pane.grab().toImage().isNull());
    }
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

void TestPreview::previewBarsShareTheHairlineStyle()
{
    PreviewPane pane;
    pane.resize(560, 420);
    pane.show();
    QTest::qWait(20);

    const QStringList barNames = {QStringLiteral("previewHeaderBar"),
                                  QStringLiteral("previewTransformBar"),
                                  QStringLiteral("previewImageBar")};
    for (const QString &name : barNames) {
        QWidget *bar = pane.findChild<QWidget *>(name);
        QVERIFY2(bar, qPrintable(name));
        QWidget expected;
        expected.setObjectName(name);
        UiHelpers::styleHairlineBar(&expected);
        QCOMPARE(bar->styleSheet(), expected.styleSheet());
    }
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

void TestPreview::blurOverlayRevealsOnKeyboardFocusAndControlsExposeNames()
{
    SettingsManager settings;
    settings.setPrivacyBlur(true);
    PreviewPane pane;
    pane.setSettingsManager(&settings);
    pane.resize(520, 380);
    pane.show();
    QVERIFY(QTest::qWaitForWindowExposed(&pane));

    QVERIFY(!pane.accessibleName().isEmpty());
    QPlainTextEdit *edit = pane.findChild<QPlainTextEdit *>();
    QListWidget *files = pane.findChild<QListWidget *>();
    QTextBrowser *html = pane.findChild<QTextBrowser *>();
    QLabel *img = pane.findChild<QLabel *>(QStringLiteral("previewImageLabel"));
    QVERIFY(edit && files && html && img);
    QVERIFY(!edit->accessibleName().isEmpty());
    QVERIFY(edit->tabChangesFocus());
    QVERIFY(!files->accessibleName().isEmpty());
    QVERIFY(!html->accessibleName().isEmpty());
    QVERIFY(!img->accessibleName().isEmpty());

    bool hasZoomIn = false;
    bool hasZoomOut = false;
    for (QToolButton *btn : pane.findChildren<QToolButton *>()) {
        if (btn->text() == QStringLiteral("+"))
            hasZoomIn = !btn->accessibleName().isEmpty();
        if (btn->text() == QStringLiteral("−"))
            hasZoomOut = !btn->accessibleName().isEmpty();
    }
    QVERIFY(hasZoomIn);
    QVERIFY(hasZoomOut);

    // Sensitive blur overlay is keyboard-focusable and reveals on FocusIn
    // unless screen sharing is active.
    ClipboardRecord secret = makeRecord(ContentType::Text, QStringLiteral("secret-value"));
    secret.sensitive = true;
    pane.showRecord(secret);

    QLabel *blur = nullptr;
    for (QLabel *label : pane.findChildren<QLabel *>()) {
        if (label->accessibleName() == QStringLiteral("Blurred preview")) {
            blur = label;
            break;
        }
    }
    QVERIFY(blur);
    QVERIFY(blur->isVisible());
    QCOMPARE(blur->focusPolicy(), Qt::StrongFocus);
    QVERIFY(!blur->accessibleDescription().isEmpty());

    // While sharing, focusing the overlay must keep the payload hidden.
    pane.setScreencastActive(true);
    QVERIFY(blur->isVisible());
    QFocusEvent focusIn(QEvent::FocusIn, Qt::TabFocusReason);
    QApplication::sendEvent(blur, &focusIn);
    QVERIFY(blur->isVisible());

    // Without sharing, keyboard focus reveals the blurred entry.
    pane.setScreencastActive(false);
    QVERIFY(blur->isVisible());
    QApplication::sendEvent(blur, &focusIn);
    QVERIFY(!blur->isVisible());
}



void TestPreview::zoomControlsNeverLieAboutFitState()
{
    // The slider held the "0 = fit" sentinel outside its own 25-400 range, so
    // re-enabling Fit clamped to 25 and rendered the image at 25% while the
    // label still said "Fit". The widget states must agree with the image.
    SettingsManager settings;
    PreviewPane pane;
    pane.setSettingsManager(&settings);
    pane.resize(420, 320);
    pane.show();

    QSlider *slider = nullptr;
    QToolButton *fitButton = nullptr;
    QToolButton *zoomOutButton = nullptr;
    QLabel *zoomLabel = nullptr;
    for (QSlider *candidate : pane.findChildren<QSlider *>()) {
        if (candidate->accessibleName() == QStringLiteral("Image zoom"))
            slider = candidate;
    }
    for (QToolButton *button : pane.findChildren<QToolButton *>()) {
        if (button->accessibleName() == QStringLiteral("Fit image to width"))
            fitButton = button;
        if (button->accessibleName() == QStringLiteral("Zoom out"))
            zoomOutButton = button;
    }
    for (QLabel *label : pane.findChildren<QLabel *>()) {
        if (label->parentWidget()
            && label->parentWidget()->objectName() == QStringLiteral("previewImageBar"))
            zoomLabel = label;
    }
    QVERIFY(slider && fitButton && zoomOutButton && zoomLabel);

    ClipboardRecord record = makeRecord(ContentType::Image, QString());
    record.blobData = makePng(8, 4);
    record.hasBlob = true;
    record.sizeBytes = record.blobData.size();
    record.hash = record.computeHash();
    pane.showRecord(record);

    // Fit is the honest default: slider parked and disabled, label says Fit.
    QVERIFY(fitButton->isChecked());
    QVERIFY(!slider->isEnabled());
    QCOMPARE(slider->value(), 100);
    QCOMPARE(zoomLabel->text(), QStringLiteral("Fit"));

    // A zoom step leaves fit for an explicit zoom; every control agrees.
    QTest::mouseClick(zoomOutButton, Qt::LeftButton);
    QVERIFY(!fitButton->isChecked());
    QVERIFY(slider->isEnabled());
    QCOMPARE(slider->value(), 75);
    QCOMPARE(zoomLabel->text(), QStringLiteral("75%"));

    // ...and Fit restores real fit, never a clamped 25%.
    QTest::mouseClick(fitButton, Qt::LeftButton);
    QVERIFY(fitButton->isChecked());
    QVERIFY(!slider->isEnabled());
    QCOMPARE(slider->value(), 100);
    QCOMPARE(zoomLabel->text(), QStringLiteral("Fit"));
    const QImage fitted = pane.findChild<QLabel *>(QStringLiteral("previewImageLabel"))
                              ->pixmap(Qt::ReturnByValue)
                              .toImage();
    QVERIFY(!fitted.isNull());
}

void TestPreview::oversizedPayloadsArePreviewedBoundedAndHonestly()
{
    // GUI-thread budget: entries can legally store multi-megabyte text; the
    // preview must bound what it renders instead of feeding the whole
    // payload through highlighting/JSON re-indent/document layout, and the
    // truncation must be stated. Keep in sync with kMaxPreviewChars.
    constexpr qsizetype kPreviewCapChars = 256 * 1024;

    SettingsManager settings;
    PreviewPane pane;
    pane.setSettingsManager(&settings);
    pane.resize(420, 320);
    pane.show();
    auto *edit = pane.findChild<QPlainTextEdit *>();
    auto *meta = pane.findChild<QLabel *>(QStringLiteral("previewMetadata"));
    QVERIFY(edit);
    QVERIFY(meta);

    const QString big = QString(kPreviewCapChars + 100000, QLatin1Char('x'));
    const ClipboardRecord textRecord = makeRecord(ContentType::Text, big);
    pane.showRecord(textRecord);
    QCOMPARE(edit->toPlainText().size(), int(kPreviewCapChars));
    QVERIFY(meta->text().contains(QStringLiteral("truncated")));
    QVERIFY(meta->text().contains(QString::number(big.size())));

    const ClipboardRecord richRecord = makeRecord(ContentType::RichText, big);
    pane.showRecord(richRecord);
    QVERIFY(edit->toPlainText().size() <= int(kPreviewCapChars));
    QVERIFY(meta->text().contains(QStringLiteral("truncated")));

    // Editing works on the bounded preview text: for an oversized entry the
    // Edit control must be absent instead of silently saving a truncated
    // copy over the full payload.
    pane.showRecord(textRecord);
    QToolButton *editBtn = nullptr;
    for (auto *button : pane.findChildren<QToolButton *>()) {
        if (button->text() == QStringLiteral("Edit"))
            editBtn = button;
    }
    QVERIFY(editBtn);
    QVERIFY(!editBtn->isVisible());
    // A normal-sized entry keeps its Edit control.
    const ClipboardRecord small = makeRecord(ContentType::Text, QStringLiteral("short"));
    pane.showRecord(small);
    QVERIFY(editBtn->isVisible());
}
QTEST_MAIN(TestPreview)
#include "tst_preview.moc"
