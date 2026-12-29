#include "surface.h"
#include "backends.h"
#include <QApplication>
#include <QLibrary>
#include <QTimer>
#include <QWindow>
#ifdef HAVE_XCB
#include <xcb/xcb.h>
#endif

namespace shutter {
namespace {
constexpr int settle = 50;

// Keep KDE's Qt Wayland integration paired with the distribution's Qt.
// Window::get and the optional size setter have no Qt property equivalent.
struct Layers {
    QLibrary library{"libLayerShellQtInterface.so.6"};
    using Get = QObject* (*)(QWindow*);
    using Size = void (*)(QObject*, const QSize&);
    Get get = reinterpret_cast<Get>(library.resolve("_ZN12LayerShellQt6Window3getEP7QWindow"));
    Size size = reinterpret_cast<Size>(
        library.resolve("_ZN12LayerShellQt6Window14setDesiredSizeERK5QSize"));
};
Layers& layers() {
    static Layers instance;
    return instance;
}
bool layered() {
    static const bool yes = qApp->platformName() == "wayland" && layerShell() && layers().get;
    return yes;
}
} // namespace

void Surface::choosePlatform() {
    const bool wayland = !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY");
    if (!qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        return;
    if (wayland && !layerShell() && !qEnvironmentVariableIsEmpty("DISPLAY"))
        qputenv("QT_QPA_PLATFORM", "xcb");
}
bool Surface::placeable() {
    return layered() || qApp->platformName() == "xcb" || qApp->platformName() == "offscreen";
}
bool Surface::translucent() {
#ifdef HAVE_XCB
    if (auto* x = qApp->nativeInterface<QNativeInterface::QX11Application>();
        x && x->connection()) {
        auto* c = x->connection();
        static constexpr char name[] = "_NET_WM_CM_S0";
        auto* atom = xcb_intern_atom_reply(c, xcb_intern_atom(c, 1, sizeof name - 1, name), nullptr);
        const auto id = atom ? atom->atom : 0;
        std::free(atom);
        if (!id)
            return false;
        auto* owner = xcb_get_selection_owner_reply(c, xcb_get_selection_owner(c, id), nullptr);
        const bool found = owner && owner->owner;
        std::free(owner);
        return found;
    }
#endif
    return true;
}

Surface::Surface(const QString& scope, Input input)
    : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
                           Qt::X11BypassWindowManagerHint),
      input(input) {
    setAttribute(Qt::WA_TranslucentBackground);
    setWindowTitle("Solar");
    if (input != Keys) {
        setAttribute(Qt::WA_ShowWithoutActivating);
        setWindowFlag(Qt::WindowDoesNotAcceptFocus);
    }
    if (input == Nothing)
        setWindowFlag(Qt::WindowTransparentForInput);
    winId();
    attachLayer(windowHandle(), scope, input == Keys, false);
}
bool Surface::attachLayer(QWindow* window, const QString& scope, bool keys, bool fullscreen) {
    if (!layered())
        return false;
    auto* layer = layers().get(window);
    if (!layer)
        return false;
    layer->setProperty("scope", scope);
    layer->setProperty("layer", "LayerOverlay");
    // zwlr_layer_surface_v1 anchor bits: top, bottom, left, right.
    layer->setProperty("anchors", fullscreen ? 15 : 5);
    layer->setProperty("exclusionZone", -1);
    layer->setProperty("keyboardInteractivity", keys ? "KeyboardInteractivityExclusive"
                                                      : "KeyboardInteractivityNone");
    layer->setProperty("activateOnShow", keys);
    if (fullscreen && layers().size)
        layers().size(layer, {0, 0});
    return true;
}
void Surface::place(QScreen* target, const QRect& area) {
    if (auto* layer = layered() ? layers().get(windowHandle()) : nullptr) {
        if (windowHandle()->screen() != target) {
            const bool shown = isVisible();
            hide();
            windowHandle()->setScreen(target);
            setScreen(target);
            if (shown)
                QTimer::singleShot(0, this, &QWidget::show);
        }
        const auto at = area.topLeft() - target->geometry().topLeft();
        layer->setProperty("margins", QVariant::fromValue(QMargins(at.x(), at.y(), 0, 0)));
        resize(area.size());
        update();
        return;
    }
    setScreen(target);
    setGeometry(area);
}
void Surface::vanish(std::function<void()> then) {
    if (!isVisible()) {
        if (then)
            then();
        return;
    }
    clear = true;
    for (auto* child : findChildren<QWidget*>(Qt::FindDirectChildrenOnly))
        if (child->isVisible()) {
            covered << child;
            child->hide();
        }
    repaint();
    QTimer::singleShot(settle, this, [this, then = std::move(then)] {
        hide();
        if (then)
            then();
    });
}
void Surface::accept(const QRegion& part) {
    clicks = part;
    if (qApp->platformName() == "wayland" && windowHandle())
        windowHandle()->setMask(part);
}
void Surface::showEvent(QShowEvent* event) {
    clear = false;
    for (const auto& child : std::exchange(covered, {}))
        if (child)
            child->show();
    QWidget::showEvent(event);
    if (!clicks.isEmpty())
        accept(clicks);
    if (input == Keys) {
        activateWindow();
        if (qApp->platformName() == "xcb")
            QTimer::singleShot(settle, this, [this] {
                if (isVisible())
                    grabKeyboard();
            });
    }
}
void Surface::hideEvent(QHideEvent* event) {
    if (input == Keys)
        releaseKeyboard();
    QWidget::hideEvent(event);
}
} // namespace shutter
