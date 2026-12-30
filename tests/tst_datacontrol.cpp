#include <QtTest>
#include "../src/app/CaptureGate.h"
#include "../src/app/WlrDataControlHelper.h"
#include "../src/app/ActiveWindowTracker.h"

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QScopeGuard>

#include <fcntl.h>
#include <unistd.h>

class TestDataControl : public QObject {
    Q_OBJECT
private slots:
    void platformNameNotEmpty();
    void supportedFalseOnOffscreen();
    void diagnosticsContainsPlatform();
    void startStopNoCrashOffscreen();
    void suppressNoCrash();
    void protocolStateIsSafeBeforeStart();
    void repeatedLifecycleCallsRemainInactiveOffscreen();
    void seatRetriesAreBounded();
    void statusDescribesEveryState();
    void concurrentPipeReaderDoesNotStarveOnStalledFlavor();
};

void TestDataControl::platformNameNotEmpty()
{
    const QString plat = WlrDataControlHelper::platformName();
    if (plat.isEmpty()) {
        WlrDataControlHelper tmp(nullptr, nullptr);
        const QString diag = tmp.diagnostics();
        QVERIFY(!diag.isEmpty());
        return;
    }
    QVERIFY(!plat.isEmpty());
}

void TestDataControl::supportedFalseOnOffscreen()
{
    const QString plat = WlrDataControlHelper::platformName();
    if (plat == QLatin1String("offscreen") || plat.isEmpty()) {
        QVERIFY(!WlrDataControlHelper::isSupported());
        QVERIFY(!WlrDataControlHelper::isWayland());
        WlrDataControlHelper tmp(nullptr, nullptr);
        QVERIFY(!tmp.isActive());
    } else if (plat == QLatin1String("wayland")) {
        QVERIFY(WlrDataControlHelper::isSupported());
        QVERIFY(WlrDataControlHelper::isWayland());
    }
}

void TestDataControl::diagnosticsContainsPlatform()
{
    WlrDataControlHelper tmp(nullptr, nullptr);
    const QString diag = tmp.diagnostics();
    QVERIFY(!diag.isEmpty());
    const QString plat = WlrDataControlHelper::platformName();
    if (!plat.isEmpty())
        QVERIFY(diag.contains(plat, Qt::CaseInsensitive));
    QVERIFY(diag.contains(QStringLiteral("data-control"), Qt::CaseInsensitive));
}

void TestDataControl::startStopNoCrashOffscreen()
{
    // Dummy tracker for testing — X11 tracker is fine offscreen
    struct DummyTracker : IActiveWindowTracker {
        ActiveWindowInfo activeWindow() const override { return {}; }
    } dummy;
    WlrDataControlHelper helper(nullptr, &dummy);
    // Must not crash on offscreen
    helper.start();
    QVERIFY(!helper.isActive());
    helper.start(); // idempotent
    helper.stop();
    helper.stop();
    // diagnostics after stop still sane
    QVERIFY(!helper.diagnostics().isEmpty());
}

void TestDataControl::suppressNoCrash()
{
    struct DummyTracker : IActiveWindowTracker {
        ActiveWindowInfo activeWindow() const override { return {}; }
    } dummy;
    CaptureGate gate;
    WlrDataControlHelper helper(nullptr, &dummy);
    // Shared self-write gate (replaces the old per-path suppress window).
    helper.setCaptureGate(&gate);
    gate.expectOwnChange(QByteArrayLiteral("deadbeef"));
    // should not crash even without active manager
    QVERIFY(!helper.isActive());
}

void TestDataControl::protocolStateIsSafeBeforeStart()
{
    WlrDataControlHelper helper(nullptr, nullptr);
    QCOMPARE(helper.protocolVersion(), 0);
    QVERIFY(!helper.isActive());
    QVERIFY(!helper.diagnostics().isEmpty());
}

void TestDataControl::repeatedLifecycleCallsRemainInactiveOffscreen()
{
    WlrDataControlHelper helper(nullptr, nullptr);
    helper.stop();
    helper.stop();
    helper.start();
    helper.start();
    helper.stop();
    helper.stop();
    QVERIFY(!helper.isActive());
}

void TestDataControl::seatRetriesAreBounded()
{
    // The wl_seat retry loop must give up instead of polling forever when a
    // compositor never publishes a seat (500 ms apart; see the helper).
    const int limit = WlrDataControlHelper::seatRetryLimit();
    QVERIFY(limit > 0);
    QVERIFY(limit <= 120);
}

void TestDataControl::statusDescribesEveryState()
{
    using S = WlrDataControlHelper::StatusInputs;
    const QString gnome = QStringLiteral("GNOME");

    // Off Wayland the protocols never apply.
    S off;
    off.platform = QStringLiteral("xcb");
    QVERIFY(WlrDataControlHelper::describeStatus(off).contains(QStringLiteral("n/a")));

    // Mutter: no data-control global at all, after the registry settled. This
    // is the meaningful warning, not a crash or a silent fallback.
    S none;
    none.wayland = true;
    none.platform = gnome;
    none.registrySettled = true;
    const QString warn = WlrDataControlHelper::describeStatus(none);
    QVERIFY(warn.contains(QStringLiteral("neither")));
    QVERIFY(warn.contains(QStringLiteral("ext_data_control_manager_v1")));
    QVERIFY(warn.contains(QStringLiteral("zwlr_data_control_manager_v1")));
    QVERIFY(warn.contains(QStringLiteral("QClipboard")));
    QVERIFY(warn.contains(QStringLiteral("focused-window only")));
    QVERIFY(!warn.contains(QStringLiteral("active ✓")));

    // Before the first registry check, "no protocol" is unknown, not missing.
    S early = none;
    early.registrySettled = false;
    const QString pending = WlrDataControlHelper::describeStatus(early);
    QVERIFY(!pending.contains(QStringLiteral("neither")));
    QVERIFY(pending.contains(QStringLiteral("waiting for Wayland registry")));

    // Manager bound but no seat yet: not the "neither" warning.
    S noSeat = none;
    noSeat.extManager = true;
    const QString seat = WlrDataControlHelper::describeStatus(noSeat);
    QVERIFY(!seat.contains(QStringLiteral("neither")));
    QVERIFY(seat.contains(QStringLiteral("no seat/device yet")));

    // ext-data-control active (KWin): the version and the backend are named.
    S ext = none;
    ext.extManager = ext.extDevice = true;
    ext.extVersion = 1;
    const QString extText = WlrDataControlHelper::describeStatus(ext);
    QVERIFY(extText.contains(QStringLiteral("ext-data-control <b>active ✓</b> (v1)")));
    QVERIFY(!extText.contains(QStringLiteral("wlr-data-control")));

    // Both protocols active: both are listed.
    S both = ext;
    both.wlrManager = both.wlrDevice = true;
    both.wlrVersion = 2;
    QVERIFY(WlrDataControlHelper::describeStatus(both).contains(QStringLiteral(" + ")));

    // Platform names are escaped before they reach the rich-text label.
    S hostile = none;
    hostile.platform = QStringLiteral("<x>");
    QVERIFY(WlrDataControlHelper::describeStatus(hostile).contains(QStringLiteral("&lt;x&gt;")));
}

void TestDataControl::concurrentPipeReaderDoesNotStarveOnStalledFlavor()
{
    int p0[2] = {-1, -1};
    int p1[2] = {-1, -1};
    int p2[2] = {-1, -1};
    QVERIFY(::pipe(p0) == 0);
    QVERIFY(::pipe(p1) == 0);
    QVERIFY(::pipe(p2) == 0);

    // Job 0 is highest-priority and NEVER writes or closes its write end.
    // The sequential reader used to burn the entire budget on it and skip
    // every later flavor. Jobs 1 and 2 carry real data and EOF immediately.
    const QByteArray laterText = QByteArrayLiteral("0123456789abcdefghij-TRAIL");
    QVERIFY(::write(p1[1], laterText.constData(), laterText.size()) == laterText.size());
    ::close(p1[1]);
    const QByteArray laterHtml = QByteArrayLiteral("<b>x</b>");
    QVERIFY(::write(p2[1], laterHtml.constData(), laterHtml.size()) == laterHtml.size());
    ::close(p2[1]);

    const QVector<QPair<QString, int>> jobs = {
        {QStringLiteral("image/png"), p0[0]},
        {QStringLiteral("text/plain"), p1[0]},
        {QStringLiteral("text/html"), p2[0]},
    };
    QElapsedTimer timer;
    timer.start();
    const QHash<QString, QByteArray> blobs =
        WlrDataControlHelper::readOfferPipes(jobs, 16, 400); // per-flavor cap = 16 bytes
    const qint64 ms = timer.elapsed();
    // Check descriptor closure immediately before anything could reuse fds.
    const int fd0After = ::fcntl(p0[0], F_GETFD);
    const int fd1After = ::fcntl(p1[0], F_GETFD);
    const int fd2After = ::fcntl(p2[0], F_GETFD);
    ::close(p0[1]); // close the staller's write end held by the test

    QVERIFY2(ms < 2500, qPrintable(QStringLiteral("concurrent read took %1 ms").arg(ms)));
    QCOMPARE(fd0After, -1); // every pipe fd closed, including the staller's
    QCOMPARE(fd1After, -1);
    QCOMPARE(fd2After, -1);
    QVERIFY(!blobs.contains(QStringLiteral("image/png")));
    QCOMPARE(blobs.value(QStringLiteral("text/plain")), QByteArray("0123456789abcdef"));
    QCOMPARE(blobs.value(QStringLiteral("text/html")), laterHtml);
}

QTEST_MAIN(TestDataControl)
#include "tst_datacontrol.moc"
