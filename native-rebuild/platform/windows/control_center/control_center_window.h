#pragma once
#include "core/dock/dock_model.h"
#include <windows.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace lume::platform::windows {
namespace control_center { class PanelWorker; }
struct ControlCenterStatus {
    bool ready = false;
    bool wifiAvailable = false, wifiOn = false, ethernet = false;
    std::wstring wifiSsid;
    int wifiSignal = 0;
    bool bluetoothAvailable = false, bluetoothOn = false;
    bool hotspotAvailable = false, hotspotOn = false;
    bool airplaneAvailable = false, airplaneOn = false;
    bool audioAvailable = false, muted = false;
    int volume = 0;
    bool brightnessAvailable = false;
    int brightness = 0;
    std::uint32_t accent = 0x0067c0;
};
// Lume's own control center, opened from the Dock's right end so Wi-Fi,
// Bluetooth, hotspot, airplane mode, volume, output, brightness and the
// notification icons stay reachable while the taskbar is hidden. Native
// Direct2D/DirectWrite UI; system calls run on a worker thread.
class ControlCenterWindow final {
  public:
    // The panel follows the Dock's material: Lume liquid or frosted glass,
    // or an opaque dark panel for "none".
    enum class Material { Liquid, Frosted, None };
    enum class Section { Full, Wifi, Bluetooth, Volume, Brightness };
    ControlCenterWindow();
    explicit ControlCenterWindow(std::shared_ptr<control_center::PanelWorker> worker, std::function<bool(HWND,const wchar_t*)> openSettings = {});
    ~ControlCenterWindow();
    ControlCenterWindow(const ControlCenterWindow &) = delete;
    ControlCenterWindow &operator=(const ControlCenterWindow &) = delete;
    // anchor: the control center icon on screen. Opens above it, or closes
    // when already open. A click that just closed the panel does not reopen it.
    bool Toggle(HINSTANCE instance, HWND owner, RECT anchor, Material material = Material::Liquid,
                dock::Edge edge = dock::Edge::Bottom);
    bool ToggleSection(Section section, HINSTANCE instance, HWND owner, RECT anchor,
                       Material material = Material::Liquid, dock::Edge edge = dock::Edge::Bottom);
    void SetStatusObserver(std::function<void(const ControlCenterStatus&)> observer);
    ControlCenterStatus Status() const;
    void RefreshStatus(HINSTANCE instance, HWND owner, Material material = Material::Liquid);
    void ToggleHotspot(HINSTANCE instance, HWND owner, Material material = Material::Liquid);
    void ToggleAirplane(HINSTANCE instance, HWND owner, Material material = Material::Liquid);
    void OpenTrayOverflow(HINSTANCE instance, HWND owner, RECT anchor, Material material = Material::Liquid);
    void OpenSystemSettings(HWND owner);
    // Read one system snapshot asynchronously into a hidden lightweight HWND.
    // No browser/canvas/material is created and no hidden polling is retained.
    bool Prewarm(HINSTANCE instance, HWND owner, Material material = Material::Liquid);
    void Close();
    bool IsOpen() const noexcept;
    HWND Handle() const noexcept;
    static void SetEnglish(bool english);
  private:
    bool Create(HINSTANCE instance, HWND owner, RECT anchor, Material material, bool show,
                dock::Edge edge = dock::Edge::Bottom, Section section = Section::Full);
    struct Impl;
    std::shared_ptr<Impl> impl_;
    std::shared_ptr<control_center::PanelWorker> worker_;
    std::function<bool(HWND,const wchar_t*)> openSettings_;
    std::function<void(const ControlCenterStatus&)> statusObserver_;
    ControlCenterStatus cachedStatus_;
};
}  // namespace lume::platform::windows
