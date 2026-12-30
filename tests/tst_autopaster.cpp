#include <QtTest>

#include "AutoPaster.h"
#include "PortalPaster.h"

#include <QBuffer>
#include <QClipboard>
#include <QDBusConnection>
#include <QDBusObjectPath>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMimeData>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrl>

class TestAutoPaster : public QObject
{
    Q_OBJECT

private slots:
    void copiesTextPayload();
    void copiesRichTextWithPlainTextFallback();
    void advertisesPlainTextBeforeHtmlForBrowserHeading();
    void copiesFilePayload();
    void copiesValidImagePayload();
    void rejectsMissingAndInvalidImagePayloads();
    void portalMethodDecisionMatrix();
    void platformPasteMethodMatrix();
    void pasteSignalsSeparateInjectionFromManualFallback();
    void portalFailureHintsTellHowToRetry();
    void portalReestablishDecisionMatrix();
    void portalCtrlVPlanPressesKeysyms();
    void portalAbsentFailsFastWithoutSession();
    void portalResponseSlotRegisteredAndConnectsOnBus();
    void portalSessionHandleReadsObjectPathAndString();
};

void TestAutoPaster::copiesTextPayload()
{
    AutoPaster paster(nullptr);
    ClipboardRecord record;
    record.id = 1;
    record.type = ContentType::Text;
    record.textData = QStringLiteral("hello clipboard");

    QSignalSpy failedSpy(&paster, &AutoPaster::failed);
    QVERIFY(paster.copyToClipboard(record));
    QCOMPARE(failedSpy.count(), 0);
    QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("hello clipboard"));
}

void TestAutoPaster::copiesRichTextWithPlainTextFallback()
{
    AutoPaster paster(nullptr);
    ClipboardRecord record;
    record.type = ContentType::RichText;
    record.textData = QStringLiteral("<p><b>Hello</b> <i>world</i></p>");

    QVERIFY(paster.copyToClipboard(record));
    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    QVERIFY(mime != nullptr);
    QVERIFY(mime->hasHtml());
    QVERIFY(mime->html().contains(QStringLiteral("<b>")));
    QCOMPARE(mime->text(), QStringLiteral("Hello world"));
    const QStringList formats = mime->formats();
    QVERIFY(formats.indexOf(QStringLiteral("text/plain")) >= 0);
    QVERIFY(formats.indexOf(QStringLiteral("text/html")) >= 0);
    QVERIFY(formats.indexOf(QStringLiteral("text/plain"))
            < formats.indexOf(QStringLiteral("text/html")));
}

void TestAutoPaster::advertisesPlainTextBeforeHtmlForBrowserHeading()
{
    AutoPaster paster(nullptr);
    ClipboardRecord record;
    record.type = ContentType::RichText;
    record.textData = QStringLiteral(
        "<meta http-equiv=\"content-type\" content=\"text/html; charset=utf-8\">"
        "<h1 class=\"style-scope ytd-watch-metadata\"><span dir=\"auto\" "
        "class=\"style-scope yt-formatted-string\">Astra çıktı</span></h1>");

    QVERIFY(paster.copyToClipboard(record));
    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    QVERIFY(mime != nullptr);
    QCOMPARE(mime->text(), QStringLiteral("Astra çıktı"));
    QVERIFY(mime->html().contains(QStringLiteral("ytd-watch-metadata")));
    const QStringList formats = mime->formats();
    QVERIFY(formats.indexOf(QStringLiteral("text/plain")) >= 0);
    QVERIFY(formats.indexOf(QStringLiteral("text/html")) >= 0);
    QVERIFY(formats.indexOf(QStringLiteral("text/plain"))
            < formats.indexOf(QStringLiteral("text/html")));
}

void TestAutoPaster::copiesFilePayload()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString first = dir.filePath(QStringLiteral("first.txt"));
    const QString second = dir.filePath(QStringLiteral("second.txt"));
    QVERIFY(QFile(first).open(QIODevice::WriteOnly));
    QVERIFY(QFile(second).open(QIODevice::WriteOnly));

    AutoPaster paster(nullptr);
    ClipboardRecord record;
    record.type = ContentType::Files;
    const QJsonArray paths{first, second};
    record.textData = QString::fromUtf8(QJsonDocument(paths).toJson(QJsonDocument::Compact));

    QVERIFY(paster.copyToClipboard(record));
    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    QVERIFY(mime != nullptr);
    QVERIFY(mime->hasUrls());
    const QList<QUrl> expectedUrls = {QUrl::fromLocalFile(first), QUrl::fromLocalFile(second)};
    QCOMPARE(mime->urls(), expectedUrls);
    QCOMPARE(mime->text(), first + QLatin1Char('\n') + second);
}

void TestAutoPaster::copiesValidImagePayload()
{
    QImage image(2, 3, QImage::Format_ARGB32);
    image.fill(QColor(QStringLiteral("#3daee9")));
    QByteArray png;
    QBuffer buffer(&png);
    QVERIFY(buffer.open(QIODevice::WriteOnly));
    QVERIFY(image.save(&buffer, "PNG"));

    AutoPaster paster(nullptr);
    ClipboardRecord record;
    record.type = ContentType::Image;
    record.blobData = png;
    record.hasBlob = true;

    QVERIFY(paster.copyToClipboard(record));
    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    QVERIFY(mime != nullptr);
    QVERIFY(mime->hasImage());
    const QImage restored = qvariant_cast<QImage>(mime->imageData());
    QCOMPARE(restored.size(), QSize(2, 3));
    QCOMPARE(restored.pixelColor(0, 0), QColor(QStringLiteral("#3daee9")));
}

void TestAutoPaster::rejectsMissingAndInvalidImagePayloads()
{
    AutoPaster paster(nullptr);
    QSignalSpy failedSpy(&paster, &AutoPaster::failed);

    ClipboardRecord missing;
    missing.type = ContentType::Image;
    QVERIFY(!paster.copyToClipboard(missing));
    QCOMPARE(failedSpy.count(), 1);
    QVERIFY(failedSpy.first().first().toString().contains(QStringLiteral("no stored payload")));

    ClipboardRecord invalid;
    invalid.type = ContentType::Image;
    invalid.hasBlob = true;
    invalid.blobData = QByteArrayLiteral("not a PNG");
    QVERIFY(!paster.copyToClipboard(invalid));
    QCOMPARE(failedSpy.count(), 2);
}

void TestAutoPaster::portalMethodDecisionMatrix()
{
    // R6 portal paste: X11 always tries key injection first (xdotool and the
    // notification stay as fallbacks inside AutoPaster); Wayland uses the
    // portal only when opted in AND its consented session is live.
    using Method = PortalPaster::Method;
    QCOMPARE(PortalPaster::pasteMethod(false, false), Method::XTest);
    QCOMPARE(PortalPaster::pasteMethod(false, true), Method::XTest);
    QCOMPARE(PortalPaster::pasteMethod(true, false), Method::Notification);
    QCOMPARE(PortalPaster::pasteMethod(true, true), Method::Portal);
}

void TestAutoPaster::platformPasteMethodMatrix()
{
    // The platform-name entry point pins the real call path: Wayland uses the
    // portal only when opted in AND its session is live, X11 tries key
    // injection first, and other platforms (offscreen tests) have no
    // injection path. A flipped isX11/isWayland argument once made the portal
    // path unreachable on Wayland — this matrix is its guard.
    using Method = PortalPaster::Method;
    QCOMPARE(PortalPaster::pasteMethodForPlatform(QStringLiteral("wayland"), true),
             Method::Portal);
    QCOMPARE(PortalPaster::pasteMethodForPlatform(QStringLiteral("wayland"), false),
             Method::Notification);
    QCOMPARE(PortalPaster::pasteMethodForPlatform(QStringLiteral("xcb"), true), Method::XTest);
    QCOMPARE(PortalPaster::pasteMethodForPlatform(QStringLiteral("xcb"), false), Method::XTest);
    QCOMPARE(PortalPaster::pasteMethodForPlatform(QStringLiteral("offscreen"), true),
             Method::Notification);
    QCOMPARE(PortalPaster::pasteMethodForPlatform(QStringLiteral("offscreen"), false),
             Method::Notification);
}

void TestAutoPaster::pasteSignalsSeparateInjectionFromManualFallback()
{
    if (QGuiApplication::platformName() == QLatin1String("xcb"))
        QSKIP("X11 would inject real keystrokes");
    AutoPaster paster(nullptr);
    ClipboardRecord record;
    record.id = 7;
    record.type = ContentType::Text;
    record.textData = QStringLiteral("paste outcome");
    record.hash = QByteArrayLiteral("paste-outcome");

    QSignalSpy pastedSpy(&paster, &AutoPaster::pasted);
    QSignalSpy manualSpy(&paster, &AutoPaster::manualPasteRequested);

    // Copy alone never claims a paste happened.
    QVERIFY(paster.copyToClipboard(record));
    QTest::qWait(250);
    QCOMPARE(pastedSpy.count(), 0);
    QCOMPARE(manualSpy.count(), 0);

    // No injection path on this platform: the notification fallback runs and
    // reports itself — pasted() is reserved for real keystrokes (portal
    // keysyms, XTest, xdotool).
    paster.paste(record);
    QTest::qWait(500);
    QCOMPARE(pastedSpy.count(), 0);
    QCOMPARE(manualSpy.count(), 1);
    QCOMPARE(manualSpy.first().first().toLongLong(), qint64(7));
}

void TestAutoPaster::portalFailureHintsTellHowToRetry()
{
    // Denied/timeout are surfaced as re-toggle hints — never silently.
    const QString denied = PortalPaster::reToggleHint(PortalPaster::Failure::Denied);
    const QString timeout = PortalPaster::reToggleHint(PortalPaster::Failure::Timeout);
    const QString portalError = PortalPaster::reToggleHint(PortalPaster::Failure::PortalError);
    for (const QString &hint : {denied, timeout, portalError}) {
        QVERIFY(!hint.isEmpty());
        QVERIFY(hint.contains(QStringLiteral("Toggle the portal paste setting")));
        QVERIFY(hint.contains(QStringLiteral("notification"))); // fallback stays
    }
    QVERIFY(denied != timeout);
    QVERIFY(timeout != portalError);
}

void TestAutoPaster::portalReestablishDecisionMatrix()
{
    // Auto re-establish after a portal restart: only when the caller still
    // wants a session, no attempt/session is in place, and the service is back.
    QVERIFY(!PortalPaster::shouldReestablish(false, false, false, true)); // opted out
    QVERIFY(!PortalPaster::shouldReestablish(true, true, false, true));   // attempt in flight
    QVERIFY(!PortalPaster::shouldReestablish(true, false, true, true));   // already live
    QVERIFY(!PortalPaster::shouldReestablish(true, false, false, false)); // portal absent
    QVERIFY(PortalPaster::shouldReestablish(true, false, false, true));   // portal returned
}

void TestAutoPaster::portalCtrlVPlanPressesKeysyms()
{
    // The exact RemoteDesktop chord: Control_L down, V down, V up,
    // Control_L up (XKB keysyms).
    const QVector<PortalPaster::KeyPress> plan = PortalPaster::ctrlVPlan();
    QCOMPARE(plan.size(), 4);
    QCOMPARE(plan.at(0).keysym, quint32(0xFFE3));
    QVERIFY(plan.at(0).press);
    QCOMPARE(plan.at(1).keysym, quint32(0x0076));
    QVERIFY(plan.at(1).press);
    QCOMPARE(plan.at(2).keysym, quint32(0x0076));
    QVERIFY(!plan.at(2).press);
    QCOMPARE(plan.at(3).keysym, quint32(0xFFE3));
    QVERIFY(!plan.at(3).press);
}

void TestAutoPaster::portalAbsentFailsFastWithoutSession()
{
    // No portal on the bus (offscreen CI included): probing is sync and
    // cheap, the session never goes live, and pasting reports false so the
    // caller keeps the notification fallback — no hang, no prompt.
    QVERIFY(!PortalPaster::isServicePresent(
        QStringLiteral("org.freedesktop.portal.DefinitelyNotHere")));
    PortalPaster portal;
    QVERIFY(!portal.hasSession());
    QSignalSpy changedSpy(&portal, &PortalPaster::sessionChanged);
    QVERIFY(!portal.paste());
    QCOMPARE(changedSpy.count(), 0); // nothing attempted, nothing reported
    portal.closeSession(); // idempotent teardown, still nothing
    QCOMPARE(changedSpy.count(), 0);
    QVERIFY(!portal.hasSession());

    // ensureSession never hangs: without a portal it fails synchronously,
    // with one it attempts in the background (still no live session here).
    portal.ensureSession();
    QVERIFY(!portal.hasSession());
    QVERIFY(changedSpy.count() <= 1);
    portal.closeSession(); // cancels any in-flight attempt
    QVERIFY(!portal.hasSession());
}

void TestAutoPaster::portalResponseSlotRegisteredAndConnectsOnBus()
{
    // PortalPaster::onPortalResponse was connected via SLOT(onPortalResponse(
    // uint, QVariantMap)) but declared as a plain method (not a slot), so
    // moc never registered it and QDBusConnection::connect failed at runtime
    // without ever delivering a single Response. Pin both moc registration
    // and a real QDBusConnection::connect/disconnect round-trip.
    QVERIFY(PortalPaster::staticMetaObject.indexOfMethod(
                "onPortalResponse(uint,QVariantMap)") >= 0);

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected()) {
        PortalPaster paster;
        const QString reqPath = QStringLiteral("/org/egoboard/test/cursor-unit-request");
        QVERIFY(bus.connect(PortalPaster::portalServiceName(), reqPath,
                            QStringLiteral("org.freedesktop.portal.Request"),
                            QStringLiteral("Response"), &paster,
                            SLOT(onPortalResponse(uint, QVariantMap))));
        QVERIFY(bus.disconnect(PortalPaster::portalServiceName(), reqPath,
                               QStringLiteral("org.freedesktop.portal.Request"),
                               QStringLiteral("Response"), &paster,
                               SLOT(onPortalResponse(uint, QVariantMap))));
    }
}

void TestAutoPaster::portalSessionHandleReadsObjectPathAndString()
{
    const QString path = QStringLiteral("/org/freedesktop/portal/desktop/session/1_42/abc123");
    QVariantMap results;
    // Real portal returns type 'o' (QDBusObjectPath); QVariant::toString() is "".
    results.insert(QStringLiteral("session_handle"),
                   QVariant::fromValue(QDBusObjectPath(path)));
    QCOMPARE(PortalPaster::extractSessionHandle(results), path);

    QVariantMap stringResults;
    stringResults.insert(QStringLiteral("session_handle"), path);
    QCOMPARE(PortalPaster::extractSessionHandle(stringResults), path);

    QVERIFY(PortalPaster::extractSessionHandle({}).isEmpty());

    PortalPaster paster;
    QVERIFY(!paster.hasSession()); // never true without a granted Start
    QVERIFY(!paster.paste());     // falls back instead of dropping keys
}

QTEST_MAIN(TestAutoPaster)
#include "tst_autopaster.moc"
