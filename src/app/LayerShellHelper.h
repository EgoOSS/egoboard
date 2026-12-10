#pragma once
#include <QObject>
#include <QPoint>
#include <QSize>
#include <QString>
#include <QStringList>

class QWindow;
class QScreen;

// Thin wrapper around LayerShellQt (KDE) for the QuickPaste popup.
// On Wayland + KWin it promotes the popup to a wlr-layer-shell overlay
// with exclusive keyboard grab, so number keys work without focus hacks.
// On X11 / offscreen / compositors without wlr-layer-shell it is a
// no-op and the caller falls back to cursor-anchored QWidget::move().
class LayerShellHelper : public QObject {
    Q_OBJECT
public:
    static bool isWayland();
    // True only when the platform is wayland, LayerShellQt is linked in,
    // and the compositor advertises zwlr_layer_shell_v1. A linked library
    // alone is not enough: LayerShellQt would silently make a plain toplevel.
    // Offscreen/CI returns false — keeps tests headless.
    static bool isAvailable();
    // Live compositor check: one registry roundtrip on the native Wayland
    // display, cached once it succeeds. False off Wayland, with no display
    // yet, or when LayerShellQt is not built. GUI thread only.
    static bool compositorAdvertisesLayerShell();
    // Pure matrix behind compositorAdvertisesLayerShell(): the list is the
    // interface names announced by the registry.
    static bool advertisesLayerShell(const QStringList &globals);
    // Human-readable one-liner for Settings diagnostics.
    static QString diagnostics();
    static QString platformName();

    // Configure `window` as a layer-shell overlay positioned near `cursorPos`
    // on `screen` with `desiredSize` (from QWidget::sizeHint). No-op when
    // !isAvailable(). Must be called before the window is shown (or while
    // it has a native handle); safe to call multiple times to reposition.
    static void configureForQuickPaste(QWindow *window, QScreen *screen,
                                       QSize desiredSize, QPoint cursorPos);
};
