#include "LayerShellHelper.h"

#ifdef EGOBOARD_HAVE_LAYERSHELLQT
#include <LayerShellQt/Window>
#endif

#include <QGuiApplication>
#include <QScreen>
#include <QWindow>

#ifdef EGOBOARD_HAVE_LAYERSHELLQT
#include <QtGui/qguiapplication_platform.h>
#endif

#include <optional>

#ifdef EGOBOARD_HAVE_LAYERSHELLQT
#include <wayland-client.h>
#endif

namespace {
#ifdef EGOBOARD_HAVE_LAYERSHELLQT
// Interface names announced by the registry during one roundtrip.
struct GlobalSweep {
    QStringList interfaces;
};

void onGlobal(void *data, wl_registry *, uint32_t, const char *interface, uint32_t)
{
    static_cast<GlobalSweep *>(data)->interfaces.append(QString::fromUtf8(interface));
}

void onGlobalRemove(void *, wl_registry *, uint32_t) {}

const wl_registry_listener kRegistryListener{onGlobal, onGlobalRemove};

template<typename LayerWindow>
void setOptionalLayerWindowHints(LayerWindow *layerWindow, QSize desiredSize, QScreen *screen)
{
    if constexpr (requires(LayerWindow &candidate, QSize size) {
                      candidate.setDesiredSize(size);
                  }) {
        layerWindow->setDesiredSize(desiredSize);
    }
    if constexpr (requires(LayerWindow &candidate, QScreen *targetScreen) {
                      candidate.setScreen(targetScreen);
                  }) {
        if constexpr (requires(LayerWindow &candidate) { candidate.screen(); }) {
            if (layerWindow->screen() != screen)
                layerWindow->setScreen(screen);
        } else {
            layerWindow->setScreen(screen);
        }
    }
    if constexpr (requires(LayerWindow &candidate) {
                      candidate.setWantsToBeOnActiveScreen(false);
                  }) {
        layerWindow->setWantsToBeOnActiveScreen(false);
    }
}

// Runs the registry roundtrip on a private queue, so Qt's own dispatch never
// sees these events. nullopt when the connection cannot answer.
std::optional<QStringList> advertisedGlobals(wl_display *display)
{
    wl_event_queue *queue = wl_display_create_queue(display);
    if (!queue)
        return std::nullopt;
    wl_display *wrapper = static_cast<wl_display *>(wl_proxy_create_wrapper(display));
    wl_proxy_set_queue(reinterpret_cast<wl_proxy *>(wrapper), queue);
    wl_registry *registry = wl_display_get_registry(wrapper);
    wl_proxy_wrapper_destroy(wrapper);

    std::optional<QStringList> result;
    if (registry) {
        GlobalSweep sweep;
        wl_registry_add_listener(registry, &kRegistryListener, &sweep);
        if (wl_display_roundtrip_queue(display, queue) >= 0)
            result = sweep.interfaces;
        wl_registry_destroy(registry);
    }
    wl_event_queue_destroy(queue);
    return result;
}
#endif
} // namespace

bool LayerShellHelper::isWayland()
{
    return QGuiApplication::platformName() == QLatin1String("wayland");
}

QString LayerShellHelper::platformName()
{
    return QGuiApplication::platformName();
}

bool LayerShellHelper::advertisesLayerShell(const QStringList &globals)
{
    return globals.contains(QLatin1String("zwlr_layer_shell_v1"));
}

bool LayerShellHelper::compositorAdvertisesLayerShell()
{
#ifdef EGOBOARD_HAVE_LAYERSHELLQT
    static std::optional<bool> cached;
    if (cached)
        return *cached;
    if (!isWayland())
        return false;
    auto *native = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    wl_display *display = native ? native->display() : nullptr;
    if (!display)
        return false; // not cached: the display may appear later
    const auto globals = advertisedGlobals(display);
    if (!globals)
        return false; // connection unusable: ask again next time
    cached = advertisesLayerShell(*globals);
    return *cached;
#else
    return false;
#endif
}

bool LayerShellHelper::isAvailable()
{
#ifdef EGOBOARD_HAVE_LAYERSHELLQT
    // LayerShellQt alone cannot tell a compositor without layer-shell from
    // one with it; it would quietly make a regular toplevel. Ask the registry.
    return isWayland() && compositorAdvertisesLayerShell();
#else
    return false;
#endif
}

QString LayerShellHelper::diagnostics()
{
    const QString plat = platformName();
    const bool wayland = isWayland();
#ifdef EGOBOARD_HAVE_LAYERSHELLQT
    if (wayland && !compositorAdvertisesLayerShell()) {
        return QStringLiteral("Platform: <b>Wayland</b> (%1) · Layer-shell: <b>not advertised</b> by this compositor (no <code>zwlr_layer_shell_v1</code>) · Quick paste: cursor <code>move()</code> popup, no exclusive keyboard grab.").arg(plat.toHtmlEscaped());
    }
    if (wayland) {
        return QStringLiteral("Platform: <b>Wayland</b> (%1) · Layer-shell: <b>available</b> (compositor advertises <code>zwlr_layer_shell_v1</code>) · Quick paste: <b>layer-shell overlay</b> — exclusive keyboard grab, cursor-anchored via margins.").arg(plat.toHtmlEscaped());
    }
    return QStringLiteral("Platform: <b>%1</b> · Layer-shell: <b>n/a</b> (Wayland-only) · Quick paste: cursor-anchored <code>move()</code> popup. On Wayland + KWin it upgrades to layer-shell automatically.").arg(plat.toHtmlEscaped());
#else
    if (wayland) {
        return QStringLiteral("Platform: <b>Wayland</b> (%1) · Layer-shell: <b>not built</b> (LayerShellQt missing at compile time) · Quick paste: cursor <code>move()</code>. Install <code>layer-shell-qt</code> and rebuild to enable overlay.").arg(plat.toHtmlEscaped());
    }
    return QStringLiteral("Platform: <b>%1</b> · Layer-shell: <b>n/a</b> (Wayland-only) · Quick paste: cursor popup (X11/offscreen).").arg(plat.toHtmlEscaped());
#endif
}

void LayerShellHelper::configureForQuickPaste(QWindow *window, QScreen *screen,
                                              QSize desiredSize, QPoint cursorPos)
{
    if (!window || !screen)
        return;
#ifdef EGOBOARD_HAVE_LAYERSHELLQT
    if (!isAvailable())
        return;

    // Compute offset from the screen's geometry origin to the cursor-clamped pos.
    // QuickPasteMenu already clamps `cursorPos` inside availableGeometry, so we
    // just translate to screen-local coordinates for the margin.
    const QRect geom = screen->geometry();
    const int marginLeft = cursorPos.x() - geom.x();
    const int marginTop  = cursorPos.y() - geom.y();

    auto *ls = LayerShellQt::Window::get(window);
    if (!ls)
        return;

    // Anchored to top+left: the surface's top-left corner is offset by margins
    // from the output's origin. exclusiveZone=-1 means "don't reserve space".
    ls->setLayer(LayerShellQt::Window::LayerOverlay);
    ls->setAnchors(LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop | LayerShellQt::Window::AnchorLeft));
    ls->setMargins(QMargins(marginLeft, marginTop, 0, 0));
    ls->setExclusiveZone(-1);
    ls->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityExclusive);
    ls->setScope(QStringLiteral("egoboard-quickpaste"));
    // These hints arrived after the base layer-shell API; older distro
    // packages retain their compositor-default size/output selection.
    setOptionalLayerWindowHints(ls, desiredSize, screen);
    ls->setCloseOnDismissed(false);
#else
    Q_UNUSED(window)
    Q_UNUSED(screen)
    Q_UNUSED(desiredSize)
    Q_UNUSED(cursorPos)
#endif
}
