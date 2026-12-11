// Dock and launchpad windows with stand-in data: layout, hit testing, desktop
// level, magnification, drag reordering, paging, search filtering, open/close
// animation and ports. No program is started.
#include "platform/windows/dock/dock_window.h"
#include "platform/windows/dock/dock_appbar.h"
#include "platform/windows/dock/launchpad_window.h"
#include "platform/windows/widget_ui/desktop_level.h"
#include "platform/windows/dock/dock_sources.h"
#include "platform/windows/dock/dock_slots.h"
#include "platform/windows/dock/dock_animation_targets.h"
#include "platform/windows/organizer/organizer_drop_target.h"
#include "platform/windows/organizer/organizer_text.h"
#include "platform/windows/organizer/shell_drag.h"
#include "platform/windows/lume_window_ids.h"
#include <algorithm>
#include <objbase.h>
#include <windowsx.h>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <tuple>

using namespace lume::platform::windows;
using lume::dock::Item;
using lume::dock::Kind;
namespace {
int failures = 0;
HWND FixtureWindow(const wchar_t* className) {
    struct Search { const wchar_t* name; HWND found; } search{className, nullptr};
    EnumThreadWindows(GetCurrentThreadId(), [](HWND window, LPARAM parameter) -> BOOL {
        auto& search = *reinterpret_cast<Search*>(parameter);
        wchar_t name[128]{};
        GetClassNameW(window, name, 128);
        if (wcscmp(name, search.name) != 0) return TRUE;
        search.found = window;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.found;
}
void Check(bool ok, const char* text) { if (!ok) { std::cerr << "FAIL: " << text << '\n'; ++failures; } }
void Pump(DWORD milliseconds = 0) {
    const auto end = GetTickCount64() + milliseconds;
    do {
        MSG m{};
        // Synthetic pointer input: drop the leave notice the real cursor triggers.
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            if (m.message == WM_MOUSELEAVE) continue;
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        if (milliseconds) Sleep(5);
    } while (GetTickCount64() < end);
}
float Scale(HWND window) { return static_cast<float>(GetDpiForWindow(window)) / 96; }
LPARAM At(HWND window, float x, float y) {
    const float scale = Scale(window);
    return MAKELPARAM(static_cast<int>(std::lround(x * scale)), static_cast<int>(std::lround(y * scale)));
}
// A point in the Dock's icon layer, from coordinates relative to the bar at rest.
// While hovering, the point under the pointer stays on the same icon.
RECT restBar{};
LPARAM DockAt(const DockWindow& dock, float x, float y) {
    RECT layer{};
    GetWindowRect(dock.Handle(), &layer);
    const RECT& bar = restBar;
    const float scale = Scale(dock.Handle());
    return MAKELPARAM(static_cast<int>(std::lround(bar.left - layer.left + x * scale)),
                      static_cast<int>(std::lround(bar.top - layer.top + y * scale)));
}
LPARAM IconAt(const DockWindow& dock, std::size_t index, int dx = 0) {
    RECT icon = dock.IconBounds(index), layer{};
    GetWindowRect(dock.Handle(), &layer);
    return MAKELPARAM((icon.left + icon.right) / 2 - layer.left + dx, (icon.top + icon.bottom) / 2 - layer.top);
}
// Drags items[index] horizontally by `pixels` in small steps.
void DragBy(const DockWindow& dock, std::size_t index, int pixels) {
    SendMessageW(dock.Handle(), WM_MOUSEMOVE, 0, IconAt(dock, index));
    Pump(400);
    const LPARAM start = IconAt(dock, index);
    SendMessageW(dock.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, start);
    const int step = pixels > 0 ? 8 : -8;
    for (int moved = 0; std::abs(moved) < std::abs(pixels); moved += step) {
        SendMessageW(dock.Handle(), WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(GET_X_LPARAM(start) + moved, GET_Y_LPARAM(start)));
        Pump(16);
    }
    SendMessageW(dock.Handle(), WM_LBUTTONUP, 0, MAKELPARAM(GET_X_LPARAM(start) + pixels, GET_Y_LPARAM(start)));
}
LPARAM BeginDragBy(const DockWindow& dock, std::size_t index, int pixels) {
    SendMessageW(dock.Handle(), WM_MOUSEMOVE, 0, IconAt(dock, index));
    Pump(400);
    const LPARAM start = IconAt(dock, index);
    SendMessageW(dock.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, start);
    const int step = pixels > 0 ? 8 : -8;
    for (int moved = 0; std::abs(moved) < std::abs(pixels); moved += step) {
        SendMessageW(dock.Handle(), WM_MOUSEMOVE, MK_LBUTTON,
                     MAKELPARAM(GET_X_LPARAM(start) + moved, GET_Y_LPARAM(start)));
        Pump(16);
    }
    SendMessageW(dock.Handle(), WM_MOUSEMOVE, MK_LBUTTON,
                 MAKELPARAM(GET_X_LPARAM(start) + pixels, GET_Y_LPARAM(start)));
    Pump(120);
    return MAKELPARAM(GET_X_LPARAM(start) + pixels, GET_Y_LPARAM(start));
}
int OrganizerDragScenario() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    Check(SUCCEEDED(OleInitialize(nullptr)), "initialize organizer drag fixture OLE");
    unsigned pins = 0, opensWithFiles = 0;
    std::vector<std::string> imported;
    DockWindowPorts ports;
    ports.drop = [&](const std::vector<std::string>& paths, std::size_t) {
        imported = paths; ++pins; return true;
    };
    ports.acceptsDrop = [](const Item&) { return false; };
    ports.dropOnto = [&](const std::vector<std::string>&, const Item&) {
        ++opensWithFiles; return true;
    };
    ports.publishSlots = false;
    DockWindow dock(GetModuleHandleW(nullptr), std::move(ports));
    DockAppearance look; look.transparent = true;
    Check(dock.Show({{Kind::Pinned, "C:\\LumeDragFixture\\existing.exe", "Existing"}}, look),
          "create isolated production Dock for organizer dragging");
    Pump(300);
    const auto icon = dock.IconBounds(0);
    const POINT point{(icon.left + icon.right) / 2, (icon.top + icon.bottom) / 2};
    SetWindowPos(dock.Handle(), HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    Pump();
    Check(GetAncestor(WindowFromPoint(point), GA_ROOT) == dock.Handle(),
          "drag probe point is over this fixture's actual icon HWND");
    Check(GetPropW(dock.Handle(), lume::window_ids::FileDropProp) != nullptr,
          "registered Dock advertises file drops to the organizer");
    Check(OverProgram(point), "organizer recognizes the Dock as a real external drop target");
    Check(!OverDesktop(point) && !OverOrganizer(point),
          "Dock drop is neither a desktop release nor a logical organizer move");
    const std::vector<std::string> source{"C:\\LumeDragFixture\\new.exe"};
    Check(dock.DropPathsAt(source, point) && pins == 1 && imported == source && opensWithFiles == 0,
          "dropping over an ordinary program pins the source instead of opening it as a file");
    WNDCLASSW type{}; type.hInstance = GetModuleHandleW(nullptr);
    type.lpfnWndProc = DefWindowProcW; type.lpszClassName = L"LumeOrganizerDragOrdinaryFixture";
    Check(RegisterClassW(&type) != 0, "register ordinary fixture window");
    HWND ordinary = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        type.lpszClassName, L"", WS_POPUP | WS_VISIBLE, 80, 80, 80, 80,
        nullptr, nullptr, type.hInstance, nullptr);
    Check(ordinary != nullptr, "create ordinary fixture window");
    Pump();
    Check(!OverProgram({120, 120}) && !OverOrganizer({120, 120}),
          "ordinary same-process surfaces remain excluded from organizer file drops");
    DestroyWindow(ordinary);
    dock.Stop();
    OleUninitialize();
    if (failures) return 1;
    std::cout << "organizer to Dock target and ordinary-icon pin route passed\n";
    return 0;
}
int RunOnPrivateDesktop(std::wstring_view scenario) {
    const auto name = L"LumeDockWindowTest-" + std::to_wstring(GetCurrentProcessId());
    HDESK desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    Check(desktop != nullptr, "create a private Dock test desktop");
    if (!desktop) return 1;
    wchar_t executable[32768]{};
    Check(GetModuleFileNameW(nullptr, executable, 32768) != 0, "find Dock fixture executable");
    std::wstring command = std::wstring(L"\"") + executable + L"\" " + std::wstring(scenario);
    std::wstring location = std::wstring(L"WinSta0\\") + name;
    STARTUPINFOW startup{}; startup.cb = sizeof(startup); startup.lpDesktop = location.data();
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION child{};
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    const bool bounded = job && SetInformationJobObject(job, JobObjectExtendedLimitInformation,
                                                       &limits, sizeof(limits));
    Check(bounded, "bound the private Dock fixture process");
    const bool started = bounded && CreateProcessW(executable, command.data(), nullptr, nullptr, TRUE,
        CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, nullptr, &startup, &child);
    Check(started, "start the fixture on its private desktop");
    DWORD code = 1;
    if (started) {
        const bool assigned = AssignProcessToJobObject(job, child.hProcess) != FALSE;
        Check(assigned, "assign the private Dock fixture lifetime");
        if (assigned) {
            ResumeThread(child.hThread);
            const bool finished = WaitForSingleObject(child.hProcess, 15000) == WAIT_OBJECT_0;
            Check(finished, "private Dock fixture completes in time");
            if (finished) GetExitCodeProcess(child.hProcess, &code);
        }
        CloseHandle(child.hThread); CloseHandle(child.hProcess);
    }
    if (job) CloseHandle(job);
    CloseDesktop(desktop);
    return failures ? 1 : static_cast<int>(code);
}

void CheckCrowdedIconSpacing() {
    std::size_t activated = DockWindow::None;
    DockWindowPorts ports;
    ports.simulateAppBar = true;
    ports.activate = [&](std::size_t index) { activated = index; };
    DockWindow dock(GetModuleHandleW(nullptr), std::move(ports));
    std::vector<Item> items{{Kind::Launchpad, {}, "Launchpad", false}};
    for (std::size_t i = 0; i < 11; ++i)
        items.push_back({Kind::Pinned, "C:\\Apps\\app" + std::to_string(i) + ".exe", "App", false, i});
    items.push_back({Kind::SystemTray, std::string(lume::dock::ControlWifi), "Wi-Fi", false});
    items.push_back({Kind::SystemTray, std::string(lume::dock::ControlDesktop), "Desktop", false});

    const RECT narrowMonitor{0, 0, 1280, 800};
    DockAppearance look;
    look.fixed = true;
    look.transparent = true;
    look.iconScale = 60;
    look.monitor = DisplayMonitor{L"Test monitor", narrowMonitor, narrowMonitor, true};
    for (const auto edge : {lume::dock::Edge::Bottom, lume::dock::Edge::Left}) {
        look.edge = edge;
        look.iconScale = 60;
        look.controlIconScale = 65;
        look.controlIconSpacing = 10;
        const bool vertical = lume::dock::Vertical(edge);
        const auto gapBetween = [vertical](const RECT& first, const RECT& second) {
            return vertical ? second.top - first.bottom : second.left - first.right;
        };
        const auto appGap = [&] { return gapBetween(dock.IconBounds(items.size() - 4), dock.IconBounds(items.size() - 3)); };
        look.iconSpacing = lume::dock::MinIconSpacing;
        Check(dock.Show(items, look), "crowded fixed Dock fits at minimum icon spacing");
        SendMessageW(dock.Handle(), WM_MOUSELEAVE, 0, 0);
        Pump(400);
        const auto firstControl = dock.IconBounds(items.size() - 2);
        const auto lastControl = dock.IconBounds(items.size() - 1);
        const LONG compactAppGap = appGap();

        look.iconSpacing = lume::dock::MaxIconSpacing;
        Check(dock.Show(items, look), "crowded fixed Dock fits at maximum icon spacing");
        SendMessageW(dock.Handle(), WM_MOUSELEAVE, 0, 0);
        Pump(400);
        const auto spacedFirstControl = dock.IconBounds(items.size() - 2);
        const auto spacedLastControl = dock.IconBounds(items.size() - 1);
        Check(EqualRect(&firstControl, &spacedFirstControl) && EqualRect(&lastControl, &spacedLastControl),
              "system controls keep their spacing, size, and edge position on either axis");
        Check(appGap() >= compactAppGap && (vertical || appGap() > compactAppGap),
              "more spacing spreads apps out when the work area has room");
        Check(gapBetween(dock.IconBounds(items.size() - 3), spacedFirstControl) > 0,
              "the system controls stay clear of the apps on either axis");

        POINT click{vertical ? (firstControl.left + firstControl.right) / 2 : firstControl.left + 1,
                    vertical ? firstControl.top + 1 : (firstControl.top + firstControl.bottom) / 2};
        ScreenToClient(dock.Handle(), &click);
        activated = DockWindow::None;
        SendMessageW(dock.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(click.x, click.y));
        SendMessageW(dock.Handle(), WM_LBUTTONUP, 0, MAKELPARAM(click.x, click.y));
        Check(activated == items.size() - 2, "the system control remains clickable next to the apps");

        const auto length = [vertical](const RECT& r) { return vertical ? r.bottom - r.top : r.right - r.left; };
        const auto end = [vertical](const RECT& r) { return vertical ? r.bottom : r.right; };
        const auto settle = [&] {
            SendMessageW(dock.Handle(), WM_MOUSELEAVE, 0, 0);
            Pump(450);
        };
        look.iconSpacing = lume::dock::MinIconSpacing;
        Check(dock.Show(items, look), "restore compact app gaps for the control adjustments");
        settle();
        const LONG appSize = length(dock.IconBounds(items.size() - 3));

        look.controlIconSpacing = 35;
        Check(dock.Show(items, look), "change the control spacing independently");
        settle();
        const auto fartherFirst = dock.IconBounds(items.size() - 2), fartherLast = dock.IconBounds(items.size() - 1);
        Check(gapBetween(fartherFirst, fartherLast) > gapBetween(firstControl, lastControl) &&
              length(fartherLast) == length(lastControl) && std::abs(end(fartherLast) - end(lastControl)) <= 1 &&
              std::abs(length(dock.IconBounds(items.size() - 3)) - appSize) <= 1,
              "control spacing changes only the control gap and keeps the outer edge anchored");

        look.controlIconScale = 105;
        Check(dock.Show(items, look), "change the control size independently");
        settle();
        const auto largerLast = dock.IconBounds(items.size() - 1);
        Check(length(largerLast) > length(fartherLast) && std::abs(end(largerLast) - end(fartherLast)) <= 1 &&
              std::abs(length(dock.IconBounds(items.size() - 3)) - appSize) <= 1,
              "control resizing keeps the app size and the control edge fixed");

        look.iconScale = 75;
        Check(dock.Show(items, look), "change app size with the new control settings");
        settle();
        const auto controlAfterAppZoom = dock.IconBounds(items.size() - 1);
        Check(std::abs(length(controlAfterAppZoom) - length(largerLast)) <= 1 &&
              std::abs(end(controlAfterAppZoom) - end(largerLast)) <= 1,
              "changing app zoom leaves the resized controls at the same size and end position");
    }

    items.resize(6);
    for (const auto control : {lume::dock::ControlWifi, lume::dock::ControlBluetooth, lume::dock::ControlHotspot,
                               lume::dock::ControlAirplane, lume::dock::ControlVolume, lume::dock::ControlBrightness,
                               lume::dock::ControlTray, lume::dock::ControlSettings, lume::dock::ControlDesktop})
        items.push_back({Kind::SystemTray, std::string(control), "Control", false});
    look.iconScale = lume::dock::MaxIconScale;
    look.iconSpacing = lume::dock::MaxIconSpacing;
    look.controlIconScale = 100;
    look.controlIconSpacing = 10;
    Check(dock.Show(items, look), "crowded vertical Dock shows all nine controls");
    SendMessageW(dock.Handle(), WM_MOUSELEAVE, 0, 0);
    Pump(450);
    SendMessageW(dock.Handle(), WM_MOUSEMOVE, 0, IconAt(dock, 3));
    Pump(450);
    Check(dock.ScaleOf(3) > 1.4f && dock.IconBounds(5).bottom <= dock.IconBounds(6).top,
          "magnified apps stay clear of the nine system controls on a short edge");
}
void CheckFixedHoverResize() {
    DockWindowPorts ports;
    ports.simulateAppBar = true;
    ports.publishSlots = false;
    DockWindow dock(GetModuleHandleW(nullptr), std::move(ports));
    const std::vector<Item> items{{Kind::Pinned, "C:\\Apps\\app.exe", "App", true}};
    const RECT monitor{0, 0, 1920, 1080};
    DockAppearance look;
    look.fixed = true;
    look.monitor = DisplayMonitor{L"Test monitor", monitor, monitor, true};
    for (const auto edge : {lume::dock::Edge::Bottom, lume::dock::Edge::Top,
                           lume::dock::Edge::Left, lume::dock::Edge::Right}) {
        look.edge = edge;
        look.iconScale = 60;
        Check(dock.Show(items, look), "fixed Dock starts with smaller icons");
        SendMessageW(dock.Handle(), WM_MOUSELEAVE, 0, 0);
        Pump(350);
        const RECT smaller = dock.IconBounds(0);

        look.iconScale = 115;
        Check(dock.Show(items, look), "fixed Dock applies a larger icon size");
        SendMessageW(dock.Handle(), WM_MOUSELEAVE, 0, 0);
        Pump(350);
        const RECT resting = dock.IconBounds(0);
        Check(resting.right - resting.left > smaller.right - smaller.left,
              "changing the icon size enlarges the actual fixed Dock icon");

        SendMessageW(dock.Handle(), WM_MOUSEMOVE, 0, IconAt(dock, 0));
        Pump(450);
        const RECT hovered = dock.IconBounds(0), strip = dock.ReservedBounds();
        Check(dock.ScaleOf(0) > 1.4f, "fixed Dock keeps the full hover magnification after resizing");
        Check(hovered.left >= strip.left && hovered.top >= strip.top &&
              hovered.right <= strip.right && hovered.bottom <= strip.bottom,
              "the entire magnified icon remains inside the fixed Dock reservation on every edge");
        RECT expectedBackdrop = strip;
        switch (edge) {
        case lume::dock::Edge::Top: expectedBackdrop.bottom += 2; break;
        case lume::dock::Edge::Left: expectedBackdrop.right += 2; break;
        case lume::dock::Edge::Right: expectedBackdrop.left -= 2; break;
        default: expectedBackdrop.top -= 2; break;
        }
        const RECT backdrop = dock.ScreenBounds();
        Check(EqualRect(&backdrop, &expectedBackdrop) &&
              (GetWindowLongPtrW(dock.BarHandle(), GWL_EXSTYLE) & WS_EX_TRANSPARENT),
              "only the click-through backdrop extends two pixels toward the work area");
        SendMessageW(dock.Handle(), WM_MOUSELEAVE, 0, 0);
    }
    look.transparent = true;
    Check(dock.Show(items, look), "fixed Dock supports a transparent backdrop");
    const RECT transparentBackdrop = dock.ScreenBounds(), reserved = dock.ReservedBounds();
    Check(EqualRect(&transparentBackdrop, &reserved), "transparent backdrop needs no additional pixels");
}

void CheckFixedContextHit() {
    std::size_t receivedItem = DockWindow::None;
    POINT receivedPoint{};
    unsigned receivedClicks = 0;
    DockWindowPorts ports;
    ports.simulateAppBar = true;
    ports.publishSlots = false;
    ports.context = [&](std::size_t index, POINT screen) {
        receivedItem = index;
        receivedPoint = screen;
        ++receivedClicks;
    };
    DockWindow dock(GetModuleHandleW(nullptr), std::move(ports));
    const std::vector<Item> items{{Kind::Pinned, "C:\\Apps\\a.exe", "A", true},
                                  {Kind::Pinned, "C:\\Apps\\b.exe", "B", true}};
    const RECT monitor{64, 64, 1024, 704};
    DockAppearance look;
    look.fixed = true;
    look.iconSpacing = lume::dock::MaxIconSpacing;
    look.monitor = DisplayMonitor{L"Test monitor", monitor, monitor, true};

    const auto click = [&](POINT screen, std::size_t expected) {
        // Ask Windows which HWND receives the actual screen point before
        // dispatching a test message there. Sending directly to the icon HWND
        // would miss broken layered-window hit coverage.
        const HWND target = WindowFromPoint(screen);
        Check(target == dock.Handle(), "the reserved strip routes right clicks to the icon layer");
        if (target != dock.Handle()) return;
        POINT client = screen;
        ScreenToClient(target, &client);
        const auto clicks = receivedClicks;
        SendMessageW(target, WM_RBUTTONUP, 0, MAKELPARAM(client.x, client.y));
        Check(receivedClicks == clicks + 1 && receivedItem == expected &&
              receivedPoint.x == screen.x && receivedPoint.y == screen.y,
              "the context action receives the expected item and physical screen point");
    };

    for (bool transparent : {false, true}) {
        look.transparent = transparent;
        for (const auto edge : {lume::dock::Edge::Bottom, lume::dock::Edge::Top,
                               lume::dock::Edge::Left, lume::dock::Edge::Right}) {
            look.edge = edge;
            Check(dock.Show(items, look), "show fixed Dock for the context hit fixture");
            SendMessageW(dock.Handle(), WM_MOUSELEAVE, 0, 0);
            Pump(180);
            const auto strip = dock.ReservedBounds();
            const auto icon = dock.IconBounds(0);
            const auto next = dock.IconBounds(1);
            const bool vertical = lume::dock::Vertical(edge);
            const auto point = [vertical](LONG along, LONG cross) {
                return vertical ? POINT{cross, along} : POINT{along, cross};
            };
            const LONG begin = vertical ? strip.top : strip.left;
            const LONG end = vertical ? strip.bottom : strip.right;
            const LONG cross = vertical ? (icon.left + icon.right) / 2 : (icon.top + icon.bottom) / 2;
            const LONG afterIcon = vertical ? icon.bottom : icon.right;
            const LONG beforeNext = vertical ? next.top : next.left;
            Check(afterIcon + 1 < beforeNext, "the test has a physical gap between icons");
            click(point(begin, cross), DockWindow::None);
            click(point(end - 1, cross), DockWindow::None);
            click(point(afterIcon + 1, cross), DockWindow::None);
            click({(icon.left + icon.right) / 2, (icon.top + icon.bottom) / 2}, 0);

            // The first work-area pixel is outside the AppBar reservation,
            // even when the opaque backing covers it to close a visual seam.
            const LONG outside = edge == lume::dock::Edge::Bottom ? strip.top - 1 :
                                 edge == lume::dock::Edge::Right ? strip.left - 1 :
                                 vertical ? strip.right : strip.bottom;
            const HWND target = WindowFromPoint(point(begin + 1, outside));
            Check(target != dock.Handle() && target != dock.BarHandle(), "the backdrop overlap stays click-through");
        }
    }
}
}  // namespace
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--organizer-drag-only") return RunOnPrivateDesktop(L"--organizer-drag-scenario");
    if (argc == 2 && std::string_view(argv[1]) == "--organizer-drag-scenario") return OrganizerDragScenario();
    if (argc == 2 && std::string_view(argv[1]) == "--fixed-context-hit-only") return RunOnPrivateDesktop(L"--fixed-context-hit-scenario");
    const bool hoverOnly = argc == 2 && std::string_view(argv[1]) == "--hover-only";
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (argc == 2 && std::string_view(argv[1]) == "--fixed-context-hit-scenario") {
        CheckFixedContextHit();
        CoUninitialize();
        return failures ? 1 : 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--fixed-hover-resize-only") {
        CheckFixedHoverResize();
        CoUninitialize();
        return failures ? 1 : 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--icon-spacing-only") {
        CheckCrowdedIconSpacing();
        CoUninitialize();
        return failures ? 1 : 0;
    }
    {   // The Recycle Bin shortcut accepts dropped files; other shortcuts do not.
        using namespace lume::platform::windows;
        const auto bin=ShellLocationShortcut(L"::{645FF040-5081-101B-9F08-00AA002F954E}");
        const auto pc=ShellLocationShortcut(L"::{20D04FE0-3AEA-1069-A2D8-08002B30309D}");
        Check(bin&&pc&&dock_sources::IsRecycleBin(*bin)&&!dock_sources::IsRecycleBin(*pc)&&!dock_sources::IsRecycleBin("C:\\Windows\\notepad.exe"),"recycle bin shortcut recognised");
        Check(!dock_sources::Recycle(nullptr,{*bin}),"the recycle bin never recycles itself");
    }
    const std::vector<Item> items{{Kind::Launchpad, {}, "Launchpad", false}, {Kind::Lume, {}, "Lume", true, 0},
                                  {Kind::Pinned, "C:\\Apps\\a.exe", "A", true, 0}, {Kind::Pinned, "C:\\Apps\\b.exe", "B", false, 1},
                                  {Kind::Pinned, "C:\\Apps\\c.exe", "C", false, 2}, {Kind::Separator, {}, {}, false},
                                  {Kind::Running, "C:\\Apps\\d.exe", "D", true}};
    // Pure layout.
    Check(std::abs(DockWindow::Width(items) - (2 * DockWindow::Padding + 6 * DockWindow::IconSize + 1 + 6 * DockWindow::Gap)) < .01f,
          "width covers icons, separator and gaps");
    const auto third = DockWindow::Slot(items, 2);
    Check(DockWindow::Hit(items, third.x + 5, 30) == 2, "icon hit");
    Check(DockWindow::Hit(items, DockWindow::Slot(items, 5).x, 30) != 5, "separator is not clickable");
    Check(DockWindow::Hit(items, 2, 30) == DockWindow::None, "padding is background");
    Check(std::abs(DockWindow::Magnification(0) - DockWindow::MaxScale) < .001f &&
          DockWindow::Magnification(DockWindow::IconSize + DockWindow::Gap) > 1.25f &&
          DockWindow::Magnification(2 * (DockWindow::IconSize + DockWindow::Gap)) > 1.05f &&
          DockWindow::Magnification(3 * (DockWindow::IconSize + DockWindow::Gap)) == 1.f,
          "magnification reaches two neighbours on each side and none beyond");
    const auto lastPinned = DockWindow::Slot(items, 4);
    Check(DockWindow::DropSlot(items, third.x) == 0 && DockWindow::DropSlot(items, lastPinned.x + lastPinned.width) == 3 &&
          DockWindow::DropSlot(items, lastPinned.x + lastPinned.width, 2) == 2 && DockWindow::DropSlot(items, 0) == 0,
          "drop slot counts the other pinned items left of the point");

    std::size_t activated = DockWindow::None, context = 99;
    std::tuple<std::size_t, std::size_t, std::size_t> moved{99, 99, 99};
    unsigned iconReads=0;
    DockWindow dock(GetModuleHandleW(nullptr), {[&](const Item&)->std::shared_ptr<const WidgetBitmap>{++iconReads;return {};}, [&](std::size_t i) { activated = i; },
                                                [&](std::size_t i, POINT) { context = i; },
                                                [&](std::size_t index, std::size_t pinnedSlot, std::size_t lumePosition) {
                                                    moved = {index, pinnedSlot, lumePosition};
                                                }, {}});
    Check(dock.Show(items, false), "dock shows");
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &monitor);
    const RECT bounds = dock.ScreenBounds();
    restBar = bounds;
    const int margin = MulDiv(static_cast<int>(DockWindow::BottomMargin), static_cast<int>(GetDpiForWindow(dock.Handle())), 96);
    Check(std::abs(bounds.bottom - (monitor.rcWork.bottom - margin)) <= 1, "bar sits just above the work area bottom");
    Check(std::abs((bounds.left + bounds.right) / 2 - (monitor.rcWork.left + monitor.rcWork.right) / 2) <= 1, "bar is centred");
    Check(!(GetWindowLongPtrW(dock.Handle(), GWL_EXSTYLE) & WS_EX_TOPMOST), "dock is not topmost");
    Check(desktop_level::IsDesktopWidget(dock.Handle()) && desktop_level::IsDesktopWidget(dock.BarHandle()),
          "both dock layers join the desktop widget layer");
    // This test runs on the live desktop, where a maximized window hides the Dock.
    const auto pairOrdered = [&] {
        if (!IsWindowVisible(dock.Handle())) return !IsWindowVisible(dock.BarHandle());
        HWND below = GetWindow(dock.Handle(), GW_HWNDNEXT);
        while (below && !IsWindowVisible(below)) below = GetWindow(below, GW_HWNDNEXT);
        return below == dock.BarHandle();
    };
    Check(pairOrdered(), "icon layer sits directly above the glass bar");
    // Explorer can temporarily hide a layered window during a desktop-host
    // restart. A desktop-level restack must recover both Dock layers without
    // requiring DockSession or the process to be restarted.
    const bool covered = !IsWindowVisible(dock.Handle());  // by a maximized window
    ShowWindow(dock.Handle(), SW_HIDE);
    ShowWindow(dock.BarHandle(), SW_HIDE);
    Check(covered || !dock.LayersVisible(), "hidden native Dock layers are detectable");
    SendMessageW(dock.Handle(), desktop_level::Message(), 0, 0);
    Check(dock.LayersVisible(), "desktop restack re-shows hidden Dock layers");
    Check(pairOrdered(), "restack keeps the glass immediately below icons");
    WINDOWPOS implicit{};
    implicit.hwnd = dock.BarHandle();
    SendMessageW(dock.BarHandle(), WM_WINDOWPOSCHANGING, 0, reinterpret_cast<LPARAM>(&implicit));
    Check((implicit.flags & SWP_NOZORDER) != 0, "glass bar rejects implicit z-order changes");
    // Hover magnifies the icon under the pointer more than its neighbours.
    SendMessageW(dock.Handle(), WM_MOUSEMOVE, 0, DockAt(dock, third.x + third.width / 2, 40));
    Pump(500);
    Check(dock.ScaleOf(2) > 1.3f && dock.ScaleOf(2) > dock.ScaleOf(3) && dock.ScaleOf(3) > dock.ScaleOf(5) - .01f,
          "hover magnifies the pointed icon most");
    Pump(400);
    Check(!dock.Animating(), "stationary hover stops repainting after magnification settles");
    Check(dock.Show(items, true), "switching to frosted glass keeps the hovered Dock visible");
    Pump(450);
    Check(dock.LayersVisible() && dock.ScaleOf(2) > 1.3f && !dock.Animating(),
          "frosted glass keeps hover magnification stable without a repaint loop");
    Check(dock.Show(items, false), "switching back to liquid glass keeps the hovered Dock visible");
    Pump(450);
    Check(dock.LayersVisible() && dock.ScaleOf(2) > 1.3f && !dock.Animating(),
          "liquid glass restores the same settled hover state");
    if (hoverOnly) {
        dock.Stop();
        CoUninitialize();
        if (failures) return 1;
        std::cout << "Dock material switch and hover passed\n";
        return 0;
    }
    const auto beforeIconBatch=iconReads;
    for(int i=0;i<128;++i)dock.RequestPaint();
    Check(iconReads==beforeIconBatch,"icon completion redraws are deferred out of the notification handler");
    Pump(0);
    const auto batchReads=iconReads-beforeIconBatch;
    const auto beforeSinglePaint=iconReads;dock.Paint();
    Check(batchReads>0&&batchReads==iconReads-beforeSinglePaint,"128 icon completions paint one Dock frame");
    RECT grown{};
    GetWindowRect(dock.BarHandle(), &grown);
    Check(grown.right - grown.left > bounds.right - bounds.left, "the bar widens with magnified icons");
    // Far icons keep their size: only two neighbours on each side grow.
    Check(std::abs(dock.ScaleOf(6) - 1) < .01f, "the third icon away does not magnify");
    // A click without movement activates.
    SendMessageW(dock.Handle(), WM_MOUSEMOVE, 0, IconAt(dock, 2));
    Check(dock.Animating(), "pointer movement restarts dock animation after idle hover");
    Pump(400);
    SendMessageW(dock.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, IconAt(dock, 2));
    SendMessageW(dock.Handle(), WM_LBUTTONUP, 0, IconAt(dock, 2));
    Check(activated == 2, "left click activates the item under the pointer");
    // Rest centres (screen pixels) for computing drag distances.
    SendMessageW(dock.Handle(), WM_MOUSELEAVE, 0, 0);
    Pump(800);
    std::vector<int> centre;
    for (std::size_t i = 0; i < items.size(); ++i) {
        const RECT r = dock.IconBounds(i);
        centre.push_back((r.left + r.right) / 2);
    }
    const int pitch = centre[3] - centre[2];
    const auto drag = [&](std::size_t index, int pixels) {
        dock.Show(items, false); Pump(600);
        moved = {99, 99, 99};
        DragBy(dock, index, pixels);
        SendMessageW(dock.Handle(), WM_MOUSELEAVE, 0, 0);
        Pump(700);
        return moved;
    };
    // Pinned icons swap in both directions.
    Check(drag(2, pitch * 2 + pitch / 4) == std::tuple<std::size_t, std::size_t, std::size_t>{2, 2, 0},
          "first pinned icon moves right past two others");
    const auto movedLeftAcrossLume = drag(4, -(pitch * 3 + pitch / 4));
    Check(movedLeftAcrossLume == std::tuple<std::size_t, std::size_t, std::size_t>{4, 0, 1},
          "last pinned icon moves left across Lume");
    Check(drag(3, pitch + pitch / 4) == std::tuple<std::size_t, std::size_t, std::size_t>{3, 2, 0},
          "middle pinned icon moves one place right");
    const auto movedMiddleLeft = drag(3, -(pitch * 2 + pitch / 4));
    Check(movedMiddleLeft == std::tuple<std::size_t, std::size_t, std::size_t>{3, 0, 1},
          "middle pinned icon moves one place left across Lume");
    Check(drag(6, (centre[2] + centre[3]) / 2 - centre[6]) ==
              std::tuple<std::size_t, std::size_t, std::size_t>{6, 1, 0},
          "a running program dropped between pinned apps reports their insertion slot");
    SendMessageW(dock.Handle(), WM_MOUSELEAVE, 0, 0);
    Pump(800);
    Check(std::abs(dock.ScaleOf(2) - 1) < .01f, "leaving the dock returns icons to rest");
    // A launchpad item dragged over the Dock opens a gap; leaving closes it.
    RECT barNow{};
    GetWindowRect(dock.BarHandle(), &barNow);
    const POINT over{(barNow.left + barNow.right) / 2, (barNow.top + barNow.bottom) / 2};
    Check(dock.DragHover(over) && dock.DragSlot() != DockWindow::None, "a drag over the Dock opens a slot");
    Pump(500);
    Check(dock.GapOpen() > .9f, "the gap springs open");
    Check(!dock.DragHover({over.x, barNow.top - 400}) && dock.DragSlot() == DockWindow::None, "leaving the Dock closes the slot");
    Pump(500);
    Check(dock.GapOpen() < .05f, "the gap springs closed");
    SendMessageW(dock.Handle(), WM_RBUTTONUP, 0, DockAt(dock, 3, 40));
    Check(context == DockWindow::None, "right click on padding opens the background menu");
    SendMessageW(dock.Handle(), WM_MOUSELEAVE, 0, 0);Pump(600);
    DockAppearance appearance;
    appearance.transparent = true;
    appearance.positionMode = lume::dock::PositionLeft;
    appearance.positionOffset = 0;
    appearance.bottomOffset = 80; appearance.iconSpacing = 24;
    Check(dock.Show(items, appearance), "custom position and spacing apply");Pump(800);
    const RECT custom = dock.ScreenBounds(), customIcon = dock.IconBounds(2), nextCustomIcon = dock.IconBounds(3);
    const int effectiveDpi = static_cast<int>(GetDpiForWindow(dock.Handle()));
    const auto centreX = [](const RECT& rect) { return (rect.left + rect.right) / 2; };
    Check(centreX(custom) < centreX(bounds) && std::abs(custom.left - monitor.rcWork.left) <= 2 &&
          std::abs(custom.bottom - (bounds.bottom - MulDiv(80, effectiveDpi, 96))) <= 2,
          "the Dock moves up and aligns to the left");
    Check(std::abs((nextCustomIcon.left - customIcon.left) - MulDiv(82, effectiveDpi, 96)) <= 2,
          "actual resting icon pitch follows the selected spacing");
    SendMessageW(dock.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, IconAt(dock, 2));
    SendMessageW(dock.Handle(), WM_LBUTTONUP, 0, IconAt(dock, 2));
    Check(activated == 2, "custom-position icon remains clickable");
    Check(drag(2, MulDiv(190, effectiveDpi, 96)) == std::tuple<std::size_t, std::size_t, std::size_t>{2, 2, 0},
          "drag reordering uses the custom icon spacing");
    const int centeredBarLeft = monitor.rcWork.left +
        ((monitor.rcWork.right - monitor.rcWork.left) - (custom.right - custom.left)) / 2;
    appearance.positionOffset = 25;
    Check(dock.Show(items, appearance), "left offset moves toward the centre");Pump(800);
    Check(std::abs(dock.ScreenBounds().left - (monitor.rcWork.left + centeredBarLeft) / 2) <= 2,
          "left offset gradually moves the visible Dock toward the centre");
    appearance.positionOffset = 50;
    Check(dock.Show(items, appearance), "left offset can reach the centre");Pump(800);
    const RECT leftCentered = dock.ScreenBounds();
    Check(std::abs(leftCentered.left - centeredBarLeft) <= 2, "50 percent left offset reaches the centre");
    appearance.positionMode = lume::dock::PositionRight;
    appearance.positionOffset = 0;
    Check(dock.Show(items, appearance), "right alignment applies");Pump(800);
    const RECT right = dock.ScreenBounds();
    Check(centreX(right) > centreX(bounds) && std::abs(right.right - monitor.rcWork.right) <= 2,
          "right offset zero aligns the Dock to the right work-area edge");
    appearance.positionOffset = 50;
    Check(dock.Show(items, appearance), "right offset can reach the centre");Pump(800);
    Check(std::abs(centreX(dock.ScreenBounds()) - centreX(bounds)) <= 2, "50 percent right offset reaches the centre");
    appearance = {};
    Check(dock.Show(items, appearance), "restore default Dock appearance");Pump(800);
    const RECT restored = dock.ScreenBounds();
    Check(std::abs(restored.left - bounds.left) <= 2 && std::abs(restored.bottom - bounds.bottom) <= 2,
          "default layout restores centre and original height");
    // Lume may be hidden or moved between pinned entries; its drag and
    // context hit must remain independent of the visible array index.
    const std::vector<Item> movedItems{{Kind::Launchpad, {}, "Launchpad", false},
                                       {Kind::Pinned, "C:\\Apps\\a.exe", "A", false, 0},
                                       {Kind::Lume, {}, "Lume", true, 1},
                                       {Kind::Pinned, "C:\\Apps\\b.exe", "B", false, 1}};
    Check(dock.Show(movedItems, appearance), "dock shows Lume in a non-fixed slot");Pump(800);
    SendMessageW(dock.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, IconAt(dock, 1));
    SendMessageW(dock.Handle(), WM_LBUTTONUP, 0, IconAt(dock, 1));
    Check(activated == 1, "non-fixed pinned item remains clickable");
    context = 99;
    SendMessageW(dock.Handle(), WM_RBUTTONUP, 0, IconAt(dock, 2));
    Check(context == 2, "moved Lume opens its item context menu");
    moved = {99, 99, 99};
    const int movedPitch = dock.IconBounds(3).left - dock.IconBounds(2).left;
    const auto aBeforeLumeDrag = dock.IconBounds(1);
    const LPARAM lumeDragEnd = BeginDragBy(dock, 2, -std::max(20, movedPitch * 2));
    const auto aDuringLumeDrag = dock.IconBounds(1);
    Check(aDuringLumeDrag.left > aBeforeLumeDrag.left + 8,
          "Lume drag makes the neighboring icon yield space");
    Pump(800);Check(!dock.Animating(),"stationary held drag stops its animation clock");
    SendMessageW(dock.Handle(),WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(GET_X_LPARAM(lumeDragEnd)+1,GET_Y_LPARAM(lumeDragEnd)));
    Check(dock.Animating(),"moving a held drag resumes frames");
    SendMessageW(dock.Handle(), WM_LBUTTONUP, 0, lumeDragEnd);
    SendMessageW(dock.Handle(), WM_MOUSELEAVE, 0, 0);Pump(700);
    Check(moved == std::tuple<std::size_t, std::size_t, std::size_t>{2, DockWindow::None, 0},
          "Lume drag reports its primary insertion slot");
    // A pinned icon crossing Lume must report the same side that the
    // animated preview uses. In particular, dropping past the last pinned
    // icon must not leave Lume in front of that icon after commit.
    const std::vector<Item> crossItems{{Kind::Launchpad, {}, "Launchpad", false},
                                       {Kind::Pinned, "C:\\Apps\\a.exe", "A", false, 0},
                                       {Kind::Lume, {}, "Lume", true, 1},
                                       {Kind::Pinned, "C:\\Apps\\b.exe", "B", false, 1}};
    const auto centreOf = [&](std::size_t index) {
        const auto r = dock.IconBounds(index);
        return (r.left + r.right) / 2;
    };
    Check(dock.Show(crossItems, appearance), "dock resets cross-Lume drag fixture");Pump(800);
    const int crossPitch = dock.IconBounds(3).left - dock.IconBounds(2).left;
    moved = {99, 99, 99};
    const int betweenLumeAndB = (centreOf(2) + centreOf(3)) / 2;
    DragBy(dock, 1, betweenLumeAndB - centreOf(1));
    SendMessageW(dock.Handle(), WM_MOUSELEAVE, 0, 0);Pump(700);
    Check(moved == std::tuple<std::size_t, std::size_t, std::size_t>{1, 0, 0},
          "pinned drag between Lume and B preserves the primary order");
    Check(dock.Show(crossItems, appearance), "dock resets cross-Lume drag fixture for trailing drop");Pump(800);
    moved = {99, 99, 99};
    const int afterB = centreOf(3) + std::max(20, crossPitch / 2);
    DragBy(dock, 1, afterB - centreOf(1));
    SendMessageW(dock.Handle(), WM_MOUSELEAVE, 0, 0);Pump(700);
    Check(moved == std::tuple<std::size_t, std::size_t, std::size_t>{1, 1, 0},
          "pinned drag past B keeps the primary preview order");
    const std::vector<Item> edgeItems{{Kind::Launchpad, {}, "Launchpad"}, {Kind::StartMenu, {}, "Start"},
        {Kind::Pinned, "C:\\Apps\\a.exe", "A", false, 0}, {Kind::Pinned, "C:\\Apps\\b.exe", "B", false, 1}};
    DockAppearance edgeLook;
    edgeLook.transparent = true;
    for (const auto edge : {lume::dock::Edge::Top, lume::dock::Edge::Left, lume::dock::Edge::Right, lume::dock::Edge::Bottom}) {
        edgeLook.edge = edge;
        Check(dock.Show(edgeItems, edgeLook), "render the Dock at each edge");
        Pump(120);
        const auto bar = dock.ScreenBounds();
        const bool vertical = lume::dock::Vertical(edge);
        const auto first = dock.IconBounds(0), second = dock.IconBounds(1);
        const LONG inset = edge == lume::dock::Edge::Left ? bar.left - monitor.rcWork.left :
                           edge == lume::dock::Edge::Right ? monitor.rcWork.right - bar.right :
                           edge == lume::dock::Edge::Top ? bar.top - monitor.rcWork.top : monitor.rcWork.bottom - bar.bottom;
        Check(inset >= 0 && inset < 50, "dock bar is contained and close to its chosen work-area edge");
        // The newly inserted Start icon can still be growing. Compare the
        // baseline facing the chosen screen edge, which is fixed at every scale.
        const LONG baselineDelta = edge == lume::dock::Edge::Left ? first.left - second.left :
                                   edge == lume::dock::Edge::Right ? first.right - second.right :
                                   edge == lume::dock::Edge::Top ? first.top - second.top : first.bottom - second.bottom;
        Check((vertical ? first.bottom < second.bottom : first.right < second.right) && std::abs(baselineDelta) <= 1,
              "start follows launchpad on the correct axis");
        const auto click = IconAt(dock, 1);
        activated = DockWindow::None;
        SendMessageW(dock.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, click);
        SendMessageW(dock.Handle(), WM_LBUTTONUP, 0, click);
        Check(activated == 1, "start icon is clickable on the chosen edge");
    }
    edgeLook.edge = lume::dock::Edge::Right;
    Check(dock.Show(edgeItems, edgeLook), "right-edge drag fixture shows");
    const auto dragStart = IconAt(dock, 2), dragEnd = IconAt(dock, 3);
    const auto destination = MAKELPARAM(GET_X_LPARAM(dragEnd), GET_Y_LPARAM(dragEnd) + 12);
    moved = {99, 99, 99};
    SendMessageW(dock.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, dragStart);
    SendMessageW(dock.Handle(), WM_MOUSEMOVE, MK_LBUTTON, destination);
    SendMessageW(dock.Handle(), WM_LBUTTONUP, 0, destination);
    Check(std::get<0>(moved) == 2 && std::get<1>(moved) == 1, "right-edge drag reorders along the vertical axis");
    dock.Stop();
    Check(!dock.Handle() && !dock.BarHandle(), "stop destroys both windows");
    {
        const std::vector<Item> trayItems{{Kind::Launchpad, {}, "Launchpad", false},
            {Kind::Lume, {}, "Lume", true, 0}, {Kind::Separator, {}, {}, false},
            {Kind::SystemTray, {}, "控制中心", false}};
        std::size_t trayActivated = DockWindow::None;
        DockWindowPorts trayPorts;
        trayPorts.activate = [&](std::size_t index) { trayActivated = index; };
        DockWindow trayDock(GetModuleHandleW(nullptr), trayPorts);
        Check(trayDock.Show(trayItems, false), "control center Dock shows");Pump(500);
        const RECT tray = trayDock.IconBounds(3);
        RECT layer{};GetWindowRect(trayDock.Handle(), &layer);
        Check(tray.right - tray.left == tray.bottom - tray.top, "the control center is a square icon tile");
        const LPARAM tile = MAKELPARAM((tray.left + tray.right) / 2 - layer.left, (tray.top + tray.bottom) / 2 - layer.top);
        SendMessageW(trayDock.Handle(), WM_MOUSEMOVE, 0, tile);Pump(300);
        Check(trayDock.ScaleOf(3) > 1.f, "the control center magnifies like an app icon");
        SendMessageW(trayDock.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, tile);
        SendMessageW(trayDock.Handle(), WM_LBUTTONUP, 0, tile);
        Check(trayActivated == 3, "clicking the control center tile activates it");
        trayDock.Stop();
    }
    {   // The Recycle Bin: files dropped on it go to dropOnto; a Dock icon dragged onto it is discarded.
        const std::string binPath = "C:/Lume/bin.lnk";
        const std::vector<Item> binItems{{Kind::Launchpad, {}, "Launchpad", false}, {Kind::Lume, {}, "Lume", true, 0},
                                         {Kind::Pinned, "C:/Apps/a.exe", "A", false, 0}, {Kind::Pinned, binPath, "Bin", false, 1}};
        std::vector<std::string> recycled;std::string discarded;std::size_t placed=99;
        DockWindowPorts binPorts;
        binPorts.place=[&](std::size_t i,std::size_t,std::size_t){placed=i;};
        binPorts.drop=[](const std::vector<std::string>&,std::size_t){return true;};
        binPorts.acceptsDrop=[&](const Item& item){return item.path==binPath;};
        binPorts.dropOnto=[&](const std::vector<std::string>& paths,const Item&){recycled=paths;return true;};
        binPorts.discard=[&](const Item& item){discarded=item.path;};
        DockWindow bin(GetModuleHandleW(nullptr), binPorts);
        Check(bin.Show(binItems, false), "recycle bin dock shows");Pump(600);
        RECT icon = bin.IconBounds(3);
        const POINT binCentre{(icon.left + icon.right) / 2, (icon.top + icon.bottom) / 2};
        Check(bin.DragHover(binCentre) && bin.DragSlot() == DockWindow::None && bin.CollectionTarget() == binPath,
              "a file over the bin highlights it instead of opening a gap");
        Check(bin.DropPathsAt({"C:/tmp/x.txt"}, binCentre) && recycled.size() == 1, "files dropped on the bin go to the bin");
        Pump(400);
        const RECT a = bin.IconBounds(2);
        DragBy(bin, 2, binCentre.x - (a.left + a.right) / 2);Pump(400);
        Check(discarded == "C:/Apps/a.exe" && placed == 99, "a Dock icon dragged onto the bin leaves the Dock");
        bin.Stop();
    }
    {   // Dragging an icon up out of the Dock shows 移除 and removes it on release;
        // dragging it back in before release keeps it. Running icons request close.
        const std::vector<Item> outItems{{Kind::Launchpad, {}, "Launchpad", false}, {Kind::Pinned, "C:/Apps/a.exe", "A", false, 0},
                                         {Kind::Pinned, "C:/Apps/b.exe", "B", false, 1}, {Kind::Separator, {}, {}, false},
                                         {Kind::Running, "C:/Apps/c.exe", "C", true}};
        std::string discarded;std::size_t placed=99;
        DockWindowPorts outPorts;
        outPorts.place=[&](std::size_t i,std::size_t,std::size_t){placed=i;};
        outPorts.discard=[&](const Item& item){discarded=item.path;};
        DockWindow out(GetModuleHandleW(nullptr), outPorts);
        Check(out.Show(outItems, false), "drag-out dock shows");Pump(600);
        const auto dragUp = [&](std::size_t index, int up, bool release) {
            SendMessageW(out.Handle(), WM_MOUSEMOVE, 0, IconAt(out, index));Pump(300);
            const LPARAM start = IconAt(out, index);
            SendMessageW(out.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, start);
            for (int moved = 0; moved <= up; moved += 10) {
                SendMessageW(out.Handle(), WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(GET_X_LPARAM(start), GET_Y_LPARAM(start) - moved));
                Pump(16);
            }
            Pump(300);
            const bool removing = out.Removing();
            if (release) SendMessageW(out.Handle(), WM_LBUTTONUP, 0, MAKELPARAM(GET_X_LPARAM(start), GET_Y_LPARAM(start) - up));
            return removing;
        };
        const int away = static_cast<int>(160 * Scale(out.Handle()));
        Check(dragUp(1, away, false), "a pinned icon dragged above the Dock is marked for removal");
        HWND ghost = FixtureWindow(L"LumeNativeDockDragIcon");
        Check(ghost && IsWindowVisible(ghost), "the dragged icon follows the pointer outside the Dock");
        RECT ghostRect{};GetWindowRect(ghost, &ghostRect);RECT layer{};GetWindowRect(out.Handle(), &layer);
        Check(ghostRect.top < layer.top, "the dragged icon is drawn above the Dock's own window");
        {   // Back into the row before letting go: nothing is removed.
            const LPARAM back = IconAt(out, 2);
            SendMessageW(out.Handle(), WM_MOUSEMOVE, MK_LBUTTON, back);Pump(300);
            Check(!out.Removing(), "moving back over the Dock cancels the removal");
            SendMessageW(out.Handle(), WM_LBUTTONUP, 0, back);Pump(400);
            Check(discarded.empty(), "releasing inside the Dock does not remove");
        }
        Check(!IsWindowVisible(ghost), "the drag icon hides on release");
        dragUp(1, away, true);Pump(400);
        Check(discarded == "C:/Apps/a.exe", "releasing above the Dock removes the icon");
        discarded.clear();
        Check(dragUp(4, away, true) && discarded == "C:/Apps/c.exe", "running drag-out requests close for the correct program");
        Pump(400);
        out.Stop();
    }
    {   // A minimized window sits at the end of the Dock as a live thumbnail.
        WNDCLASSW wc{};wc.lpfnWndProc=DefWindowProcW;wc.lpszClassName=L"LumeDockThumbnailFixture";wc.hbrBackground=static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH));
        RegisterClassW(&wc);
        HWND source = CreateWindowExW(0, wc.lpszClassName, L"Fixture", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 80, 80, 640, 400,
                                      nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        Pump(300);ShowWindow(source, SW_MINIMIZE);
        // A running minimize animation (a real Lume on this desktop) defers the minimize.
        for (int i = 0; i < 60 && !IsIconic(source); ++i) Pump(50);
        Pump(300);
        std::vector<Item> withWindow{{Kind::Launchpad, {}, "Launchpad", false}, {Kind::Pinned, "C:/Apps/a.exe", "A", false, 0}};
        lume::dock::AppendWindows(withWindow, {{"C:/Apps/a.exe", "Fixture", reinterpret_cast<std::uint64_t>(source)}});
        Check(withWindow.size() == 4 && withWindow[2].kind == Kind::Separator && withWindow[3].kind == Kind::Window,
              "minimized windows follow a separator");
        DockWindowPorts thumbPorts;
        thumbPorts.slotsName = L"Local\\Lume.Dock.Slots.test." + std::to_wstring(GetCurrentProcessId());
        DockWindow thumbs(GetModuleHandleW(nullptr), thumbPorts);
        DockAppearance thumbLook;thumbLook.frosted = true;
        if (std::getenv("LUME_DOCK_HOLD_MS")) thumbLook.bottomOffset = 160;  // above another dock, for screenshots
        Check(thumbs.Show(withWindow, thumbLook), "dock with a window shows");Pump(700);
        Check(thumbs.HasThumbnail(3), "the minimized window is drawn as a live DWM thumbnail");
        {   // The minimize animation finds the thumbnail's place, and the program icon's.
            RECT slot{}, icon = thumbs.IconBounds(3);
            Check(lume::platform::windows::dock_slots::Find(source, 0, slot, thumbPorts.slotsName.c_str()) && slot.left >= icon.left - 2 &&
                      slot.right <= icon.right + 2 && slot.bottom <= icon.bottom + 2,
                  "the Dock publishes where a minimized window sits");
            RECT program{}, pinnedIcon = thumbs.IconBounds(1);
            Check(lume::platform::windows::dock_slots::Find(nullptr, lume::platform::windows::dock_slots::ProgramKey(L"C:\\Apps\\A.EXE"), program, thumbPorts.slotsName.c_str()) &&
                      std::abs(program.left - pinnedIcon.left) <= 2, "and where each program's icon sits");
        }
        // Optional visual check: keep it on screen for a screenshot.
        if (const char* hold = std::getenv("LUME_DOCK_HOLD_MS")) Pump(static_cast<DWORD>(std::atoi(hold)));
        {   // Resting the pointer on it shows a larger live preview above the Dock.
            SendMessageW(thumbs.Handle(), WM_MOUSEMOVE, 0, IconAt(thumbs, 3));Pump(700);
            HWND preview = FixtureWindow(L"LumeNativeDockPreview");
            RECT previewRect{}, barRect{};
            if (preview) GetWindowRect(preview, &previewRect);
            GetWindowRect(thumbs.BarHandle(), &barRect);
            Check(preview && IsWindowVisible(preview) && previewRect.bottom <= barRect.top, "hovering a minimized window previews it above the Dock");
            SendMessageW(thumbs.Handle(), WM_MOUSEMOVE, 0, IconAt(thumbs, 1));Pump(300);
            Check(!preview || !IsWindowVisible(preview), "the preview hides when the pointer moves on");
            // Passing over it quickly and leaving the Dock never leaves a preview behind.
            SendMessageW(thumbs.Handle(), WM_MOUSEMOVE, 0, IconAt(thumbs, 3));Pump(60);
            SendMessageW(thumbs.Handle(), WM_MOUSELEAVE, 0, 0);Pump(700);
            preview = FixtureWindow(L"LumeNativeDockPreview");
            Check(!preview || !IsWindowVisible(preview), "a preview never appears after the pointer has left");
        }
        withWindow.pop_back();withWindow.pop_back();
        Check(thumbs.Show(withWindow, false), "restored window leaves");Pump(300);
        Check(!thumbs.HasThumbnail(3), "the thumbnail goes with its window");
        {   RECT kept{};
            Check(lume::platform::windows::dock_slots::Find(source, 0, kept, thumbPorts.slotsName.c_str()), "a restored window keeps its place briefly for the restore animation");
            Pump(1700);thumbs.Paint();
            Check(!lume::platform::windows::dock_slots::Find(source, 0, kept, thumbPorts.slotsName.c_str()), "and then forgets it");
        }
        ShowWindow(source, SW_SHOWNOACTIVATE);
        withWindow.push_back({Kind::Separator});
        withWindow.push_back({Kind::Running, "C:/Apps/a.exe", "A", true});
        withWindow.back().window = reinterpret_cast<std::uint64_t>(source);
        Check(thumbs.Show(withWindow, thumbLook), "running preview mode shows");
        Pump(350);
        Check(thumbs.HasThumbnail(3) && !thumbs.HasThumbnail(1), "running preview uses DWM while its pin stays an icon");
        withWindow.back().window = 0;
        Check(thumbs.Show(withWindow, thumbLook) && !thumbs.HasThumbnail(3), "icon mode releases the running preview");
        thumbLook.animation=true;
        withWindow[1].animationWindows={reinterpret_cast<std::uint64_t>(source)};
        withWindow.back().animationWindows=withWindow[1].animationWindows;
        for (const auto edge : {lume::dock::Edge::Bottom,lume::dock::Edge::Top,lume::dock::Edge::Left,lume::dock::Edge::Right}) {
            thumbLook.edge=edge;
            Check(thumbs.Show(withWindow,thumbLook) && thumbs.SummonTemporarily(),"show fixture Dock on the selected edge");
            Pump(180);
            dock_animation::Destination landing{};
            const RECT icon=thumbs.IconBounds(3);
            Check(dock_animation::Find(source,GetCurrentProcessId(),landing) &&
                  landing.edge==static_cast<LONG>(edge) && EqualRect(&landing.rect,&icon),
                  "the visible running icon publishes its actual rectangle on each edge");
            thumbs.RestoreDesktopLayer();
        }
        withWindow.resize(2);
        Check(thumbs.Show(withWindow,thumbLook) && thumbs.SummonTemporarily(),"show only the pinned application");
        Pump(180);
        dock_animation::Destination pin{};
        const RECT pinRect=thumbs.IconBounds(1);
        Check(dock_animation::Find(source,GetCurrentProcessId(),pin) && EqualRect(&pin.rect,&pinRect),
              "a pinned application provides the target with the running section off");
        wchar_t executable[32768]{};
        Check(GetModuleFileNameW(nullptr,executable,32768) != 0,"read fixture executable");
        Item group{Kind::Collection, "collection:fixture", "Fixture group"};
        group.collectionPrograms = {OrganizerUtf8(executable)};
        Item running{Kind::Running, group.collectionPrograms.front(), "Fixture", true};
        running.animationWindows = {reinterpret_cast<std::uint64_t>(source)};
        Check(thumbs.Show({group,running},thumbLook) && thumbs.SummonTemporarily(),"show group and running copy");
        Pump(600);
        const auto runningRect=thumbs.IconBounds(1);
        Check(dock_animation::Find(source,GetCurrentProcessId(),pin) && EqualRect(&pin.rect,&runningRect),
              "visible running entry wins over its collection on a window transition");
        for (std::size_t clicked : {1u, 0u}) {
            thumbs.RecordAppClick(clicked, running.path);
            Check(dock_animation::Find(source,GetCurrentProcessId(),pin,true,true) && EqualRect(&pin.rect,&runningRect),
                  "both running and collection clicks record the visible running tile");
        }
        Check(thumbs.Show({group},thumbLook),"turn off the running area");
        Pump(600);
        const auto onlyGroup=thumbs.IconBounds(0);
        Check(dock_animation::Find(source,GetCurrentProcessId(),pin) && EqualRect(&pin.rect,&onlyGroup),
              "cold launch finds the group before window enumeration");
        group.collectionPrograms.clear();
        group.animationWindows = running.animationWindows;
        Check(thumbs.Show({group},thumbLook) && dock_animation::Find(source,GetCurrentProcessId(),pin) &&
              EqualRect(&pin.rect,&onlyGroup),"a hosted member also targets the group");
        group.animationWindows.clear();
        Check(thumbs.Show({group},thumbLook) && !dock_animation::Find(source,GetCurrentProcessId(),pin),
              "removing the member withdraws its target");
        thumbs.Stop();
        Check(!dock_animation::Find(source,GetCurrentProcessId(),pin),"stopping the Dock withdraws the target");
        DestroyWindow(source);
    }

    // Launchpad layout and behaviour.
    const auto layout = LaunchpadWindow::LayoutFor(1100, 620);
    Check(layout.search.x + layout.search.width < layout.add.x &&
          std::abs((layout.add.y + layout.add.height / 2) - (layout.search.y + layout.search.height / 2)) < .01f &&
          layout.add.width == layout.add.height, "a round add button sits right of the search field");
    const auto first = LaunchpadWindow::Cell(layout, 0), last = LaunchpadWindow::Cell(layout, 20);
    Check(first.y >= layout.grid.y && last.y + last.height <= layout.grid.y + layout.grid.height + .01f, "3 rows fit the grid");
    Check(LaunchpadWindow::Hit(layout, 21, 0, 2, layout.add.x + 4, layout.add.y + 20).kind == LaunchpadWindow::HitKind::Add, "add hit");
    Check(LaunchpadWindow::Hit(layout, 21, 0, 2, layout.previous.x + 4, layout.previous.y + 4).kind == LaunchpadWindow::HitKind::None,
          "previous disabled on the first page");
    Check(LaunchpadWindow::Hit(layout, 21, 0, 2, layout.next.x + 4, layout.next.y + 4).kind == LaunchpadWindow::HitKind::Next, "next hit");
    const auto cellHit = LaunchpadWindow::Hit(layout, 21, 0, 2, last.x + last.width / 2, last.y + last.height / 2);
    Check(cellHit.kind == LaunchpadWindow::HitKind::Item && cellHit.index == 20, "cell hit");
    Check(LaunchpadWindow::Hit(layout, 3, 0, 1, last.x + last.width / 2, last.y + last.height / 2).kind == LaunchpadWindow::HitKind::None,
          "empty cells are not items");

    std::vector<lume::dock::Entry> entries;
    for (int i = 0; i < 30; ++i) entries.push_back({"C:\\Items\\" + std::to_string(i) + ".txt", "item " + std::to_string(i), false});
    entries.push_back({"C:\\Items\\special.txt", "special", true});
    entries.push_back({"collection:c1", "项目", true, true, "c1"});
    std::string opened, renamed;
    std::vector<std::string> arranged;
    int visibility = 0, backs = 0;
    LaunchpadWindow launchpad(GetModuleHandleW(nullptr), {
        [&] { return entries; },
        [](const std::vector<lume::dock::Entry>& all, const std::string& query) {
            std::vector<lume::dock::Entry> result;
            for (const auto& e : all) if (e.name.find(query) != std::string::npos) result.push_back(e);
            return result;
        },
        {}, [&](const lume::dock::Entry& e) { opened = e.path; }, {}, {}, [&] { ++visibility; },
        [&] { ++backs; }, [&](const std::string& id, const std::string& title) { renamed = id + "|" + title; }, {}, {}, {}, {},
        [&](std::vector<std::string> order) { arranged = std::move(order); }});
    Check(launchpad.Show(RECT{}, true), "launchpad shows");
    BOOL animate = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animate, 0);
    const HWND preparedSearch = launchpad.SearchHandle();
    // While the glass opens the EDIT is already shown and focused but blank:
    // the panel draws its raster until the hand-off at rest.
    Check(preparedSearch && (!animate || (IsWindowVisible(preparedSearch) && GetFocus() == preparedSearch)),
          "search EDIT is prepared and focused, still blank, while the glass opens");
    RECT opening{};
    GetWindowRect(launchpad.Handle(), &opening);
    Pump(900);
    RECT open{};
    GetWindowRect(launchpad.Handle(), &open);
    Check(!animate || open.right - open.left > opening.right - opening.left, "the launchpad springs open from a smaller frame");
    const auto dpi = static_cast<int>(GetDpiForWindow(launchpad.Handle()));
    // The opening droplet scales the panel by its smaller axis instead of
    // cropping it, so the search panel sits inside the frame from the start.
    const double openW = open.right - open.left, openH = open.bottom - open.top;
    const double grow = std::min((opening.right - opening.left) / openW, (opening.bottom - opening.top) / openH);
    const double searchTop = LaunchpadWindow::LayoutFor(900, 540).search.y;
    const double searchAt = ((opening.bottom - opening.top) - openH * grow) / 2 + searchTop * dpi / 96.0 * grow;
    Check(!animate || (searchAt >= 0 && searchAt < opening.bottom - opening.top),
          "the glass crop never crosses the search panel");
    {
        // While the glass presents the panel, the window itself must still take
        // the pointer (wheel paging, clicks, drags), not pass it to the desktop.
        // A real wheel turn through the OS input path over the panel's middle.
        const POINT middle{(open.left + open.right) / 2, (open.top + open.bottom) / 2};
        POINT restore{};
        GetCursorPos(&restore);
        SetCursorPos(open.left + MulDiv(70, dpi, 96), open.bottom - MulDiv(30, dpi, 96));
        Pump(60);
        INPUT wheel{};
        wheel.type = INPUT_MOUSE;
        wheel.mi.dwFlags = MOUSEEVENTF_WHEEL;
        wheel.mi.mouseData = static_cast<DWORD>(-WHEEL_DELTA);
        const int before = launchpad.Page();
        SendInput(1, &wheel, sizeof(wheel));
        Pump(150);
        const int after = launchpad.Page();
        // Which window the OS routes pointer messages to over the panel: a
        // thread mouse hook sees only messages for this thread's windows, so a
        // pointer passing through to the desktop leaves it empty.
        static HWND routed = nullptr;
        routed = nullptr;
        const HHOOK hook = SetWindowsHookExW(WH_MOUSE, [](int code, WPARAM w, LPARAM l) -> LRESULT {
            if (code == HC_ACTION && w == WM_MOUSEMOVE) routed = reinterpret_cast<MOUSEHOOKSTRUCT*>(l)->hwnd;
            return CallNextHookEx(nullptr, code, w, l);
        }, nullptr, GetCurrentThreadId());
        for (int step = 0; step < 4; ++step) {
            // Blank glass beside the page dots: no icon or text drawn there.
            SetCursorPos(open.left + MulDiv(70, dpi, 96) + step * 7, open.bottom - MulDiv(30, dpi, 96) - step * 3);
            INPUT move{};
            move.type = INPUT_MOUSE;
            move.mi.dwFlags = MOUSEEVENTF_MOVE;
            move.mi.dx = 1;
            SendInput(1, &move, sizeof(move));
            Pump(40);
        }
        if (hook) UnhookWindowsHookEx(hook);
        SetCursorPos(restore.x, restore.y);
        std::cout << "pointer over the opened launchpad goes to " << routed << " (launchpad " << launchpad.Handle() << ")"
                  << std::endl;
        Check(!hook || routed == launchpad.Handle(), "the opened launchpad takes the pointer over its panel");
        std::cout << "wheel over the opened launchpad (material " << static_cast<int>(launchpad.MaterialState())
                  << "): page " << before << " -> " << after << std::endl;
        Check(after == before + 1, "the opened launchpad takes the wheel over its panel");
        launchpad.Turn(before - after);
        launchpad.Settle();
    }
    Check(launchpad.Visible() && visibility == 1 && launchpad.SearchHandle() == preparedSearch &&
          IsWindowVisible(preparedSearch), "prepared search is revealed without creating another EDIT");
    Check(launchpad.Pages() == 2 && launchpad.PageEntries().size() == 21, "32 items over two pages");
    launchpad.Turn(1);
    Check(launchpad.Page() == 1 && launchpad.PageEntries().size() == 11, "second page");
    launchpad.Turn(5);
    Check(launchpad.Page() == 1, "turning clamps");
    launchpad.Turn(-1);
    launchpad.Settle();
    RECT glassBounds{}, transparentBounds{};
    GetWindowRect(launchpad.Handle(), &glassBounds);
    launchpad.SetMaterial(false, true);
    Pump(80);
    Check(launchpad.MaterialState() == WidgetMaterialState::Detached,
          "Dock no-material selection detaches the launchpad glass");
    GetWindowRect(launchpad.Handle(), &transparentBounds);
    Check(EqualRect(&glassBounds, &transparentBounds),
          "removing launchpad glass preserves the panel geometry");
    const POINT blankPanel{transparentBounds.left + MulDiv(5, dpi, 96),
                           transparentBounds.top + (transparentBounds.bottom - transparentBounds.top) / 2};
    SetCursorPos(blankPanel.x, blankPanel.y); Pump(40);
    Check(WindowFromPoint(blankPanel) == launchpad.Handle(),
          "transparent launchpad body keeps its input surface");
    const int noMaterialPage = launchpad.Page();
    launchpad.Turn(1);
    Check(launchpad.Page() == noMaterialPage + 1,
          "launchpad paging remains interactive without glass");
    launchpad.Turn(-1);
    launchpad.Settle();
    // Drag the first item onto the third cell.
    RECT client{};
    GetClientRect(launchpad.Handle(), &client);
    const float width = static_cast<float>(client.right) / Scale(launchpad.Handle());
    const float height = static_cast<float>(client.bottom) / Scale(launchpad.Handle());
    const auto live = LaunchpadWindow::LayoutFor(width, height);
    const auto from = LaunchpadWindow::Cell(live, 0), to = LaunchpadWindow::Cell(live, 2);
    const auto start = At(launchpad.Handle(), from.x + from.width / 2, from.y + from.height / 2);
    SendMessageW(launchpad.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, start);
    for (float x = from.x + from.width / 2; x <= to.x + to.width / 2; x += 10)
        SendMessageW(launchpad.Handle(), WM_MOUSEMOVE, MK_LBUTTON, At(launchpad.Handle(), x, from.y + from.height / 2));
    SendMessageW(launchpad.Handle(), WM_LBUTTONUP, 0, At(launchpad.Handle(), to.x + to.width / 2, to.y + to.height / 2));
    Check(arranged.size() == entries.size() && arranged[2] == entries[0].path && arranged[0] == entries[1].path,
          "dragging an item rearranges the launchpad");
    Check(launchpad.PageEntries()[2].path == entries[0].path, "the new arrangement is shown at once");
    launchpad.Settle();
    SetWindowTextW(launchpad.SearchHandle(), L"special");
    Pump();
    Check(launchpad.Page() == 0 && launchpad.PageEntries().size() == 1 && launchpad.Pages() == 1, "search filters and resets the page");
    const auto cell = LaunchpadWindow::Cell(live, 0);
    const auto click = At(launchpad.Handle(), cell.x + cell.width / 2, cell.y + cell.height / 2);
    SendMessageW(launchpad.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, click);
    SendMessageW(launchpad.Handle(), WM_LBUTTONUP, 0, click);
    Check(opened == "C:\\Items\\special.txt" && !launchpad.Visible() && visibility == 2, "click opens the item and closes");
    Pump(600);
    Check(!IsWindowVisible(launchpad.Handle()), "the close animation ends hidden");
    Check(launchpad.Show(RECT{}, false), "reopens");
    if (animate) SendMessageW(launchpad.Handle(), WM_CHAR, L's', 0);
    launchpad.Settle();
    if (animate) {
        wchar_t text[8]{};
        GetWindowTextW(launchpad.SearchHandle(), text, 8);
        Check(std::wstring(text) == L"s" && launchpad.PageEntries().size() == 1,
              "typing during opening transfers to the prepared native search");
        SetWindowTextW(launchpad.SearchHandle(), L"");
        Pump();
    }
    Check(launchpad.PageEntries().size() == 21, "reopening clears the search");
    {
        RECT normal{};GetClientRect(launchpad.Handle(),&normal);
        Check(launchpad.SetAppearance(60,120),"set small launchpad with large icons");launchpad.Settle();
        RECT reducedBounds{};GetClientRect(launchpad.Handle(),&reducedBounds);
        Check(reducedBounds.right<normal.right&&reducedBounds.bottom<normal.bottom,"launchpad panel actually resizes");
        const auto scaledLayout=LaunchpadWindow::LayoutFor(reducedBounds.right/Scale(launchpad.Handle()),reducedBounds.bottom/Scale(launchpad.Handle()),false,120);
        const int capacity=scaledLayout.columns*scaledLayout.rows;
        Check(capacity<21&&launchpad.PageEntries().size()==static_cast<std::size_t>(capacity)&&launchpad.Pages()>2,"small panel adapts paging to fit larger icons");
        const auto scaledCell=LaunchpadWindow::Cell(scaledLayout,0);
        Check(LaunchpadWindow::Hit(scaledLayout,launchpad.PageEntries().size(),0,launchpad.Pages(),scaledCell.x+scaledCell.width/2,scaledCell.y+scaledCell.height/2).kind==LaunchpadWindow::HitKind::Item,"scaled layout and input hit regions agree");
        Check(!launchpad.SetAppearance(59,100)&&!launchpad.SetAppearance(100,121),"invalid panel and icon settings rejected");
        Check(launchpad.SetAppearance(100,100),"restore launchpad dimensions");launchpad.Settle();
        Check(launchpad.PageEntries().size()==21,"default restores original page capacity");
    }
    // Collection tile and sub-page: back hit, inline rename commits on Enter.
    launchpad.SetCollection("c1", "项目");
    Check(LaunchpadWindow::Hit(LaunchpadWindow::LayoutFor(900, 540, true), 0, 0, 1,
                               LaunchpadWindow::LayoutFor(900, 540, true).back.x + 8,
                               LaunchpadWindow::LayoutFor(900, 540, true).back.y + 8, true).kind ==
              LaunchpadWindow::HitKind::Back,
          "collection sub-page exposes a back target");
    launchpad.SetCollection("", "");
    launchpad.Turn(1);
    launchpad.BeginRename("c1", "项目");
    SetWindowTextW(launchpad.SearchHandle(), L"改名");
    SendMessageW(launchpad.SearchHandle(), WM_KEYDOWN, VK_RETURN, 0);
    Check(renamed == "c1|改名", "Enter commits the collection rename");
    launchpad.SetCollection("", "");
    SendMessageW(launchpad.Handle(), WM_ACTIVATEAPP, FALSE, 0);
    Check(!launchpad.Visible(), "another program taking the foreground closes it");
    launchpad.Stop();

    // Dragging a launchpad item onto a collection tile moves it into the
    // collection instead of reordering it in the flat grid.
    std::vector<lume::dock::Entry> dropEntries{{"C:\\Items\\a.txt", "a", false},
                                               {"collection:c1", "项目", true, true, "c1"}};
    std::string movedInto;
    LaunchpadWindow dropPad(GetModuleHandleW(nullptr), {
        [&] { return dropEntries; }, [](const auto& all, const std::string&) { return all; },
        {}, {}, {}, {}, {}, {}, {}, {}, {}, [&](const lume::dock::Entry& entry, const std::string& id) {
            movedInto = entry.path + "|" + id;
            return true;
        }, {}, {}, {}, {}, {}});
    Check(dropPad.Show(RECT{}, false), "collection drop target shows");
    dropPad.Settle();
    RECT dropClient{};
    GetClientRect(dropPad.Handle(), &dropClient);
    const auto dropLayout = LaunchpadWindow::LayoutFor(
        static_cast<float>(dropClient.right) / Scale(dropPad.Handle()),
        static_cast<float>(dropClient.bottom) / Scale(dropPad.Handle()));
    const auto source = LaunchpadWindow::Cell(dropLayout, 0);
    const auto target = LaunchpadWindow::Cell(dropLayout, 1);
    SendMessageW(dropPad.Handle(), WM_LBUTTONDOWN, MK_LBUTTON,
                 At(dropPad.Handle(), source.x + source.width / 2, source.y + source.height / 2));
    SendMessageW(dropPad.Handle(), WM_MOUSEMOVE, MK_LBUTTON,
                 At(dropPad.Handle(), target.x + target.width / 2, target.y + target.height / 2));
    SendMessageW(dropPad.Handle(), WM_LBUTTONUP, 0,
                 At(dropPad.Handle(), target.x + target.width / 2, target.y + target.height / 2));
    Check(movedInto == "C:\\Items\\a.txt|c1", "dropping an item on a collection moves it into the collection");
    dropPad.Stop();

    {   // Simulated AppBar reservation and 4-edge layout bounds for fixed Dock.
        using namespace lume::platform::windows;
        const RECT mon{0, 0, 1920, 1080};
        const auto stripBottom = DockAppBar::ClampStrip(mon, lume::dock::Edge::Bottom, 120);
        const auto stripTop = DockAppBar::ClampStrip(mon, lume::dock::Edge::Top, 120);
        const auto stripLeft = DockAppBar::ClampStrip(mon, lume::dock::Edge::Left, 120);
        const auto stripRight = DockAppBar::ClampStrip(mon, lume::dock::Edge::Right, 120);
        Check(stripBottom.left == 0 && stripBottom.right == 1920 && stripBottom.top == 960 && stripBottom.bottom == 1080,
              "ClampStrip reserves bottom edge");
        Check(stripTop.left == 0 && stripTop.right == 1920 && stripTop.top == 0 && stripTop.bottom == 120,
              "ClampStrip reserves top edge");
        Check(stripLeft.top == 0 && stripLeft.bottom == 1080 && stripLeft.left == 0 && stripLeft.right == 120,
              "ClampStrip reserves left edge");
        Check(stripRight.top == 0 && stripRight.bottom == 1080 && stripRight.left == 1800 && stripRight.right == 1920,
              "ClampStrip reserves right edge");
        const auto clamped = DockAppBar::ClampStrip(mon, lume::dock::Edge::Bottom, 900);
        Check(clamped.bottom - clamped.top == 360, "ClampStrip caps thickness to one third of monitor span");

        std::size_t activatedControl = DockWindow::None;
        DockWindowPorts ports;
        ports.simulateAppBar = true;
        ports.activate = [&](std::size_t index) { activatedControl = index; };
        DockWindow fixedDock(GetModuleHandleW(nullptr), std::move(ports));
        for (const auto edge : {lume::dock::Edge::Bottom, lume::dock::Edge::Top, lume::dock::Edge::Left, lume::dock::Edge::Right}) {
            DockAppearance look;
            look.fixed = true;
            look.edge = edge;
            look.bottomOffset = 16;
            Check(fixedDock.Show(items, look), "fixed Dock shows on edge");
            Check(fixedDock.AppBarActive(), "fixed Dock activates simulated AppBar");
            const RECT reserved = fixedDock.ReservedBounds();
            const RECT barRect = fixedDock.ScreenBounds();
            Check(!IsRectEmpty(&reserved) && !IsRectEmpty(&barRect), "fixed Dock has valid reserved and bar rects");
            RECT coveredStrip{};
            Check(IntersectRect(&coveredStrip, &barRect, &reserved) && EqualRect(&coveredStrip, &reserved),
                  "fixed Dock surface covers the entire reserved strip");
        }
        DockAppearance unfixed;
        unfixed.fixed = false;
        unfixed.transparent = true;
        Check(fixedDock.Show(items, unfixed) && !fixedDock.AppBarActive(), "disabling fixed releases AppBar");

        const std::vector<Item> threeZoneItems{
            {Kind::Launchpad, {}, "Launchpad", false},
            {Kind::StartMenu, {}, "Start", false},
            {Kind::Lume, {}, "Lume", false, 0},
            {Kind::Pinned, "C:\\Apps\\a.exe", "A", false, 0},
            {Kind::Separator, {}, {}, false},
            {Kind::Running, "C:\\Apps\\d.exe", "D", true},
            {Kind::Separator, {}, {}, false},
            {Kind::SystemTray, std::string(lume::dock::ControlWifi), "Wi-Fi", false},
            {Kind::SystemTray, std::string(lume::dock::ControlDesktop), "显示桌面", false}};
        DockAppearance threeZoneLook;
        threeZoneLook.fixed = true;
        threeZoneLook.transparent = true;
        Check(fixedDock.Show(threeZoneItems, threeZoneLook), "three-zone fixed Dock shows");
        const RECT fullBar = fixedDock.ScreenBounds();
        const RECT leftTile = fixedDock.IconBounds(0);
        const RECT centerTile = fixedDock.IconBounds(3);
        const RECT rightTile = fixedDock.IconBounds(8);
        Check(leftTile.right < centerTile.left && centerTile.right < rightTile.left,
              "three-zone layout places left, center, and right groups in order");
        const int barMid = (fullBar.left + fullBar.right) / 2;
        Check(std::abs((leftTile.left - fullBar.left) - (fullBar.right - rightTile.right)) <= 4,
              "left and right groups align symmetrically to opposite ends of the bar");
        Check(centerTile.left < barMid && fixedDock.IconBounds(5).right > barMid,
              "program icons are centered around the middle of the bar");

        POINT rightControl{(rightTile.left + rightTile.right) / 2, (rightTile.top + rightTile.bottom) / 2};
        ScreenToClient(fixedDock.Handle(), &rightControl);
        const auto controlClick = MAKELPARAM(rightControl.x, rightControl.y);
        SendMessageW(fixedDock.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, controlClick);
        auto refreshedItems = threeZoneItems;
        refreshedItems.insert(refreshedItems.begin() + 6, {Kind::Running, "C:\\Apps\\e.exe", "E", true});
        Check(fixedDock.Show(refreshedItems, threeZoneLook), "refresh programs while pressing a control");
        SendMessageW(fixedDock.Handle(), WM_LBUTTONUP, 0, controlClick);
        Check(activatedControl == 9, "right control still activates after a Dock refresh changes its index");

        fixedDock.Stop();
    }
    CheckFixedHoverResize();

    CoUninitialize();
    if (failures) return 1;
    std::cout << "dock window passed\n";
    return 0;
}
