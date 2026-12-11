#include "platform/windows/dock/dock_appbar.h"
#include <shellapi.h>
#include <algorithm>

namespace lume::platform::windows {
namespace {
constexpr wchar_t HostClassName[] = L"LumeDockAppBarHost";

LONG SpanForEdge(const RECT& bounds, dock::Edge edge) noexcept {
    return dock::Vertical(edge) ? (bounds.bottom - bounds.top) : (bounds.right - bounds.left);
}

LONG CrossSpanForEdge(const RECT& bounds, dock::Edge edge) noexcept {
    return dock::Vertical(edge) ? (bounds.right - bounds.left) : (bounds.bottom - bounds.top);
}

LONG ClampedThickness(const RECT& bounds, dock::Edge edge, LONG thickness) noexcept {
    const LONG cross = std::max<LONG>(1, CrossSpanForEdge(bounds, edge));
    const LONG maxThickness = std::max<LONG>(1, cross / 3);
    return std::clamp(thickness, 1L, maxThickness);
}

void TrimToThickness(RECT& rect, dock::Edge edge, LONG thickness) noexcept {
    switch (edge) {
    case dock::Edge::Top:
        rect.bottom = std::min(rect.bottom, rect.top + thickness);
        break;
    case dock::Edge::Left:
        rect.right = std::min(rect.right, rect.left + thickness);
        break;
    case dock::Edge::Right:
        rect.left = std::max(rect.left, rect.right - thickness);
        break;
    case dock::Edge::Bottom:
    default:
        rect.top = std::max(rect.top, rect.bottom - thickness);
        break;
    }
}
}  // namespace

DockAppBar::~DockAppBar() { Release(); }

void DockAppBar::Configure(HINSTANCE instance, std::function<void()> onPositionChanged,
                           std::function<void(bool)> onFullscreenChanged, bool simulate) {
    instance_ = instance;
    onPositionChanged_ = std::move(onPositionChanged);
    onFullscreenChanged_ = std::move(onFullscreenChanged);
    SetSimulate(simulate);
}

void DockAppBar::SetSimulate(bool simulate) {
    if (simulate_ == simulate) return;
    if (active_) Release();
    simulate_ = simulate;
}

UINT DockAppBar::ShellEdge(dock::Edge edge) noexcept {
    switch (edge) {
    case dock::Edge::Top: return ABE_TOP;
    case dock::Edge::Left: return ABE_LEFT;
    case dock::Edge::Right: return ABE_RIGHT;
    case dock::Edge::Bottom:
    default: return ABE_BOTTOM;
    }
}

RECT DockAppBar::ClampStrip(const RECT& monitorBounds, dock::Edge edge, LONG thickness) noexcept {
    if (IsRectEmpty(&monitorBounds)) return RECT{};
    RECT result = monitorBounds;
    TrimToThickness(result, edge, ClampedThickness(monitorBounds, edge, thickness));
    return result;
}

RECT DockAppBar::BackdropRect() const noexcept {
    if (!active_) return reserved_;
    // Some maximized windows leave a thin invisible frame inside the work area.
    // Extend the opaque backing into those pixels without resizing the AppBar.
    constexpr LONG overlap = 2;
    auto rect = reserved_;
    switch (edge_) {
    case dock::Edge::Top: rect.bottom = std::min(monitorBounds_.bottom, rect.bottom + overlap); break;
    case dock::Edge::Left: rect.right = std::min(monitorBounds_.right, rect.right + overlap); break;
    case dock::Edge::Right: rect.left = std::max(monitorBounds_.left, rect.left - overlap); break;
    default: rect.top = std::max(monitorBounds_.top, rect.top - overlap); break;
    }
    return rect;
}

bool DockAppBar::EnsureHostWindow() {
    if (hwnd_) return true;
    const HINSTANCE module = instance_ ? instance_ : GetModuleHandleW(nullptr);
    if (!taskbarCreatedMessage_) taskbarCreatedMessage_ = RegisterWindowMessageW(L"TaskbarCreated");
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.hInstance = module;
    wc.lpfnWndProc = HostProcedure;
    wc.lpszClassName = HostClassName;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    hwnd_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, HostClassName, L"Lume Dock AppBar",
                            WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, module, this);
    return hwnd_ != nullptr;
}

void DockAppBar::RegisterAppBar() {
    if (registered_ || !hwnd_) return;
    APPBARDATA abd{};
    abd.cbSize = sizeof(abd);
    abd.hWnd = hwnd_;
    abd.uCallbackMessage = CallbackMessage;
    registered_ = SHAppBarMessage(ABM_NEW, &abd) != FALSE;
}

bool DockAppBar::Apply(const RECT& monitorBounds, dock::Edge edge, LONG thickness) {
    if (IsRectEmpty(&monitorBounds) || SpanForEdge(monitorBounds, edge) <= 0) {
        Release();
        return false;
    }
    const LONG clamped = ClampedThickness(monitorBounds, edge, thickness);
    if (simulate_) {
        edge_ = edge;
        thickness_ = clamped;
        monitorBounds_ = monitorBounds;
        reserved_ = ClampStrip(monitorBounds, edge, clamped);
        active_ = !IsRectEmpty(&reserved_);
        return active_;
    }
    if (updating_) return active_;
    if (!EnsureHostWindow()) return false;

    updating_ = true;
    RegisterAppBar();
    if (!registered_) {
        active_ = false;
        reserved_ = {};
        updating_ = false;
        return false;
    }

    APPBARDATA abd{};
    abd.cbSize = sizeof(abd);
    abd.hWnd = hwnd_;
    abd.uEdge = ShellEdge(edge);
    abd.rc = monitorBounds;
    SHAppBarMessage(ABM_QUERYPOS, &abd);
    TrimToThickness(abd.rc, edge, clamped);

    if (active_ && edge_ == edge && EqualRect(&abd.rc, &reserved_) &&
        EqualRect(&monitorBounds_, &monitorBounds) && thickness_ == clamped) {
        updating_ = false;
        return true;
    }

    SHAppBarMessage(ABM_SETPOS, &abd);
    // Keep the hidden host window aligned with the reserved strip so Windows
    // Explorer associates the AppBar with the right monitor across DPI/layout shifts.
    SetWindowPos(hwnd_, nullptr, abd.rc.left, abd.rc.top,
                 std::max<LONG>(1, abd.rc.right - abd.rc.left),
                 std::max<LONG>(1, abd.rc.bottom - abd.rc.top),
                 SWP_NOACTIVATE | SWP_NOZORDER);

    edge_ = edge;
    thickness_ = clamped;
    monitorBounds_ = monitorBounds;
    reserved_ = abd.rc;
    active_ = !IsRectEmpty(&reserved_);
    updating_ = false;
    return active_;
}

void DockAppBar::Release() {
    const bool wasActive = active_;
    active_ = false;
    reserved_ = {};
    monitorBounds_ = {};
    thickness_ = 0;
    if (registered_ && hwnd_) {
        APPBARDATA abd{};
        abd.cbSize = sizeof(abd);
        abd.hWnd = hwnd_;
        SHAppBarMessage(ABM_REMOVE, &abd);
    }
    registered_ = false;
    if (hwnd_) {
        HWND old = hwnd_;
        hwnd_ = nullptr;
        DestroyWindow(old);
    }
    (void)wasActive;
}

LRESULT CALLBACK DockAppBar::HostProcedure(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
    auto* self = reinterpret_cast<DockAppBar*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        self = static_cast<DockAppBar*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(hwnd, message, w, l);
    if (message == WM_NCDESTROY) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        return DefWindowProcW(hwnd, message, w, l);
    }
    if (message == CallbackMessage) {
        switch (w) {
        case ABN_POSCHANGED:
            if (self->active_ && !self->updating_ && self->onPositionChanged_)
                self->onPositionChanged_();
            return 0;
        case ABN_FULLSCREENAPP:
            if (self->active_ && self->onFullscreenChanged_)
                self->onFullscreenChanged_(l != 0);
            return 0;
        default:
            break;
        }
    }
    if (self->taskbarCreatedMessage_ && message == self->taskbarCreatedMessage_) {
        self->registered_ = false;
        if (self->onPositionChanged_) self->onPositionChanged_();
        return 0;
    }
    return DefWindowProcW(hwnd, message, w, l);
}

}  // namespace lume::platform::windows
