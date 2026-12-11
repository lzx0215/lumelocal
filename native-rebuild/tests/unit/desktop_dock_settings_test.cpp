// Real settings DOM -> WebView bridge -> DesktopApplication -> DockSession ->
// isolated preferences, including manager and application restart. No user
// file is modified and no pinned fixture application is launched.
#include "apps/shell/desktop_application.h"
#include "platform/windows/dock/dock_sources.h"
#include "platform/windows/lume_window_ids.h"
#include "vendor/nlohmann/json.hpp"
#include <array>
#include <filesystem>
#include <fstream>
#include <cstring>
#include <iostream>
#include <string>

namespace {
using namespace lume;
bool passed=true;
void Check(bool ok,const char* why){if(!ok){passed=false;std::cerr<<"FAIL: "<<why<<'\n';}}
HWND DockWindow(){
    HWND found=nullptr;
    EnumThreadWindows(GetCurrentThreadId(),[](HWND hwnd,LPARAM data)->BOOL{
        wchar_t name[128]{};GetClassNameW(hwnd,name,128);
        if(std::wstring(name)==window_ids::DockIconsClass)*reinterpret_cast<HWND*>(data)=hwnd;
        return TRUE;
    },reinterpret_cast<LPARAM>(&found));
    return found;
}
nlohmann::json Read(const std::filesystem::path& path){
    std::ifstream input(path,std::ios::binary);
    if(!input)return {};
    return nlohmann::json::parse(input,nullptr,false);
}
struct Probe {
    shell::DesktopApplication* app=nullptr;
    std::filesystem::path preferences;
    std::vector<std::string> pinned;
    unsigned phase=0,snapshots=0,savedOff=0,savedOn=0;
    bool initialDefault=false,reopenedDisabled=false,summonOnly=false,summonFinished=false;
    bool enabled=false,showRunning=true,controlCenter=false;
    std::size_t visibleItems=0,pinnedCount=0;
    ULONGLONG deadline=0,closedAt=0;
    HWND dock=nullptr;
    void Message(const std::wstring& message){
        if(message.find(L"\"type\":\"dock-state\"")==std::wstring::npos)return;
        const auto state=nlohmann::json::parse(message);
        Check(state.contains("showRunning")&&state["showRunning"].is_boolean(),"host publishes a typed showRunning state");
        enabled=state.value("enabled",false);showRunning=state.value("showRunning",true);
        controlCenter=state.value("systemTray",false);
        visibleItems=state.value("visibleItems",std::size_t{0});pinnedCount=state.value("pinned",std::size_t{0});
        ++snapshots;
        if(summonOnly&&state.value("saved",false)&&state.value("summonMode",std::string{})=="edge"&&
           !state.value("summonEnabled",true))summonFinished=true;
        if(phase==0&&!state.value("saved",false)&&showRunning)initialDefault=true;
        if(phase==2&&!state.value("saved",false)&&!showRunning)reopenedDisabled=true;
        if(state.value("saved",false)){
            if(!showRunning)++savedOff;
            if(phase==2&&showRunning)++savedOn;
        }
    }
    void CheckStored(bool expected){
        const auto stored=Read(preferences);
        Check(stored.is_object()&&stored.contains("showRunning")&&stored.value("showRunning",!expected)==expected,
              "real WebView toggle writes the selected running-area value to disk");
        if(!stored.is_object())return;
        Check(stored.value("animation",false) && !stored.value("animateClose",true) &&
              stored.value("animationDuration",0)==580,"Dock animation settings survive reopening the native WebView");
        Check(stored.value("runningPreview",false),"preview style survives hiding and reopening the running section");
        Check(stored.value("enabled",false)&&stored.value("controlCenter",false)&&stored.value("lumeVisible",false)&&
              stored.value("pinned",std::vector<std::string>{})==pinned,
              "running-area setting preserves enabled Dock, control center and fixed application order");
    }
    void Tick(){
        if(GetTickCount64()>deadline){
            std::cerr<<"dock settings timeout phase="<<phase<<" snapshots="<<snapshots<<" savedOff="<<savedOff
                <<" savedOn="<<savedOn<<" manager="<<app->ManagerHandle()<<" showRunning="<<showRunning<<'\n';
            Check(false,"real Dock settings lifecycle finishes before deadline");app->Exit();return;
        }
        if(summonOnly){
            if(app->ManagerReady()&&summonFinished){
                const auto stored=Read(preferences);
                Check(stored.is_object()&&!stored.value("summonEnabled",true)&&
                    stored.value("summonMode",std::string{})=="edge"&&stored.value("summonShortcutCode",1)==0,
                    "mode is persisted after hiding the controls and the shortcut is untouched");
                phase=3;app->Exit();
            }
            return;
        }
        if(phase==0&&app->ManagerReady()&&savedOff){
            Check(initialDefault,"legacy preferences reach WebView with running area enabled by default");
            Check(enabled&&!showRunning&&controlCenter&&pinnedCount==pinned.size(),
                  "real settings click updates native state while retaining fixed controls");
            // Two pins, fixed Lume, launchpad, Start, separator and 8 expanded control items;
            // running apps, duplicate running Lume and their separator disappear.
            Check(visibleItems==pinned.size()+4+dock::ControlItemCount,"native Dock hides its running section and retains the expanded controls");
            dock=DockWindow();Check(dock&&IsWindow(dock),"Dock window remains alive with running area hidden");
            CheckStored(false);
            phase=1;app->CloseManager();closedAt=GetTickCount64();
        }else if(phase==1&&!app->ManagerHandle()&&GetTickCount64()-closedAt>1100){
            Check(dock&&IsWindow(dock),"closing settings preserves the running Dock session");
            phase=2;app->Open(shell::ManagerPage::Dock);
        }else if(phase==2&&app->ManagerReady()&&savedOn){
            Check(reopenedDisabled,"reopened real WebView receives the persisted disabled setting before the next click");
            Check(showRunning&&enabled&&controlCenter&&pinnedCount==pinned.size(),
                  "reopened settings switch restores the native running area");
            Check(visibleItems>pinned.size()+4+dock::ControlItemCount,"manager's running Lume entry returns when running area is enabled");
            Check(DockWindow()==dock,"settings reopen and toggle reuse the same native Dock window");
            CheckStored(true);
            Check(!app->ClockRunning()&&!app->CalendarRunning(),"Dock settings do not enable unrelated widgets");
            phase=3;app->Exit();
        }
    }
};
Probe* current=nullptr;
void CALLBACK Tick(HWND,UINT,UINT_PTR,DWORD){if(current)current->Tick();}

shell::DesktopApplicationOptions OptionsFor(const std::filesystem::path& root) {
    shell::DesktopApplicationOptions options;
    options.verification = true;
    options.clockPreferencesPath = (root / L"clock.json").u8string();
    options.calendarPreferencesPath = (root / L"calendar.json").u8string();
    options.performancePreferencesPath = (root / L"performance.json").u8string();
    options.spectrumPreferencesPath = (root / L"spectrum.json").u8string();
    options.almanacPreferencesPath = (root / L"almanac.json").u8string();
    options.weatherPreferencesPath = (root / L"weather.json").u8string();
    options.todayTodoPreferencesPath = (root / L"today-todo.json").u8string();
    options.dynamicIslandPreferencesPath = (root / L"island.json").u8string();
    options.organizerPreferencesPath = (root / L"organizer.json").u8string();
    options.desktopIconsPreferencesPath = (root / L"desktop-icons.json").u8string();
    options.minimizePreferencesPath = (root / L"minimize.json").u8string();
    options.diagnosticsPath = (root / L"diagnostics.json").u8string();
    options.applicationSettings.preferencesPath = (root / L"application-settings.json").u8string();
    options.wallpaperOptions.root = (root / L"wallpaper").u8string();
    options.radial.preferencesPath = (root / L"radial.json").u8string();
    options.radialVisible = options.notesVisible = options.minimizeVisible = false;
    options.dock.preferencesPath = (root / L"dock.json").u8string();
    return options;
}

struct AppearanceSetting {
    const char* key;
    const char* control;
    int value;
};
constexpr std::array appearanceSettings{
    AppearanceSetting{"iconScale", "dock-icon-scale", 60},
    AppearanceSetting{"iconSpacing", "dock-icon-spacing", 55},
    AppearanceSetting{"controlIconScale", "dock-control-icon-scale", 91},
    AppearanceSetting{"controlIconSpacing", "dock-control-icon-spacing", 39},
};

bool HasAppearance(const nlohmann::json& state) {
    if (!state.is_object()) return false;
    for (const auto& setting : appearanceSettings) {
        const auto it = state.find(setting.key);
        if (it == state.end() || !it->is_number_integer() || *it != setting.value) return false;
    }
    return true;
}

std::wstring AppearanceScript(bool write) {
    auto controls = nlohmann::json::array();
    for (const auto& setting : appearanceSettings) controls.push_back({setting.control, setting.value});
    const auto args = controls.dump();
    return std::wstring(LR"JS(((write, controls) => {
      const requested = new Set();
      const timer = setInterval(() => {
        for (const [id, value] of controls) {
          const input = document.getElementById(id);
          const number = document.getElementById(`${id}-number`);
          if (!input || !number || input.disabled || input.getAttribute('aria-disabled') === 'true') return;
          if (input.dataset.confirmed === String(value) && input.valueAsNumber === value && number.valueAsNumber === value) continue;
          if (write && !requested.has(id)) {
            requested.add(id);
            number.value = String(value);
            number.dispatchEvent(new Event('change', {bubbles: true}));
          }
          return;
        }
        clearInterval(timer);
        // A read-only request signals that the page displayed every confirmed value.
        chrome.webview.postMessage('v1|performance|resource-snapshot');
      }, 40);
      window.addEventListener('beforeunload', () => clearInterval(timer), {once: true});
    })()JS") + (write ? L"true, " : L"false, ") + std::wstring(args.begin(), args.end()) + L");";
}

struct AppearanceProbe {
    shell::DesktopApplication* app = nullptr;
    ULONGLONG deadline = 0;
    std::size_t saved = 0;
    bool loaded = false;
    bool displayed = false;

    void Message(const std::wstring& text) {
        const auto state = nlohmann::json::parse(text, nullptr, false);
        if (!state.is_object()) return;
        const auto type = state.value("type", std::string{});
        if (type == "resource-snapshot") displayed = true;
        if (type != "dock-state") return;
        if (state.value("saved", false)) ++saved;
        if (state.value("loadStatus", std::string{}) == "loaded" &&
            state.value("running", false) && state.value("error", std::string{}).empty() && HasAppearance(state)) {
            loaded = true;
        }
    }
};
AppearanceProbe* appearanceProbe = nullptr;
void CALLBACK AppearanceTick(HWND, UINT, UINT_PTR, DWORD) {
    if (appearanceProbe && ((appearanceProbe->loaded && appearanceProbe->displayed) ||
        GetTickCount64() > appearanceProbe->deadline)) appearanceProbe->app->Exit();
}

int AppearancePersistence(const std::filesystem::path& root) {
    const auto preferences = root / L"dock.json";
    dock::Preferences seed;
    seed.enabled = seed.fixed = seed.transparent = true;
    seed.showRunning = false;
    std::string encoded;
    if (!dock::Encode(seed, encoded)) return 1;
    {
        std::ofstream output(preferences, std::ios::binary);
        if (!(output << encoded)) return 1;
    }

    // Destroy the native application and all its sessions before reconstructing
    // from the same preferences, as a tray-only startup does after signing in.
    for (bool write : {true, false}) {
        const auto before = Read(preferences);
        AppearanceProbe probe;
        auto options = OptionsFor(root);
        options.startHidden = true;
        options.readyScript = AppearanceScript(write);
        options.onMessage = [&](const auto& text) { probe.Message(text); };
        shell::DesktopApplication app(GetModuleHandleW(nullptr), std::move(options));
        probe.app = &app;
        probe.deadline = GetTickCount64() + 20000;
        appearanceProbe = &probe;
        app.Open(shell::ManagerPage::Dock);
        const auto timer = SetTimer(nullptr, 0, 40, AppearanceTick);
        if (!timer) return 1;
        const auto result = app.Run();
        KillTimer(nullptr, timer);
        appearanceProbe = nullptr;
        Check(result == 0 && probe.loaded && probe.displayed,
              write ? "real Dock settings acknowledge and show all four appearance changes"
                    : "native startup restores the saved appearance and the WebView displays it");
        Check(probe.saved == (write ? appearanceSettings.size() : 0),
              "appearance settings are saved once per edit and never rewritten by startup");
        const auto stored = Read(preferences);
        Check(HasAppearance(stored), "main Dock settings file stores all four appearance values as integers");
        if (!write) Check(stored == before, "startup preserves the saved Dock appearance file");
        Check(!DockWindow() && !app.ManagerHandle(), "application exit releases Dock and manager windows");
        if (!passed) return 1;
    }
    std::cout << "PASS real Dock appearance controls survive native application restart\n";
    return 0;
}
}

int main(int argc,char** argv){
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    wchar_t executable[32768]{};GetModuleFileNameW(nullptr,executable,32768);
    const auto root=std::filesystem::path(executable).parent_path()/L"verification"/L"desktop-dock-settings"/
        std::to_wstring(GetCurrentProcessId());
    std::filesystem::create_directories(root);
    if (argc == 2 && std::strcmp(argv[1], "--appearance-persistence") == 0) return AppearancePersistence(root);
    Probe probe;probe.preferences=root/L"dock.json";
    probe.summonOnly=argc==2&&std::strcmp(argv[1],"--summon-only")==0;
    probe.pinned={"C:\\LumeDockSettingsFixture\\first.exe","C:\\LumeDockSettingsFixture\\second.exe"};
    dock::Preferences seed;seed.enabled=seed.transparent=true;seed.pinned=probe.pinned;
    seed.controlCenter=seed.lumeVisible=true;
    if(probe.summonOnly)seed.summonShortcutCode=0;
    std::string encoded;
    Check(dock::Encode(seed,encoded),"encode isolated Dock preferences");
    auto legacy=nlohmann::json::parse(encoded);legacy.erase("showRunning");legacy.erase("runningPreview");
    {std::ofstream output(probe.preferences,std::ios::binary);output<<legacy.dump();}
    auto options = OptionsFor(root);
    options.onMessage=[&](const auto& text){probe.Message(text);};
    options.readyScript=probe.summonOnly?LR"JS((()=>{
      let stage=0;
      const act=()=>{
        const section=document.querySelector('[data-settings-scope="dock"]');
        if(!section)return;
        const settings=section.querySelector('[data-tab="settings"]');
        if(settings&&settings.getAttribute('aria-selected')!=='true'){settings.click();return;}
        const summon=section.querySelector('[data-action="dock-summon-enabled"]');
        const modes=section.querySelector('[data-dock-summon-mode-row]');
        const hint=section.querySelector('[data-dock-summon-edge-hint]');
        const shortcut=section.querySelector('.dock-summon-shortcut-row');
        if(!modes||!hint||!shortcut||!summon||summon.disabled||summon.getAttribute('aria-disabled')==='true')return;
        if(stage===0&&summon.getAttribute('aria-checked')==='false'&&modes.hidden&&hint.hidden&&shortcut.hidden){
          stage=1;summon.click();return;
        }
        const edge=modes.querySelector('[data-dock-summon-mode="edge"]');
        if(!edge||modes.hidden||edge.disabled||edge.getAttribute('aria-disabled')==='true')return;
        if(stage===1){
          const key=modes.querySelector('[data-dock-summon-mode="shortcut"]');
          if(key?.getAttribute('aria-pressed')==='true'&&!shortcut.hidden&&hint.hidden){
            stage=2;edge.click();
          }
          return;
        }
        if(stage===2&&edge.getAttribute('aria-pressed')==='true'&&!hint.hidden&&shortcut.hidden){
          stage=3;summon.click();
        }
      };
      const timer=setInterval(act,40);
      window.addEventListener('beforeunload',()=>clearInterval(timer),{once:true});
    })();)JS":LR"JS((()=>{
      let clicked=false,requestedPreview=false,requestedAnimation=false,requestedDuration=false,requestedClose=false;
      const act=()=>{
        if(clicked)return;
        const section=document.querySelector('[data-settings-scope="dock"]');
        if(!section)return;
        const settings=section.querySelector('[data-tab="settings"]');
        if(settings&&settings.getAttribute('aria-selected')!=='true'){settings.click();return;}
        const toggle=section.querySelector('[data-action="dock-show-running"]');
        if(!toggle||toggle.disabled||toggle.getAttribute('aria-disabled')==='true')return;
        if(toggle.getAttribute('aria-checked')==='true'){
          const motion=section.querySelector('[data-action="dock-animation"]');
          if(motion.getAttribute('aria-checked')!=='true'){
            if(!requestedAnimation){requestedAnimation=true;motion.click();}
            return;
          }
          const duration=section.querySelector('#dock-animation-duration');
          if(duration.dataset.confirmed!=='580'){
            if(!requestedDuration){requestedDuration=true;duration.value=580;duration.dispatchEvent(new Event('change',{bubbles:true}));}
            return;
          }
          const close=section.querySelector('[data-action="dock-animateClose"]');
          if(close.getAttribute('aria-checked')!=='false'){
            if(!requestedClose){requestedClose=true;close.click();}
            return;
          }
          const preview=section.querySelector('[data-dock-running-preview="true"]');
          if(!preview||preview.disabled||preview.getAttribute('aria-disabled')==='true')return;
          if(preview.getAttribute('aria-pressed')!=='true'){
            if(!requestedPreview){requestedPreview=true;preview.click();}
            return;
          }
        }
        // First visit changes the native default true to false; the recreated
        // WebView must read persisted false and changes it back to true.
        clicked=true;toggle.click();
      };
      const observer=new MutationObserver(act);
      observer.observe(document.querySelector('#content'),{subtree:true,attributes:true,childList:true});
      act();
      window.addEventListener('beforeunload',()=>observer.disconnect(),{once:true});
    })();)JS";
    shell::DesktopApplication app(GetModuleHandleW(nullptr),std::move(options));
    probe.app=&app;probe.deadline=GetTickCount64()+35000;current=&probe;
    app.Open(shell::ManagerPage::Dock);
    const auto timer=SetTimer(nullptr,0,40,Tick);Check(timer!=0,"create Dock lifecycle driver");
    if(!timer)return 1;
    const auto result=app.Run();KillTimer(nullptr,timer);current=nullptr;
    if(probe.summonOnly){
        Check(result==0&&probe.phase==3&&probe.summonFinished,"summon mode and conditional controls round-trip through real WebView");
        Check(!DockWindow()&&!app.ManagerHandle(),"application exit releases Dock and manager windows");
        return passed?0:1;
    }
    Check(result==0&&probe.phase==3&&probe.savedOff==1&&probe.savedOn==1,
          "two real settings visits each send one successful running-area change");
    Check(!DockWindow()&&!app.ManagerHandle(),"application exit releases Dock and manager windows");
    std::cout<<(passed?"PASS":"FAIL")<<" real Dock settings bridge, persistence, fixed items and manager reopen\n";
    return passed?0:1;
}
