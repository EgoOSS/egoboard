#include "AutoPaster.h"

#include "CaptureGate.h"
#include "PortalPaster.h"
#include "SettingsManager.h"

#include <KNotification>

#include <QBuffer>
#include <QClipboard>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMimeData>
#include <QProcess>
#include <QStandardPaths>
#include <QTextDocument>
#include <QTimer>

#ifdef EGOBOARD_HAVE_XTEST
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>
#endif

namespace {

// Let the window manager hand keyboard focus back to the previous window
// before we inject Ctrl+V.
constexpr int kFocusReturnDelayMs = 180;

// Builds the QMimeData for a record and, when recaptureHash is given, fills
// it with the hash a capture path will compute once this content round-trips
// through the clipboard. Text/HTML/files round-trip byte-identically (the
// record's own hash applies); images are rebuilt through a PNG re-encode by
// both capture paths, so the hash of those exact bytes is predicted instead.
std::unique_ptr<QMimeData> buildMimeData(const ClipboardRecord &record,
                                         QByteArray *recaptureHash = nullptr)
{
    auto mime = std::make_unique<QMimeData>();
    switch (record.type) {
    case ContentType::Text:
        mime->setText(record.textData);
        break;
    case ContentType::RichText: {
        QTextDocument document;
        document.setHtml(record.textData);
        // Clipboard consumers that select the first supported text flavor
        // should get the plain fallback, not the HTML source.
        mime->setText(document.toPlainText());
        mime->setHtml(record.textData);
        break;
    }
    case ContentType::Image: {
        if (!record.hasBlob)
            return nullptr;
        QImage image;
        image.loadFromData(record.blobData, "PNG");
        if (image.isNull())
            return nullptr;
        if (recaptureHash) {
            QByteArray png;
            QBuffer buffer(&png);
            buffer.open(QIODevice::WriteOnly);
            image.save(&buffer, "PNG");
            *recaptureHash = ClipboardRecord::hashPayload(ContentType::Image, png);
        }
        mime->setImageData(image);
        break;
    }
    case ContentType::Files: {
        const QJsonArray array = QJsonDocument::fromJson(record.textData.toUtf8()).array();
        QList<QUrl> urls;
        QStringList paths;
        for (const auto &value : array) {
            // Stored paths are untrusted at paste time: only absolute local
            // paths go back onto the clipboard, never relative or URL forms.
            const QString path = value.toString();
            if (!QFileInfo(path).isAbsolute() || path.contains(QLatin1Char('\0')))
                continue;
            paths.append(path);
            urls.append(QUrl::fromLocalFile(path));
        }
        mime->setUrls(urls);
        mime->setText(paths.join(QLatin1Char('\n')));
        break;
    }
    }
    if (recaptureHash)
        *recaptureHash = record.computeHash();
    return mime;
}

} // namespace

AutoPaster::AutoPaster(CaptureGate *gate, QObject *parent)
    : QObject(parent)
    , m_gate(gate)
{
}

AutoPaster::~AutoPaster()
{
#ifdef EGOBOARD_HAVE_XTEST
    if (m_x11Display)
        XCloseDisplay(static_cast<Display *>(m_x11Display));
#endif
}

bool AutoPaster::copyToClipboard(const ClipboardRecord &record)
{
    QByteArray recaptureHash;
    auto mime = buildMimeData(record, &recaptureHash);
    if (!mime) {
        emit failed(QObject::tr("This entry has no stored payload (it exceeded the size limit)."));
        return false;
    }

    // One shared self-write gate for both capture paths: register the hash
    // this write will produce so the echo is dropped instead of recorded.
    if (m_gate)
        m_gate->expectOwnChange(recaptureHash);
    QGuiApplication::clipboard()->setMimeData(mime.release(), QClipboard::Clipboard);
    return true;
}

bool AutoPaster::canSimulateKeys()
{
#ifdef EGOBOARD_HAVE_XTEST
    if (QGuiApplication::platformName() == QLatin1String("xcb"))
        return true;
#endif
    return QStandardPaths::findExecutable(QStringLiteral("xdotool")) != QString();
}

void AutoPaster::paste(const ClipboardRecord &record, QWidget *windowToHide)
{
    // Same clipboard-set path as copyToClipboard(); failure already notified.
    if (!copyToClipboard(record))
        return;

    // Give the focus back to the user's app before injecting keys.
    if (windowToHide)
        windowToHide->hide();

    QTimer::singleShot(kFocusReturnDelayMs, this, [this, id = record.id] {
        if (simulateCtrlV())
            emit pasted(id);
        else
            emit manualPasteRequested(id);
    });
}

bool AutoPaster::simulateCtrlV()
{
    const bool portalReady = QGuiApplication::platformName() != QLatin1String("xcb")
        && m_settings && m_settings->portalPasteEnabled()
        && m_portal && m_portal->hasSession();
    // Opt-in Wayland portal: only through a live consented session; anything
    // else (flag off, no portal, session down) keeps the notification below.
    // The platform name goes in directly — passing a negated flag here once
    // kept the portal path unreachable on Wayland.
    switch (PortalPaster::pasteMethodForPlatform(QGuiApplication::platformName(),
                                                 portalReady)) {
    case PortalPaster::Method::Portal:
        if (m_portal && m_portal->paste())
            return true;
        break;
    case PortalPaster::Method::XTest:
        // X11 paste focus check (security hardening): never inject blindly
        // into whatever window happens to hold focus after the hide delay.
        if (!pasteFocusLooksSafe())
            break; // fall through to the manual notification
#ifdef EGOBOARD_HAVE_XTEST
        if (xtestPaste())
            return true;
#endif
        if (xdotoolPaste())
            return true;
        break;
    case PortalPaster::Method::Notification:
        break;
    }

    KNotification::event(
        QStringLiteral("pasteReady"),
        QObject::tr("Ready to paste"),
        QObject::tr("Copied to clipboard — press Ctrl+V to paste it."),
        QStringLiteral("edit-paste"),
        KNotification::CloseOnTimeout);
    return false;
}

bool AutoPaster::pasteFocusLooksSafe()
{
    // Qt-level check (all builds): if one of egoboard's own windows still
    // holds keyboard focus, the hide delay expired without the focus moving
    // to the user's app — keystrokes would land in egoboard itself.
    if (QGuiApplication::focusWindow())
        return false;
#ifdef EGOBOARD_HAVE_XTEST
    // Xlib check (when available): the cases Qt cannot see — no focused
    // window at all (None) or the PointerRoot pseudo-focus, where keys would
    // follow the pointer instead of a target window.
    if (!m_x11Display)
        m_x11Display = XOpenDisplay(nullptr);
    Display *display = static_cast<Display *>(m_x11Display);
    if (!display)
        return false; // no X connection: the focus cannot be verified
    Window focus = None;
    int revertTo = RevertToNone;
    XGetInputFocus(display, &focus, &revertTo);
    if (focus == None || focus == PointerRoot)
        return false;
#endif
    return true;
}

bool AutoPaster::xtestPaste()
{
#ifdef EGOBOARD_HAVE_XTEST
    if (!m_x11Display)
        m_x11Display = XOpenDisplay(nullptr);
    Display *display = static_cast<Display *>(m_x11Display);
    if (!display)
        return false;
    const KeyCode control = XKeysymToKeycode(display, XK_Control_L);
    const KeyCode v = XKeysymToKeycode(display, XK_V);
    if (control == 0 || v == 0)
        return false;
    XTestFakeKeyEvent(display, control, True, CurrentTime);
    XTestFakeKeyEvent(display, v, True, CurrentTime);
    XTestFakeKeyEvent(display, v, False, CurrentTime);
    XTestFakeKeyEvent(display, control, False, CurrentTime);
    XFlush(display);
    return true;
#else
    return false;
#endif
}

bool AutoPaster::xdotoolPaste()
{
    if (!m_xdotoolChecked) {
        // Resolve once and launch the absolute path: a bare name would be
        // re-resolved through PATH at spawn and could pick a planted binary
        // from a user-writable PATH directory.
        m_xdotoolPath = QStandardPaths::findExecutable(QStringLiteral("xdotool"));
        m_xdotoolChecked = true;
    }
    if (m_xdotoolPath.isEmpty())
        return false;
    return QProcess::startDetached(m_xdotoolPath,
                                   {QStringLiteral("key"), QStringLiteral("--clearmodifiers"),
                                    QStringLiteral("ctrl+v")});
}
