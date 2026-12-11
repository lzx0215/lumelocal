#pragma once
#include "core/dock/dock_model.h"
#include <windows.h>
#include <functional>

namespace lume::platform::windows {

// Reserves a screen-edge strip via Windows SHAppBarMessage so ordinary maximized
// windows avoid overlapping the fixed Dock while leaving true fullscreen apps
// free to cover it. Supports a simulation mode for isolated tests.
class DockAppBar final {
public:
    static constexpr UINT CallbackMessage = WM_APP + 0x7c8;

    DockAppBar() = default;
    DockAppBar(const DockAppBar&) = delete;
    DockAppBar& operator=(const DockAppBar&) = delete;
    ~DockAppBar();

    void Configure(HINSTANCE instance, std::function<void()> onPositionChanged,
                   std::function<void(bool fullscreen)> onFullscreenChanged, bool simulate = false);
    void SetSimulate(bool simulate);

    bool Apply(const RECT& monitorBounds, dock::Edge edge, LONG thickness);
    void Release();

    bool Active() const noexcept { return active_; }
    bool Updating() const noexcept { return updating_; }
    RECT ReservedRect() const noexcept { return reserved_; }
    RECT BackdropRect() const noexcept;

    static UINT ShellEdge(dock::Edge edge) noexcept;
    static RECT ClampStrip(const RECT& monitorBounds, dock::Edge edge, LONG thickness) noexcept;

private:
    bool EnsureHostWindow();
    void RegisterAppBar();
    static LRESULT CALLBACK HostProcedure(HWND hwnd, UINT message, WPARAM w, LPARAM l);

    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    UINT taskbarCreatedMessage_ = 0;
    std::function<void()> onPositionChanged_;
    std::function<void(bool)> onFullscreenChanged_;
    bool simulate_ = false;
    bool registered_ = false;
    bool active_ = false;
    bool updating_ = false;
    dock::Edge edge_ = dock::Edge::Bottom;
    LONG thickness_ = 0;
    RECT monitorBounds_{};
    RECT reserved_{};
};

}  // namespace lume::platform::windows
