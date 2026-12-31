#include <QtTest>

#include "ActiveWindowTracker.h"
#include "CaptureGate.h"
#include "ClipboardWatcher.h"
#include "SettingsManager.h"

#include <QClipboard>
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QMimeData>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>

class TestClipboardWatcher : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void capturesTextAndSourceMetadata();
    void ignoresConfiguredSourceApp();
    void excludesSensitiveText();
    void marksSensitiveText();
    void redactsSensitiveText();
    void appliesCustomSensitivePattern();
    void excludesSensitiveHtmlWithoutPlainFlavor();
    void marksSensitiveHtmlWithoutPlainFlavor();
    void redactsSensitiveHtmlWithoutPlainFlavor();
    void redactsEntityEncodedHtmlSecretWithoutPlainFlavor();
    void usesRenderedTextWhenHtmlMarkupLeaksIntoPlainFlavor();
    void truncatesOversizedText();
    void truncatesOversizedTextQuickly();
    void truncatesOnUtf8Boundary();
    void truncatesOversizedHtml();
    void limitsFileListToItemBudget();
    void keepsUnderCapFileListAsFiles();
    void redactsOversizedRichTextPreview();
    void skipsDisabledCaptureType();
    void clipboardChangeDoesNotProcessSynchronously();
    void suppressesOwnClipboardWrites();
    void gateDoesNotSwallowInterleavedUserCopies();
    void gateForgetsSelfWritesAfterTheirWindow();
    void ignoresPrimarySelectionWhenDisabled();
    void pausedWatcherSkipsCapturesUntilResumed();
    void longOrdinaryTextIsNotSensitiveWithoutCustomPatterns();
    void longTextWithCustomPatternFailsClosed();
    void sourceAttributionUsesEventTimeSnapshotAndIgnoreList();
    void dataControlActiveSuspendsQClipboardCaptureAndResumes();
    void customRedactTimeoutDropsInsteadOfStoringPartialSecret();

private:
    class Tracker final : public IActiveWindowTracker
    {
    public:
        ActiveWindowInfo activeWindow() const override { return {QStringLiteral("test-app"), QStringLiteral("Test Window")}; }
    };

    void setClipboardText(ClipboardWatcher &watcher, const QString &text);
    void setClipboardMime(ClipboardWatcher &watcher, QMimeData *mime);
    static int capturedWithText(const QSignalSpy &spy, const QString &text,
                                ClipboardRecord *record = nullptr);

    QTemporaryDir m_configDir;
};

void TestClipboardWatcher::initTestCase()
{
    QVERIFY(m_configDir.isValid());
    qputenv("XDG_CONFIG_HOME", m_configDir.path().toUtf8());
}

void TestClipboardWatcher::setClipboardText(ClipboardWatcher &watcher, const QString &text)
{
    QGuiApplication::clipboard()->setText(text, QClipboard::Clipboard);
    QVERIFY(QMetaObject::invokeMethod(&watcher, "processPending", Qt::DirectConnection));
}

int TestClipboardWatcher::capturedWithText(const QSignalSpy &spy, const QString &text,
                                           ClipboardRecord *record)
{
    for (int i = 0; i < spy.size(); ++i) {
        const ClipboardRecord candidate = spy.at(i).at(0).value<ClipboardRecord>();
        if (candidate.textData == text) {
            if (record)
                *record = candidate;
            return i;
        }
    }
    return -1;
}

void TestClipboardWatcher::capturesTextAndSourceMetadata()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Off);
    settings.setDebounceMs(50);
    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);
    setClipboardText(watcher, QStringLiteral("hello watcher"));
    ClipboardRecord record;
    QVERIFY(capturedWithText(capturedSpy, QStringLiteral("hello watcher"), &record) >= 0);
    QCOMPARE(record.type, ContentType::Text);
    QCOMPARE(record.preview, QStringLiteral("hello watcher"));
    QCOMPARE(record.sourceApp, QStringLiteral("test-app"));
    QCOMPARE(record.sourceWindow, QStringLiteral("Test Window"));
    QVERIFY(!record.hash.isEmpty());
    QCOMPARE(record.sizeBytes, qint64(QStringLiteral("hello watcher").toUtf8().size()));
}

void TestClipboardWatcher::ignoresConfiguredSourceApp()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Off);
    settings.setIgnoredSourceApps({QStringLiteral("test-*"), QStringLiteral("other-app")});
    settings.setDebounceMs(50);
    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);
    setClipboardText(watcher, QStringLiteral("ignored clipboard"));
    QVERIFY(capturedWithText(capturedSpy, QStringLiteral("ignored clipboard")) < 0);
}

void TestClipboardWatcher::excludesSensitiveText()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Exclude);
    settings.setIgnoredSourceApps({});
    settings.setDebounceMs(50);
    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);
    QSignalSpy excludedSpy(&watcher, &ClipboardWatcher::excludedSensitive);
    setClipboardText(watcher, QStringLiteral("password=hunter2"));
    QVERIFY(capturedWithText(capturedSpy, QStringLiteral("password=hunter2")) < 0);
    QVERIFY(excludedSpy.count() >= 1);
    QVERIFY(excludedSpy.last().first().toString().contains(QStringLiteral("credential")));
}

void TestClipboardWatcher::marksSensitiveText()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Mark);
    settings.setIgnoredSourceApps({});
    settings.setDebounceMs(50);
    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);
    const QString text = QStringLiteral("password=hunter3");
    setClipboardText(watcher, text);
    ClipboardRecord record;
    QVERIFY(capturedWithText(capturedSpy, text, &record) >= 0);
    QVERIFY(record.sensitive);
    QCOMPARE(record.textData, text);
}

void TestClipboardWatcher::redactsSensitiveText()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Redact);
    settings.setRedactKinds({});
    settings.setIgnoredSourceApps({});
    settings.setDebounceMs(50);
    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);
    QSignalSpy redactedSpy(&watcher, &ClipboardWatcher::redactedSensitive);

    setClipboardText(watcher, QStringLiteral("password=hunter4"));
    ClipboardRecord record;
    QVERIFY(capturedWithText(capturedSpy, QStringLiteral("••••"), &record) >= 0);
    QVERIFY(record.sensitive);
    QVERIFY(!record.textData.contains(QStringLiteral("hunter4")));
    QVERIFY(redactedSpy.count() >= 1);
}

void TestClipboardWatcher::appliesCustomSensitivePattern()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Exclude);
    settings.setIgnoredSourceApps({});
    settings.setCustomSensitivePatterns({QStringLiteral("internal-[A-Z]+")});
    settings.setDebounceMs(50);
    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);
    QSignalSpy excludedSpy(&watcher, &ClipboardWatcher::excludedSensitive);

    setClipboardText(watcher, QStringLiteral("internal-SECRET"));
    QVERIFY(capturedWithText(capturedSpy, QStringLiteral("internal-SECRET")) < 0);
    QVERIFY(excludedSpy.count() >= 1);
    QVERIFY(excludedSpy.last().first().toString().contains(QStringLiteral("custom:")));
}

void TestClipboardWatcher::excludesSensitiveHtmlWithoutPlainFlavor()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Exclude);
    settings.setIgnoredSourceApps({});
    settings.setDebounceMs(50);
    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);
    QSignalSpy excludedSpy(&watcher, &ClipboardWatcher::excludedSensitive);

    auto *mime = new QMimeData;
    mime->setHtml(QStringLiteral("<p>password=hunter-html</p>"));
    setClipboardMime(watcher, mime);
    QCOMPARE(capturedSpy.count(), 0);
    QVERIFY(excludedSpy.count() >= 1);
}

void TestClipboardWatcher::marksSensitiveHtmlWithoutPlainFlavor()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Mark);
    settings.setIgnoredSourceApps({});
    settings.setDebounceMs(50);
    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);

    auto *mime = new QMimeData;
    mime->setHtml(QStringLiteral("<p>password=hunter-html</p>"));
    setClipboardMime(watcher, mime);
    QCOMPARE(capturedSpy.count(), 1);
    const ClipboardRecord record = capturedSpy.last().at(0).value<ClipboardRecord>();
    QCOMPARE(record.type, ContentType::RichText);
    QVERIFY(record.sensitive);
}

void TestClipboardWatcher::redactsSensitiveHtmlWithoutPlainFlavor()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Redact);
    settings.setRedactKinds({});
    settings.setIgnoredSourceApps({});
    settings.setDebounceMs(50);
    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);
    QSignalSpy redactedSpy(&watcher, &ClipboardWatcher::redactedSensitive);

    auto *mime = new QMimeData;
    mime->setHtml(QStringLiteral("<p>password=hunter-html</p>"));
    setClipboardMime(watcher, mime);
    QCOMPARE(capturedSpy.count(), 1);
    const ClipboardRecord record = capturedSpy.last().at(0).value<ClipboardRecord>();
    QVERIFY(record.sensitive);
    QVERIFY(!record.textData.contains(QStringLiteral("hunter-html")));
    QVERIFY(redactedSpy.count() >= 1);
}

void TestClipboardWatcher::usesRenderedTextWhenHtmlMarkupLeaksIntoPlainFlavor()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Off);
    settings.setIgnoredSourceApps({});
    settings.setDebounceMs(50);
    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);

    const QString html = QStringLiteral(
        "<h1 class=\"style-scope ytd-watch-metadata\"><span dir=\"auto\" "
        "class=\"style-scope yt-formatted-string\">Astra çıktı</span></h1>");
    auto *mime = new QMimeData;
    mime->setHtml(html);
    mime->setText(html);
    setClipboardMime(watcher, mime);

    QCOMPARE(capturedSpy.count(), 1);
    const ClipboardRecord record = capturedSpy.last().at(0).value<ClipboardRecord>();
    QCOMPARE(record.type, ContentType::RichText);
    QCOMPARE(record.preview, QStringLiteral("Astra çıktı"));
    QCOMPARE(record.textData, html); // preserve the formatted payload

    // Genuine copied HTML source stays literal when its rich flavor renders
    // different text (for example, escaped source in a code block).
    auto *sourceMime = new QMimeData;
    sourceMime->setHtml(QStringLiteral("<pre>&lt;h1&gt;Astra çıktı&lt;/h1&gt;</pre>"));
    sourceMime->setText(QStringLiteral("<h1>Astra çıktı</h1>"));
    setClipboardMime(watcher, sourceMime);

    QCOMPARE(capturedSpy.count(), 2);
    const ClipboardRecord sourceRecord = capturedSpy.last().at(0).value<ClipboardRecord>();
    QCOMPARE(sourceRecord.preview, QStringLiteral("<h1>Astra çıktı</h1>"));
}

void TestClipboardWatcher::redactsEntityEncodedHtmlSecretWithoutPlainFlavor()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Redact);
    settings.setRedactKinds({});
    settings.setIgnoredSourceApps({});
    settings.setDebounceMs(50);
    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);

    auto *mime = new QMimeData;
    mime->setHtml(QStringLiteral("<p>password&#61;hunter-entity</p>"));
    setClipboardMime(watcher, mime);
    QCOMPARE(capturedSpy.count(), 1);
    const ClipboardRecord record = capturedSpy.last().at(0).value<ClipboardRecord>();
    QVERIFY(record.sensitive);
    QVERIFY(!record.textData.contains(QStringLiteral("hunter-entity")));
}

void TestClipboardWatcher::setClipboardMime(ClipboardWatcher &watcher, QMimeData *mime)
{
    QGuiApplication::clipboard()->setMimeData(mime);
    QVERIFY(QMetaObject::invokeMethod(&watcher, "processPending", Qt::DirectConnection));
}

void TestClipboardWatcher::keepsUnderCapFileListAsFiles()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QStringList paths;
    for (int i = 0; i < 3; ++i) {
        const QString path = dir.filePath(QStringLiteral("doc-%1.txt").arg(i));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        paths.append(path);
    }

    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Off);
    settings.setIgnoredSourceApps({});
    settings.setMaxItemBytes(1024 * 1024);
    settings.setDebounceMs(50);
    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);

    setClipboardText(watcher, paths.join(QLatin1Char('\n')));
    QVERIFY(capturedSpy.count() > 0);
    const ClipboardRecord record = capturedSpy.last().at(0).value<ClipboardRecord>();
    QCOMPARE(record.type, ContentType::Files);
    QVERIFY(!record.textData.isEmpty());
    const QJsonArray array = QJsonDocument::fromJson(record.textData.toUtf8()).array();
    QCOMPARE(array.size(), 3);
    QCOMPARE(record.sizeBytes, qint64(record.textData.toUtf8().size()));
    QCOMPARE(record.hash, ClipboardRecord::hashPayload(ContentType::Files,
                                                       record.textData.toUtf8()));
}

void TestClipboardWatcher::redactsOversizedRichTextPreview()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Redact);
    settings.setIgnoredSourceApps({});
    settings.setMaxItemBytes(512);
    settings.setDebounceMs(50);
    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);

    auto *mime = new QMimeData;
    mime->setHtml(QStringLiteral("<p>password=hunter2</p>") + QString(2000, QLatin1Char('x')));
    mime->setText(QStringLiteral("password=hunter2") + QString(2000, QLatin1Char('y')));
    setClipboardMime(watcher, mime);
    QVERIFY(capturedSpy.count() > 0);
    const ClipboardRecord record = capturedSpy.last().at(0).value<ClipboardRecord>();
    QCOMPARE(record.type, ContentType::RichText);
    QVERIFY(record.textData.contains(QStringLiteral("••••")));
    QVERIFY(record.sizeBytes <= 512);
    QCOMPARE(record.sizeBytes, qint64(record.textData.toUtf8().size()));
    QCOMPARE(record.hash, ClipboardRecord::hashPayload(ContentType::RichText,
                                                       record.textData.toUtf8()));
    // The preview is redacted from a bounded head of the plain text, not the
    // whole payload.
    QVERIFY(record.preview.contains(QStringLiteral("••••")));
}

void TestClipboardWatcher::truncatesOversizedTextQuickly()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Off);
    settings.setIgnoredSourceApps({});
    settings.setMaxItemBytes(1024);
    settings.setDebounceMs(50);
    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);

    // 512 KiB: the old O(n^2) prefix re-encode could not finish in practice.
    // The binary-search clip stays linear-ish and returns exactly the budget
    // for ASCII input.
    const QString input(512 * 1024, QLatin1Char('x'));
    QElapsedTimer clock;
    clock.start();
    setClipboardText(watcher, input);
    QCOMPARE(capturedSpy.count(), 1);
    const ClipboardRecord record = capturedSpy.first().at(0).value<ClipboardRecord>();
    QCOMPARE(record.type, ContentType::Text);
    QCOMPARE(record.textData, input.left(1024));
    QCOMPARE(record.sizeBytes, qint64(1024));
    QVERIFY(record.preview.endsWith(QChar(0x2026)));
    QVERIFY(clock.elapsed() < 5000);
}

void TestClipboardWatcher::truncatesOnUtf8Boundary()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Off);
    settings.setIgnoredSourceApps({});
    settings.setMaxItemBytes(12);
    settings.setDebounceMs(50);
    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);

    // 10 ASCII bytes + three 2-byte 'e' acute accents: the 12-byte boundary
    // falls on a character, not inside one.
    const QString input = QStringLiteral("abcdefghij\u00e9\u00e9\u00e9");
    setClipboardText(watcher, input);
    QVERIFY(capturedSpy.count() > 0);
    const ClipboardRecord record = capturedSpy.last().at(0).value<ClipboardRecord>();
    QCOMPARE(record.textData, QStringLiteral("abcdefghij\u00e9"));
    QCOMPARE(record.sizeBytes, qint64(12));
    QVERIFY(record.preview.endsWith(QChar(0x2026)));
}

void TestClipboardWatcher::truncatesOversizedHtml()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Off);
    settings.setIgnoredSourceApps({});
    settings.setMaxItemBytes(64);
    settings.setDebounceMs(50);
    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);

    auto *mime = new QMimeData;
    mime->setHtml(QStringLiteral("<p>") + QString(400, QLatin1Char('a')) + QStringLiteral("</p>"));
    mime->setText(QString(400, QLatin1Char('b')));
    setClipboardMime(watcher, mime);
    QVERIFY(capturedSpy.count() > 0);
    const ClipboardRecord record = capturedSpy.last().at(0).value<ClipboardRecord>();
    QCOMPARE(record.type, ContentType::RichText);
    QVERIFY(record.sizeBytes <= 64);
    QCOMPARE(record.sizeBytes, qint64(record.textData.toUtf8().size()));
    QCOMPARE(record.hash, ClipboardRecord::hashPayload(ContentType::RichText,
                                                       record.textData.toUtf8()));
    QVERIFY(record.preview.endsWith(QChar(0x2026)));
}

void TestClipboardWatcher::limitsFileListToItemBudget()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QStringList paths;
    for (int i = 0; i < 20; ++i) {
        const QString path = dir.filePath(QStringLiteral("file-%1-with-a-long-name.txt").arg(i, 2));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        paths.append(path);
    }

    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Off);
    settings.setIgnoredSourceApps({});
    settings.setMaxItemBytes(200);
    settings.setDebounceMs(50);
    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);

    setClipboardText(watcher, paths.join(QLatin1Char('\n')));
    QVERIFY(capturedSpy.count() > 0);
    const ClipboardRecord record = capturedSpy.last().at(0).value<ClipboardRecord>();
    QCOMPARE(record.type, ContentType::Text);
    QVERIFY(record.sizeBytes <= 200);
    QVERIFY(record.preview.contains(QStringLiteral("truncated")));
}

void TestClipboardWatcher::truncatesOversizedText()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Off);
    settings.setIgnoredSourceApps({});
    settings.setMaxItemBytes(8);
    settings.setDebounceMs(50);
    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);

    const QString input = QStringLiteral("1234567890abcdef");
    setClipboardText(watcher, input);
    ClipboardRecord record;
    QVERIFY(capturedSpy.count() > 0);
    record = capturedSpy.last().at(0).value<ClipboardRecord>();
    QCOMPARE(record.textData, QStringLiteral("12345678"));
    QCOMPARE(record.sizeBytes, qint64(8));
    QVERIFY(record.preview.endsWith(QChar(0x2026)));
}

void TestClipboardWatcher::skipsDisabledCaptureType()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Off);
    settings.setIgnoredSourceApps({});
    settings.setCaptureText(false);
    // The shared config dir may carry a small item cap from other tests.
    settings.setMaxItemBytes(1024 * 1024);
    settings.setDebounceMs(50);
    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);

    setClipboardText(watcher, QStringLiteral("no plain text please"));
    QVERIFY(capturedWithText(capturedSpy, QStringLiteral("no plain text please")) < 0);
    QCOMPARE(capturedSpy.count(), 0);

    // Re-enabling the type resumes capture.
    settings.setCaptureText(true);
    setClipboardText(watcher, QStringLiteral("plain text again"));
    QVERIFY(capturedWithText(capturedSpy, QStringLiteral("plain text again")) >= 0);
}

void TestClipboardWatcher::clipboardChangeDoesNotProcessSynchronously()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Off);
    settings.setIgnoredSourceApps({});
    settings.setDebounceMs(120);
    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);

    QGuiApplication::clipboard()->setText(QStringLiteral("debounced"), QClipboard::Clipboard);
    QVERIFY(QMetaObject::invokeMethod(&watcher, "onClipboardChanged", Qt::DirectConnection,
                                      Q_ARG(QClipboard::Mode, QClipboard::Clipboard)));
    QCOMPARE(capturedSpy.count(), 0);

    // Processing is deferred to the timer in normal operation; no capture may
    // be emitted synchronously from the change notification.
    QCOMPARE(capturedSpy.count(), 0);
}

void TestClipboardWatcher::suppressesOwnClipboardWrites()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Off);
    settings.setIgnoredSourceApps({});
    Tracker tracker;
    CaptureGate gate;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    watcher.setCaptureGate(&gate);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);
    QSignalSpy suppressedSpy(&watcher, &ClipboardWatcher::suppressedOwnChange);

    // The paster registers the record hash its clipboard write will produce;
    // the echo is dropped on whichever capture path sees it.
    const QString ownText = QStringLiteral("own clipboard write");
    gate.expectOwnChange(ClipboardRecord::hashPayload(ContentType::Text,
                                                      ownText.toUtf8()));
    setClipboardText(watcher, ownText);
    QCOMPARE(capturedSpy.count(), 0);
    QCOMPARE(suppressedSpy.count(), 1);
}

void TestClipboardWatcher::gateDoesNotSwallowInterleavedUserCopies()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Off);
    settings.setIgnoredSourceApps({});
    Tracker tracker;
    CaptureGate gate;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    watcher.setCaptureGate(&gate);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);

    // A genuine copy that interleaves with a registered self-write must be
    // recorded: the gate matches by payload hash, not by "next event".
    gate.expectOwnChange(ClipboardRecord::hashPayload(
        ContentType::Text, QByteArrayLiteral("paste-back payload")));
    setClipboardText(watcher, QStringLiteral("a genuine user copy"));
    QCOMPARE(capturedSpy.count(), 1);
}

void TestClipboardWatcher::gateForgetsSelfWritesAfterTheirWindow()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Off);
    settings.setIgnoredSourceApps({});
    Tracker tracker;
    CaptureGate gate;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    watcher.setCaptureGate(&gate);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);

    // Once the window has passed, a genuine re-copy of the same content is
    // recorded again (the short grace window keeps it quick).
    const QString text = QStringLiteral("copied twice");
    const QByteArray hash =
        ClipboardRecord::hashPayload(ContentType::Text, text.toUtf8());
    gate.expectOwnChange(hash, 50);
    QTest::qWait(120);
    setClipboardText(watcher, text);
    QCOMPARE(capturedSpy.count(), 1);
}

void TestClipboardWatcher::ignoresPrimarySelectionWhenDisabled()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Off);
    settings.setIgnoredSourceApps({});
    settings.setMonitorPrimarySelection(false);
    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);
    QGuiApplication::clipboard()->setText(QStringLiteral("primary selection"), QClipboard::Selection);

    QVERIFY(QMetaObject::invokeMethod(&watcher, "onClipboardChanged", Qt::DirectConnection,
                                      Q_ARG(QClipboard::Mode, QClipboard::Selection)));
    QTest::qWait(200);
    QCOMPARE(capturedSpy.count(), 0);
}

void TestClipboardWatcher::pausedWatcherSkipsCapturesUntilResumed()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Off);
    settings.setIgnoredSourceApps({});
    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);

    // Paused: copies are ignored entirely (no record, no signal).
    watcher.setPaused(true);
    QVERIFY(watcher.isPaused());
    setClipboardText(watcher, QStringLiteral("while paused"));
    QCOMPARE(capturedSpy.count(), 0);
    QCOMPARE(capturedWithText(capturedSpy, QStringLiteral("while paused")), -1);

    // Resuming captures again, including content copied while paused as soon as
    // something new arrives.
    watcher.setPaused(false);
    QVERIFY(!watcher.isPaused());
    setClipboardText(watcher, QStringLiteral("after resume"));
    QCOMPARE(capturedWithText(capturedSpy, QStringLiteral("after resume")), 0);
    QCOMPARE(capturedSpy.count(), 1);

    // Pausing after a capture does not "un-capture" it.
    watcher.setPaused(true);
    setClipboardText(watcher, QStringLiteral("paused again"));
    QCOMPARE(capturedSpy.count(), 1);
}

void TestClipboardWatcher::longOrdinaryTextIsNotSensitiveWithoutCustomPatterns()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Exclude);
    settings.setCustomSensitivePatterns({});
    settings.setIgnoredSourceApps({});
    settings.setMaxItemBytes(5 * 1024 * 1024);
    settings.setDebounceMs(50);
    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);
    QSignalSpy excludedSpy(&watcher, &ClipboardWatcher::excludedSensitive);

    // 30k chars of ordinary text: past the 20k custom-regex head budget but
    // with no custom patterns and no built-in secret, it must still be stored.
    const QString text(30000, QLatin1Char('x'));
    setClipboardText(watcher, text);
    QCOMPARE(excludedSpy.count(), 0);
    QVERIFY(capturedSpy.count() >= 1);
    const ClipboardRecord record = capturedSpy.last().at(0).value<ClipboardRecord>();
    QCOMPARE(record.textData, text);
}

void TestClipboardWatcher::longTextWithCustomPatternFailsClosed()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Exclude);
    settings.setCustomSensitivePatterns({QStringLiteral("never-matches-.*")});
    settings.setIgnoredSourceApps({});
    settings.setMaxItemBytes(5 * 1024 * 1024);
    settings.setDebounceMs(50);
    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);
    QSignalSpy excludedSpy(&watcher, &ClipboardWatcher::excludedSensitive);

    // With a custom pattern configured, the unscanned tail past 20k fails
    // closed (P9-27): the item is excluded even though nothing matched.
    const QString text(30000, QLatin1Char('y'));
    setClipboardText(watcher, text);
    QCOMPARE(capturedSpy.count(), 0);
    QVERIFY(excludedSpy.count() >= 1);

    settings.setCustomSensitivePatterns({});
}

void TestClipboardWatcher::sourceAttributionUsesEventTimeSnapshotAndIgnoreList()
{
    struct MutableTracker final : IActiveWindowTracker {
        ActiveWindowInfo info;
        ActiveWindowInfo activeWindow() const override { return info; }
    } tracker;

    SettingsManager settings;
    const QStringList oldIgnored = settings.ignoredSourceApps();
    const auto oldMode = settings.sensitiveMode();
    const int oldDebounce = settings.debounceMs();
    const bool oldPrimary = settings.monitorPrimarySelection();
    // Guard declared BEFORE watcher so watcher (and its signal/timer
    // connections) is destroyed before shared settings are restored.
    const auto restoreSettings = qScopeGuard([&]() {
        settings.setIgnoredSourceApps(oldIgnored);
        settings.setSensitiveMode(oldMode);
        settings.setDebounceMs(oldDebounce);
        settings.setMonitorPrimarySelection(oldPrimary);
        QGuiApplication::clipboard()->clear(QClipboard::Clipboard);
    });

    settings.setSensitiveMode(SettingsManager::SensitiveMode::Off);
    settings.setDebounceMs(100);
    settings.setMonitorPrimarySelection(false);
    settings.setIgnoredSourceApps({QStringLiteral("keepassxc")});

    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy spy(&watcher, &ClipboardWatcher::captured);
    watcher.start(); // real dataChanged -> onClipboardChanged -> debounce path

    // 1) Copy from ignored password manager, switch to Firefox within the
    // debounce window: must STILL be ignored (event-time attribution), not
    // bypass isSourceIgnored via the new foreground window.
    tracker.info = {QStringLiteral("keepassxc"), QStringLiteral("KeePassXC")};
    QGuiApplication::clipboard()->setText(QStringLiteral("copied-in-keepass"), QClipboard::Clipboard);
    tracker.info = {QStringLiteral("firefox"), QStringLiteral("Firefox")};
    QTest::qWait(450);
    QCOMPARE(capturedWithText(spy, QStringLiteral("copied-in-keepass")), -1);

    // 2) Copy from normal app, switch to ignored app before debounce fires:
    // must be captured and attributed to the ORIGINAL app (not dropped or
    // mislabeled as keepassxc).
    tracker.info = {QStringLiteral("firefox"), QStringLiteral("Firefox")};
    QGuiApplication::clipboard()->setText(QStringLiteral("copied-in-firefox"), QClipboard::Clipboard);
    tracker.info = {QStringLiteral("keepassxc"), QStringLiteral("KeePassXC")};
    QTest::qWait(450);
    ClipboardRecord record;
    QVERIFY(capturedWithText(spy, QStringLiteral("copied-in-firefox"), &record) >= 0);
    QCOMPARE(record.sourceApp, QStringLiteral("firefox"));
    QCOMPARE(record.sourceWindow, QStringLiteral("Firefox"));
}

void TestClipboardWatcher::dataControlActiveSuspendsQClipboardCaptureAndResumes()
{
    SettingsManager settings;
    const auto oldMode = settings.sensitiveMode();
    const int oldDebounce = settings.debounceMs();
    const bool oldPrimary = settings.monitorPrimarySelection();
    const auto restoreSettings = qScopeGuard([&]() {
        settings.setSensitiveMode(oldMode);
        settings.setDebounceMs(oldDebounce);
        settings.setMonitorPrimarySelection(oldPrimary);
    });
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Off);
    settings.setDebounceMs(50);
    settings.setMonitorPrimarySelection(false);

    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy spy(&watcher, &ClipboardWatcher::captured);

    watcher.setDataControlActive(true);
    QVERIFY(watcher.isDataControlActive());
    QGuiApplication::clipboard()->setText(QStringLiteral("while-data-control-live"),
                                         QClipboard::Clipboard);
    QVERIFY(QMetaObject::invokeMethod(&watcher, "onClipboardChanged", Qt::DirectConnection,
                                      Q_ARG(QClipboard::Mode, QClipboard::Clipboard)));
    QVERIFY(QMetaObject::invokeMethod(&watcher, "processPending", Qt::DirectConnection));
    QCOMPARE(spy.count(), 0); // neither queued change nor direct drain captures

    watcher.setDataControlActive(false);
    QVERIFY(!watcher.isDataControlActive());
    setClipboardText(watcher, QStringLiteral("after-data-control-stops"));
    QVERIFY(capturedWithText(spy, QStringLiteral("after-data-control-stops")) >= 0);
}

void TestClipboardWatcher::customRedactTimeoutDropsInsteadOfStoringPartialSecret()
{
    SettingsManager settings;
    const QStringList oldPatterns = settings.customSensitivePatterns();
    const auto oldMode = settings.sensitiveMode();
    const auto restoreSettings = qScopeGuard([&]() {
        settings.setCustomSensitivePatterns(oldPatterns);
        settings.setSensitiveMode(oldMode);
    });
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Redact);

    Tracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);
    QSignalSpy excludedSpy(&watcher, &ClipboardWatcher::excludedSensitive);
    QSignalSpy redactedSpy(&watcher, &ClipboardWatcher::redactedSensitive);

    // Catastrophic-backtracking patterns on a non-matching subject: the
    // shared budget must abort the redaction and the entry must be dropped,
    // never stored partially redacted.
    //
    // The patterns are overlapping-alternation nests (each resists PCRE2's
    // auto-possessification, unlike a bare "(a+)+$" which newer PCRE2
    // optimizes to a linear scan, making the test silently stop exercising
    // the budget). PCRE2's internal match limit bounds each individual
    // attempt to a few tens of milliseconds; the point here is that 32 of
    // them accumulate past the shared 150 ms redaction budget on any
    // realistic CPU, so the fail-closed drop path always runs.
    QStringList evilPatterns;
    for (int i = 0; i < 32; ++i)
        evilPatterns << QStringLiteral("(?:a|(?:%1))+$")
                            .arg(QString(i + 1, QLatin1Char('a')));
    settings.setCustomSensitivePatterns(evilPatterns);
    QString evilText(90, QLatin1Char('a'));
    evilText += QLatin1Char('!');
    QElapsedTimer timer;
    timer.start();
    setClipboardText(watcher, evilText);
    const qint64 ms = timer.elapsed();

    QCOMPARE(capturedSpy.count(), 0); // dropped, never partially redacted
    QCOMPARE(redactedSpy.count(), 0);
    QCOMPARE(excludedSpy.count(), 1);
    QVERIFY2(ms < 2500, qPrintable(QStringLiteral("custom redact took %1 ms").arg(ms)));

    // Normal custom pattern in Redact mode still stores full redacted text.
    settings.setCustomSensitivePatterns({QStringLiteral("tok-[0-9]+")});
    setClipboardText(watcher, QStringLiteral("token is tok-98765 end"));
    ClipboardRecord stored;
    QVERIFY(capturedWithText(capturedSpy, QStringLiteral("token is •••• end"), &stored) >= 0);
    QVERIFY(stored.sensitive);
}

QTEST_MAIN(TestClipboardWatcher)
#include "tst_clipboardwatcher.moc"
