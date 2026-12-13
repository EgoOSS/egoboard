// P9-31: X11 compatibility evidence.
//
// Runs against a real X server (Xvfb + an EWMH window manager) instead of the
// offscreen platform, so the X11-only pieces are exercised end to end:
//   - X11ActiveWindowTracker reads _NET_ACTIVE_WINDOW and the source process,
//   - ClipboardWatcher captures through the real X11 clipboard with that
//     source metadata (the shared seam, not an X11 special case),
//   - AutoPaster refuses to inject Ctrl+V when our own window still holds
//     focus and falls back to the manual-paste notification,
//   - XTest availability matches the build.
// On any other platform every slot skips; scripts/check-x11.sh supplies Xvfb.

#include <QtTest>

#include "AutoPaster.h"
#include "ClipboardWatcher.h"
#include "SettingsManager.h"
#include "X11ActiveWindowTracker.h"

#include <QClipboard>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QWidget>

class TestX11 : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void trackerReadsActiveWindow();
    void captureCarriesX11SourceMetadata();
    void pasteFallsBackWhenFocusIsUnsafe();
    void xtestAvailabilityMatchesTheBuild();

private:
    QTemporaryDir m_configDir;
};

void TestX11::initTestCase()
{
    QVERIFY(m_configDir.isValid());
    qputenv("XDG_CONFIG_HOME", m_configDir.path().toUtf8());
    if (QGuiApplication::platformName() != QLatin1String("xcb"))
        QSKIP("X11-only suite; run scripts/check-x11.sh for the xcb evidence");
}

void TestX11::trackerReadsActiveWindow()
{
    QWidget window;
    window.setWindowTitle(QStringLiteral("Egoboard X11 probe"));
    window.resize(320, 120);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.activateWindow();
    window.raise();
    QTest::qWait(300);

    X11ActiveWindowTracker tracker;
    const ActiveWindowInfo info = tracker.activeWindow();
    if (info.isEmpty()) {
        // A bare Xvfb has no EWMH window manager; the evidence script requires
        // one, so there a miss is a failure, not a silent skip.
        if (qEnvironmentVariableIsSet("EGOBOARD_EXPECT_X11_WM"))
            QFAIL("no active window reported although a window manager is expected");
        QSKIP("no EWMH window manager on this X server");
    }
    QCOMPARE(info.windowTitle, window.windowTitle());
    QVERIFY(!info.appIdentifier.isEmpty());
    // The tracker prefers /proc/<pid>/comm; this process is the test binary.
    QFile comm(QStringLiteral("/proc/self/comm"));
    if (comm.open(QIODevice::ReadOnly))
        QCOMPARE(info.appIdentifier, QString::fromUtf8(comm.readAll().trimmed()));
}

void TestX11::captureCarriesX11SourceMetadata()
{
    SettingsManager settings;
    settings.setSensitiveMode(SettingsManager::SensitiveMode::Off);
    settings.setDebounceMs(50);

    // Keep a real window focused so the capture path sees an active window
    // (the source metadata comes from the same tracker the app uses).
    QWidget window;
    window.setWindowTitle(QStringLiteral("Egoboard capture probe"));
    window.resize(240, 100);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.activateWindow();
    QTest::qWait(200);

    X11ActiveWindowTracker tracker;
    ClipboardWatcher watcher(QGuiApplication::clipboard(), &settings, &tracker);
    QSignalSpy capturedSpy(&watcher, &ClipboardWatcher::captured);

    QGuiApplication::clipboard()->setText(QStringLiteral("x11 capture probe"),
                                          QClipboard::Clipboard);
    QVERIFY(QMetaObject::invokeMethod(&watcher, "processPending", Qt::DirectConnection));

    ClipboardRecord record;
    bool found = false;
    for (int i = 0; i < capturedSpy.size(); ++i) {
        const ClipboardRecord candidate = capturedSpy.at(i).at(0).value<ClipboardRecord>();
        if (candidate.textData == QStringLiteral("x11 capture probe")) {
            record = candidate;
            found = true;
            break;
        }
    }
    QVERIFY(found);
    QCOMPARE(record.type, ContentType::Text);
    QVERIFY(!record.hash.isEmpty());
    // Source metadata comes from the shared tracker seam. With no focused
    // window (bare Xvfb) the tracker yields nothing; that is a valid state,
    // so only require it when the server has a window manager.
    if (qEnvironmentVariableIsSet("EGOBOARD_EXPECT_X11_WM"))
        QVERIFY(!record.sourceApp.isEmpty());
}

void TestX11::pasteFallsBackWhenFocusIsUnsafe()
{
    // Paste must never inject into egoboard itself: our own window keeps
    // keyboard focus, so the focus check fails and the manual notification
    // is the only outcome.
    QWidget ours;
    ours.setWindowTitle(QStringLiteral("Egoboard focus owner"));
    ours.resize(200, 80);
    ours.show();
    QVERIFY(QTest::qWaitForWindowExposed(&ours));
    ours.activateWindow();
    QTest::qWait(200);

    AutoPaster paster(nullptr);
    ClipboardRecord record;
    record.id = 1;
    record.type = ContentType::Text;
    record.textData = QStringLiteral("x11 paste probe");
    record.hash = record.computeHash();

    QSignalSpy pastedSpy(&paster, &AutoPaster::pasted);
    QSignalSpy manualSpy(&paster, &AutoPaster::manualPasteRequested);
    paster.paste(record);
    QTRY_COMPARE_WITH_TIMEOUT(manualSpy.count(), 1, 3000);
    QCOMPARE(pastedSpy.count(), 0);
    QCOMPARE(manualSpy.first().first().toLongLong(), qint64(1));
}

void TestX11::xtestAvailabilityMatchesTheBuild()
{
#ifdef EGOBOARD_HAVE_XTEST
    QVERIFY(AutoPaster::canSimulateKeys());
#else
    // Built without XTest: the xdotool/notification path is the only one, and
    // canSimulateKeys() must reflect that instead of claiming injection.
    QCOMPARE(AutoPaster::canSimulateKeys(),
             QStandardPaths::findExecutable(QStringLiteral("xdotool")) != QString());
#endif
}

QTEST_MAIN(TestX11)
#include "tst_x11.moc"
