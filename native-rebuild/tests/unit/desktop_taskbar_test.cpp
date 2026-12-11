#include "apps/shell/desktop_application.h"
#include "core/taskbar/taskbar_store.h"
#include "platform/windows/local_settings_file_store.h"
#include "vendor/nlohmann/json.hpp"
#include <atomic>
#include <filesystem>
#include <iostream>

namespace {
using namespace lume;
using namespace platform::windows;
bool passed=true;
void Check(bool value,const char* reason) {
    if(!value){passed=false;std::cerr<<"FAIL: "<<reason<<'\n';}
}
// The real WebView, controller, store and worker run. This explicit private
// system port prevents a page-protocol test from modifying Explorer.
struct Fixture {std::atomic_bool hidden{false},core{false},fullyHidden{false},observedFullHide{false};std::atomic_uint acquired{0},released{0},hideWrites{0};};
class Port final:public taskbar::ITaskbarPort {
public:
    explicit Port(Fixture& fixture):fixture(fixture){}
    taskbar::Error Acquire(bool,taskbar::Mode& mode)override {
        if(!owns){++fixture.acquired;owns=true;}
        mode=taskbar::Mode::Windows11X64;return taskbar::Error::None;
    }
    void Release()override{if(owns){++fixture.released;owns=false;}}
    taskbar::Error ReadAutoHide(bool& value)override{value=fixture.hidden;return taskbar::Error::None;}
    taskbar::Error SetAutoHide(bool value)override{++fixture.hideWrites;fixture.hidden=value;return taskbar::Error::None;}
    taskbar::Error ReadVisibility(std::vector<taskbar::Visibility>& out)override{
        taskbar::Visibility value;value.window=10;value.process=20;value.processCreated=30;
        out={value};return taskbar::Error::None;
    }
    taskbar::Error Hide(const taskbar::Visibility&)override{fixture.fullyHidden=true;fixture.observedFullHide=true;return taskbar::Error::None;}
    taskbar::RestoreResult RestoreVisibility(const taskbar::Visibility&)override{fixture.fullyHidden=false;return taskbar::RestoreResult::Restored;}
    taskbar::Error ReadClassic(std::vector<taskbar::Appearance>&)override{return taskbar::Error::Unsupported;}
    taskbar::Error ApplyBackground(const taskbar::Appearance&,taskbar::BackgroundStyle)override{return taskbar::Error::Unsupported;}
    taskbar::RestoreResult RestoreAppearance(const taskbar::Appearance&)override{return taskbar::RestoreResult::Failed;}
    taskbar::Error StartCore()override{fixture.core=true;return taskbar::Error::None;}
    taskbar::Error RefreshBackground(taskbar::BackgroundStyle)override{return taskbar::Error::None;}
    bool CoreAlive()const override{return fixture.core;}
    taskbar::Error StopCore(bool)override{fixture.core=false;return taskbar::Error::None;}
private:
    Fixture& fixture;
    bool owns=false;
};
struct Probe {
    shell::DesktopApplication* app=nullptr;
    Fixture* fixture=nullptr;
    nlohmann::json latest;
    int stage=0;
    ULONGLONG deadline=0,closedAt=0;
    bool observedApplying=false,observedBackgroundOnly=false;
    void Message(const std::wstring& text) {
        const auto message=nlohmann::json::parse(text.begin(),text.end(),nullptr,false);
        if(message.is_discarded()||message.value("type","")!="taskbar-state")return;
        latest=message;
        observedApplying=observedApplying||message.value("applying",false);
        if(!message.value("applying",true)&&message.value("running",false)&&message.value("transparentTaskbar",false)&&
           !message.value("autoHideTaskbar",true)&&fixture->core&&!fixture->hideWrites)
            observedBackgroundOnly=true;
    }
    void Tick() {
        if(GetTickCount64()>deadline) {
            std::cerr<<"stage="<<stage<<" state="<<latest.dump()<<'\n';
            Check(false,"taskbar WebView integration deadline");app->Exit();return;
        }
        if(!latest.is_object())return;
        const bool settled=!latest.value("applying",true)&&latest.value("error","unknown").empty();
        if(stage==0&&app->ManagerReady()&&settled&&latest.value("enabled",false)&&
           latest.value("running",false)&&!latest.value("transparentTaskbar",true)&&latest.value("autoHideTaskbar",false)) {
            Check(observedApplying&&observedBackgroundOnly,"home background switch never activates the dormant hide setting");
            Check(!fixture->core&&fixture->hidden&&fixture->hideWrites==1&&fixture->observedFullHide&&!fixture->fullyHidden,
                  "home background switch leaves the selected hide behavior and native auto-hide untouched");
            Check(!app->ClockRunning()&&!app->CalendarRunning(),"system feature has no unrelated widget side effects");
            stage=1;closedAt=GetTickCount64();app->CloseManager();
        } else if(stage==1&&!app->ManagerHandle()&&GetTickCount64()-closedAt>800) {
            Check(fixture->acquired>fixture->released,"taskbar ownership survives manager destruction");
            stage=2;app->Open(shell::ManagerPage::Taskbar);
        } else if(stage==2&&app->ManagerReady()&&settled&&!latest.value("enabled",true)&&
                  !latest.value("running",true)&&!latest.value("pendingRecovery",true)) {
            Check(!fixture->core&&!fixture->hidden&&fixture->hideWrites==2&&fixture->acquired==fixture->released,
                  "only the reopened detail page turns auto-hide off and restores system ownership");
            stage=3;app->Exit();
        }
    }
};
Probe* active=nullptr;
void CALLBACK Observe(HWND,UINT,UINT_PTR,DWORD){if(active)active->Tick();}
}
int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    wchar_t executable[32768]{};GetModuleFileNameW(nullptr,executable,32768);
    const auto root=std::filesystem::path(executable).parent_path()/L"desktop-taskbar-artifacts"/
        (std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    std::filesystem::create_directories(root);
    Fixture fixture;Probe probe;probe.fixture=&fixture;
    shell::DesktopApplicationOptions options;
    options.clockPreferencesPath=(root/"clock.json").u8string();
    options.calendarPreferencesPath=(root/"calendar.json").u8string();
    options.taskbarPaths.stateFile=(root/"taskbar.json").u8string();
    LocalSettingsFileStore files;taskbar::RecordStore store(files);
    taskbar::Record dormant;
    dormant.preferences.autoHideTaskbar=true;
    dormant.preferences.hideBehavior=taskbar::HideBehavior::FullyHidden;
    dormant.preferences.backgroundStyle=taskbar::BackgroundStyle::Frosted;
    Check(store.Save(options.taskbarPaths.stateFile,dormant),"seed disabled legacy preferences with both options remembered");
    options.verification=true;
    options.verificationTaskbar=[&](const auto&,const auto&){return std::make_unique<Port>(fixture);};
    options.onMessage=[&](const auto& message){probe.Message(message);};
    options.readyScript=LR"JS((()=>{
      let step=0;
      const ready=el=>el&&!el.disabled&&el.getAttribute('aria-disabled')!=='true';
      const checked=el=>el.getAttribute('aria-checked')==='true';
      const act=()=>{
        const open=document.querySelector('[data-open="taskbar"]');
        const home=open?.closest('.Card')?.querySelector('[role="switch"]');
        const background=document.querySelector('[data-settings-scope="taskbar"] [data-action="taskbar-transparent"]');
        const hide=document.querySelector('[data-action="taskbar-autoHide"]');
        const back=document.querySelector('[data-action="back"]');
        if(step===0){
          if(!ready(background)||!ready(hide)||checked(background))return;
          if(checked(hide)){step=9;hide.click();return;} // Reopened while only hiding is on.
          if(back){step=1;back.click();}return;
        }
        if(step===1&&ready(home)&&!checked(home)){step++;home.click();return;}
        if(step===2&&ready(home)&&checked(home)){step++;open.click();return;}
        if(step===3&&ready(hide)&&!checked(hide)&&checked(background)){step++;hide.click();return;}
        const behavior=document.querySelector('#taskbar-hide-behavior');
        if(step===4&&ready(behavior)&&ready(hide)&&checked(hide)){
          step++;behavior.click();
          document.querySelector('[data-select-owner="taskbar-hide-behavior"][data-select-value="auto-hide"]').click();return;
        }
        if(step===5&&ready(hide)&&checked(hide)){step++;back.click();return;}
        if(step===6&&ready(home)&&checked(home)){step++;home.click();return;}
      };
      const observer=new MutationObserver(act);
      observer.observe(document.querySelector('#content'),{subtree:true,childList:true,attributes:true});
      act();window.addEventListener('beforeunload',()=>observer.disconnect(),{once:true});
    })();)JS";
    shell::DesktopApplication app(GetModuleHandleW(nullptr),std::move(options));
    probe.app=&app;probe.deadline=GetTickCount64()+40000;active=&probe;
    app.Open(shell::ManagerPage::Taskbar);
    const auto timer=SetTimer(nullptr,0,40,Observe);Check(timer!=0,"taskbar integration deadline timer");
    const int result=app.Run();KillTimer(nullptr,timer);active=nullptr;
    Check(result==0&&probe.stage==3&&!app.ManagerHandle(),"taskbar actual manager close and reopen cycle");
    const auto saved=store.Load((root/"taskbar.json").u8string());
    Check(saved.state==taskbar::LoadState::Loaded&&!saved.record.preferences.enabled&&
          !saved.record.preferences.transparentTaskbar&&!saved.record.preferences.autoHideTaskbar&&
          saved.record.preferences.backgroundStyle==taskbar::BackgroundStyle::Frosted&&
          saved.record.preferences.hideBehavior==taskbar::HideBehavior::AutoHide&&
          !taskbar::HasRecovery(saved.record),"acknowledged settings, retained background style and completed recovery persisted");
    Check(!fixture.hidden&&!fixture.core&&fixture.acquired==fixture.released,"private system port restored");
    return passed?0:1;
}
