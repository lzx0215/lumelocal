#pragma once
#include <windows.h>
#include <oleacc.h>
#include <atomic>
#include <cwchar>
#include <memory>
#include <thread>

#pragma comment(lib, "oleacc.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "ole32.lib")

namespace lume::platform::windows::desktop_context_menu {
// Use the source timestamps supplied by WinEvent. The UI thread may receive
// all four notifications together after the invisible popup is already gone.
class Attempt {
public:
    void Show(HWND popup, HWND desktop, POINT point, DWORD time, DWORD input) {
        if (popup_ && time - time_ <= 100) return;
        Clear();
        // A shell popup opened without recent user input isn't a desktop click.
        // Unsigned subtraction also rejects input that arrived after SHOW.
        if (!popup || !desktop || time - input > 1000 ||
            (consumed_ && input == consumedInput_)) return;
        popup_ = popup; desktop_ = desktop; point_ = point; time_ = time; input_ = input;
    }
    void Foreground(HWND window, bool xaml, DWORD time) {
        if (!popup_) return;
        if (time - time_ > 100) { Clear(); return; }
        if (xaml && window && window != desktop_ && phase_ == 0) { phase_ = 1; return; }
        if (!xaml && window == desktop_ && phase_ == 1) { phase_ = 2; return; }
        Clear();
    }
    bool Hide(HWND popup, DWORD time, DWORD input) {
        if (!popup_ || popup != popup_) return false;
        const bool recover = phase_ == 2 && time - time_ <= 100 && input == input_;
        Clear();
        if (recover) { consumed_ = true; consumedInput_ = input; }
        return recover;
    }
    void Clear() { popup_ = desktop_ = nullptr; phase_ = 0; }
    void Reset() { Clear(); consumed_ = false; }
    HWND Popup() const { return popup_; }
    HWND Desktop() const { return desktop_; }
    POINT Point() const { return point_; }
private:
    HWND popup_ = nullptr, desktop_ = nullptr;
    POINT point_{};
    DWORD time_ = 0, input_ = 0, consumedInput_ = 0;
    unsigned phase_ = 0;
    bool consumed_ = false;
};

inline constexpr wchar_t PopupClass[] = L"Microsoft.UI.Content.PopupWindowSiteBridge";
inline constexpr wchar_t HostClass[] = L"XamlExplorerHostIslandWindow_WASDK";
inline bool Class(HWND window, const wchar_t* wanted) {
    wchar_t name[80]{};
    return window && GetClassNameW(window, name, 80) && !std::wcscmp(name, wanted);
}
inline DWORD ProcessOf(HWND window) {
    DWORD pid = 0; GetWindowThreadProcessId(window, &pid); return pid;
}
inline bool LastInput(DWORD& time) {
    LASTINPUTINFO input{sizeof(input)};
    if (!GetLastInputInfo(&input)) return false;
    time = input.dwTime; return true;
}
struct Target {
    HWND desktop = nullptr, hit = nullptr;
    DWORD pid = 0;
    POINT point{};
};
inline Target At(POINT point, DWORD pid) {
    const HWND hit = WindowFromPoint(point), desktop = GetAncestor(hit, GA_ROOT);
    if (!pid || !desktop || ProcessOf(desktop) != pid ||
        (!Class(desktop, L"WorkerW") && !Class(desktop, L"Progman"))) return {};
    const HWND view = FindWindowExW(desktop, nullptr, L"SHELLDLL_DefView", nullptr);
    if (!view || (hit != view && (GetParent(hit) != view || !Class(hit, L"SysListView32")))) return {};
    return {desktop, hit, pid, point};
}
inline bool StillAt(const Target& original, DWORD input, DWORD hidden) {
    POINT point{}; DWORD nowInput = 0;
    if (GetTickCount() - hidden > 500 || !LastInput(nowInput) || nowInput != input ||
        GetForegroundWindow() != original.desktop || !GetCursorPos(&point) ||
        point.x != original.point.x || point.y != original.point.y ||
        ProcessOf(GetShellWindow()) != original.pid) return false;
    for (int key : {VK_ESCAPE, VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2,
                    VK_SHIFT, VK_CONTROL, VK_MENU, VK_LWIN, VK_RWIN})
        if (GetAsyncKeyState(key) & 0x8000) return false;
    const auto target = At(point, original.pid);
    return target.desktop == original.desktop && target.hit == original.hit;
}
// A list's client includes files and shortcuts. MSAA marshals the hit test to
// Explorer and may block, so never call it on the Watcher's window thread.
inline bool BlankList(const Target& target) {
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return false;
    bool blank = false;
    IAccessible* accessible = nullptr;
    if (SUCCEEDED(AccessibleObjectFromWindow(target.hit, static_cast<DWORD>(OBJID_CLIENT), __uuidof(IAccessible),
                                             reinterpret_cast<void**>(&accessible))) && accessible) {
        VARIANT child{};
        blank = accessible->accHitTest(target.point.x, target.point.y, &child) == S_OK &&
                child.vt == VT_I4 && child.lVal == CHILDID_SELF;
        VariantClear(&child); accessible->Release();
    }
    CoUninitialize(); return blank;
}

class Recovery {
public:
    void Reset() { attempt_.Reset(); CancelWorker(); }
    void Foreground(HWND window, DWORD pid, DWORD time) {
        if (pending_ && window != pending_->desktop) CancelWorker();
        if (attempt_.Popup())
            attempt_.Foreground(window, ProcessOf(window) == pid && Class(window, HostClass), time);
    }
    void Event(DWORD event, HWND window, DWORD thread, DWORD time, DWORD pid) {
        if (!pid) return;
        if (event == EVENT_OBJECT_SHOW) {
            if (!Class(window, PopupClass) || ProcessOf(window) != pid) return;
            POINT point{}; RECT bounds{}; DWORD input = 0;
            if (!GetWindowRect(window, &bounds)) return;
            if (!IsRectEmpty(&bounds)) { attempt_.Clear(); CancelWorker(); return; }
            if (!GetCursorPos(&point) || !LastInput(input)) return;
            const auto candidate = At(point, pid);
            if (!candidate.hit) return;
            // The cached desktop here comes from the hit, not the current
            // foreground, which may already have changed during hook delivery.
            const auto prior = attempt_.Popup();
            attempt_.Show(window, candidate.desktop, point, time, input);
            if (attempt_.Popup() == window && (!prior || prior != window || time - candidateTime_ > 100)) {
                target_ = candidate; sourceThread_ = thread; candidateTime_ = time;
            }
            return;
        }
        if (event != EVENT_OBJECT_HIDE || !attempt_.Popup() || window != attempt_.Popup()) return;
        DWORD input = 0; RECT bounds{};
        // A destroyed HWND cannot be queried. The shell-process-filtered hook
        // still supplies its source thread and the exact previously seen HWND.
        if (thread != sourceThread_ || !LastInput(input) ||
            (IsWindow(window) && (ProcessOf(window) != pid || !Class(window, PopupClass) ||
                                  !GetWindowRect(window, &bounds) || !IsRectEmpty(&bounds)))) {
            attempt_.Clear(); return;
        }
        if (!attempt_.Hide(window, time, input) || !StillAt(target_, input, time)) return;
        if (Class(target_.hit, L"SHELLDLL_DefView")) {
            Post(target_); return;
        }
        // At most one accessibility query may be outstanding even if Explorer
        // stalls. Losing the foreground or stopping the Watcher cancels its use.
        if (busy_.exchange(true)) return;
        try {
            CancelWorker();
            auto request = std::make_shared<Pending>(); request->desktop = target_.desktop;
            pending_ = request;
            std::thread([request, target = target_, input, time] {
                if (!request->cancelled && BlankList(target) && StillAt(target, input, time) && !request->cancelled)
                    Post(target);
                busy_ = false;
            }).detach();
        } catch (...) { busy_ = false; CancelWorker(); }
    }
private:
    struct Pending { HWND desktop = nullptr; std::atomic_bool cancelled{false}; };
    void CancelWorker() { if (pending_) { pending_->cancelled = true; pending_.reset(); } }
    static void Post(const Target& target) {
        PostMessageW(target.hit, WM_CONTEXTMENU, reinterpret_cast<WPARAM>(target.hit),
                     MAKELPARAM(target.point.x, target.point.y));
    }
    Attempt attempt_;
    Target target_{};
    DWORD sourceThread_ = 0, candidateTime_ = 0;
    std::shared_ptr<Pending> pending_;
    inline static std::atomic_bool busy_{false};
};
}  // namespace lume::platform::windows::desktop_context_menu
