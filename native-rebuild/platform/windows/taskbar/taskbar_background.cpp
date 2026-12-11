#include "platform/windows/taskbar/taskbar_background.h"
#include "platform/windows/taskbar/taskbar_visibility.h"
#include "platform/windows/widget_ui/windows_theme.h"
#include <dwmapi.h>
#include <algorithm>
#include <cstring>
#include <utility>

namespace lume::platform::windows {
namespace {
constexpr wchar_t BackgroundClass[] = L"LumeTaskbarBackground";
constexpr UINT PositionFlags = SWP_NOACTIVATE | SWP_NOOWNERZORDER;

HWND TrayWindow(const taskbar::Visibility& target) {
    return reinterpret_cast<HWND>(static_cast<std::uintptr_t>(target.window));
}

bool VisibleBounds(const taskbar::Visibility& target, RECT& bounds) {
    const HWND tray = TrayWindow(target);
    DWORD pid = 0, cloaked = 0;
    GetWindowThreadProcessId(tray, &pid);
    if (!target.visible || pid != target.process || !IsWindowVisible(tray) || IsIconic(tray) ||
        taskbar_visibility::LooksHidden(tray) ||
        (SUCCEEDED(DwmGetWindowAttribute(tray, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked)) return false;
    const auto monitor = MonitorFromWindow(tray, MONITOR_DEFAULTTONULL);
    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    RECT original{};
    if (!monitor || !GetMonitorInfoW(monitor, &monitorInfo) || !GetWindowRect(tray, &original) ||
        !IntersectRect(&bounds, &original, &monitorInfo.rcMonitor)) return false;
    // An auto-hidden taskbar leaves a narrow edge hit target on the monitor.
    const LONG width = original.right - original.left;
    const LONG height = original.bottom - original.top;
    const LONG depth = width >= height ? height : width;
    const LONG visibleDepth = width >= height ? bounds.bottom - bounds.top : bounds.right - bounds.left;
    return visibleDepth >= std::max(6L, depth / 2);
}

bool BelowTray(HWND tray, HWND background) {
    for (auto window = GetWindow(tray, GW_HWNDNEXT); window; window = GetWindow(window, GW_HWNDNEXT)) {
        if (window == background) return true;
        if (IsWindowVisible(window)) return false;
    }
    return false;
}

bool SetAcrylic(HWND window, COLORREF color, bool dark) {
    const BOOL darkMode = dark;
    DwmSetWindowAttribute(window, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkMode, sizeof(darkMode));
    struct Accent { DWORD state, flags, color, animation; };
    struct Attribute { int attribute; void* data; SIZE_T bytes; };
    using SetComposition = BOOL (WINAPI*)(HWND, Attribute*);
    const auto address = GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute");
    SetComposition setComposition = nullptr;
    static_assert(sizeof(setComposition) == sizeof(address));
    std::memcpy(&setComposition, &address, sizeof(setComposition));
    Accent acrylic{4, 2, 0x99000000u | color, 0};
    Attribute policy{19, &acrylic, sizeof(acrylic)};
    if (setComposition && setComposition(window, &policy)) return true;
    const MARGINS client{-1, -1, -1, -1};
    const auto backdrop = DWMSBT_TRANSIENTWINDOW;
    return SUCCEEDED(DwmExtendFrameIntoClientArea(window, &client)) &&
        SUCCEEDED(DwmSetWindowAttribute(window, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop)));
}
}

struct TaskbarBackground::Surface {
    Surface(taskbar::Visibility target, taskbar::BackgroundStyle style) : target(target), style(style) {}
    ~Surface() {
        if (window) DestroyWindow(window);
        if (brush) DeleteObject(brush);
    }

    bool Create() {
        const auto instance = GetModuleHandleW(nullptr);
        WNDCLASSW cls{};
        cls.lpfnWndProc = WindowProc;
        cls.hInstance = instance;
        cls.lpszClassName = BackgroundClass;
        if (!RegisterClassW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
        const bool topmost = (GetWindowLongPtrW(TrayWindow(target), GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
        DWORD flags = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT;
        if (style == taskbar::BackgroundStyle::Tinted) flags |= WS_EX_LAYERED;
        if (topmost) flags |= WS_EX_TOPMOST;
        window = CreateWindowExW(flags, BackgroundClass, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, this);
        if (!window) return false;
        const auto corners = DWMWCP_DONOTROUND;
        DwmSetWindowAttribute(window, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
        return style != taskbar::BackgroundStyle::Tinted || SetLayeredWindowAttributes(window, 0, 0x80, LWA_ALPHA);
    }

    bool SetTheme(const WindowsThemeColors& theme) {
        const auto rgb = theme.background;
        const auto color = RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255);
        if (color == lastColor) return true;
        if (style == taskbar::BackgroundStyle::Tinted) {
            const auto next = CreateSolidBrush(color);
            if (!next) return false;
            if (brush) DeleteObject(brush);
            brush = next;
            InvalidateRect(window, nullptr, FALSE);
        } else if (!SetAcrylic(window, color, theme.dark)) return false;
        lastColor = color;
        return true;
    }

    bool Position(const RECT& bounds) {
        const HWND tray = TrayWindow(target);
        const bool topmost = (GetWindowLongPtrW(tray, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
        const bool ownTopmost = (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
        if (topmost != ownTopmost && !SetWindowPos(window, topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                                                  PositionFlags | SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE)) return false;
        RECT current{};
        if (!GetWindowRect(window, &current) || !EqualRect(&current, &bounds) || !BelowTray(tray, window)) {
            if (!SetWindowPos(window, tray, bounds.left, bounds.top, bounds.right - bounds.left,
                              bounds.bottom - bounds.top, PositionFlags) || !BelowTray(tray, window)) return false;
        }
        return IsWindowVisible(window) || SetWindowPos(window, nullptr, 0, 0, 0, 0,
            PositionFlags | SWP_NOZORDER | SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    }

    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
        if (message == WM_NCCREATE) {
            const auto create = reinterpret_cast<const CREATESTRUCTW*>(l);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        if (message == WM_NCHITTEST) return HTTRANSPARENT;
        if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        if (message == WM_ERASEBKGND) return 1;
        if (message == WM_PAINT) {
            PAINTSTRUCT paint{};
            const auto dc = BeginPaint(hwnd, &paint);
            const auto self = reinterpret_cast<const Surface*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            if (dc && self && self->brush) FillRect(dc, &paint.rcPaint, self->brush);
            EndPaint(hwnd, &paint);
            return 0;
        }
        return DefWindowProcW(hwnd, message, w, l);
    }

    taskbar::Visibility target;
    taskbar::BackgroundStyle style;
    HWND window = nullptr;
    HBRUSH brush = nullptr;
    COLORREF lastColor = CLR_INVALID;
};

TaskbarBackground::TaskbarBackground() = default;
TaskbarBackground::~TaskbarBackground() = default;

bool TaskbarBackground::Update(const std::vector<taskbar::Visibility>& targets, taskbar::BackgroundStyle style) {
    if (style == taskbar::BackgroundStyle::Transparent) {
        Clear();
        return true;
    }
    if (!surfaces_.empty() && surfaces_.front()->style != style) Clear();

    struct DpiScope {
        DPI_AWARENESS_CONTEXT previous = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        ~DpiScope() { if (previous) SetThreadDpiAwarenessContext(previous); }
    } dpi;
    auto previous = std::move(surfaces_);
    surfaces_.clear();
    const auto theme = WindowsTheme();
    for (const auto& target : targets) {
        RECT bounds{};
        if (!VisibleBounds(target, bounds)) continue;
        const auto found = std::find_if(previous.begin(), previous.end(), [&](const auto& surface) {
            return surface && taskbar::SameTarget(surface->target, target);
        });
        auto surface = found != previous.end() ? std::move(*found) : std::make_unique<Surface>(target, style);
        if ((!surface->window && !surface->Create()) || !surface->SetTheme(theme) || !surface->Position(bounds)) {
            Clear();
            return false;
        }
        surfaces_.push_back(std::move(surface));
    }
    return true;
}

void TaskbarBackground::Clear() {
    surfaces_.clear();
}

}  // namespace lume::platform::windows
