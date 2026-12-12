#include "apps/shell/organizer_session.h"
#include "platform/windows/organizer/organizer_storage.h"
#include "platform/windows/organizer/organizer_text.h"
#include "platform/windows/organizer/organizer_view.h"
#include "vendor/nlohmann/json.hpp"
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <stdexcept>
#include <thread>

using namespace lume;
using namespace lume::platform::windows;
namespace fs=std::filesystem;
namespace {
void Check(bool value,const char* why){if(!value)throw std::runtime_error(why);}
constexpr const char* Box="9f415215-0066-4383-8de9-9fdaa6788229";
constexpr const char* LegacyId="e99a54ac-a7f3-43d2-853e-1a55aeeaad01";
struct Settings:settings::IFileStore {
    std::map<std::string,std::string> data;
    bool failWrites=false;
    bool Read(const std::string& name,std::string& out)const override{
        const auto found=data.find(name);if(found==data.end())return false;out=found->second;return true;
    }
    bool Exists(const std::string& name)const override{return data.count(name)!=0;}
    bool Write(const std::string& name,const std::string& value)override{if(failWrites)return false;data[name]=value;return true;}
    bool Rename(const std::string& from,const std::string& to)override{
        if(failWrites||!Exists(from))return false;
        data[to]=data.at(from);data.erase(from);return true;
    }
    bool Remove(const std::string& name)override{data.erase(name);return true;}
};
void Write(const fs::path& path,const char* value){
    std::ofstream file(path,std::ios::binary);file<<value;Check(file.good(),"write fixture file");
}
std::string Read(const fs::path& path){
    std::ifstream file(path,std::ios::binary);Check(file.good(),"open expected fixture file");
    return std::string(std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>());
}
void Shortcut(const fs::path& path,const fs::path& to){
    Microsoft::WRL::ComPtr<IShellLinkW> link;
    Microsoft::WRL::ComPtr<IPersistFile> persist;
    Check(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link)))&&
        SUCCEEDED(link->SetPath(to.c_str()))&&SUCCEEDED(link.As(&persist))&&SUCCEEDED(persist->Save(path.c_str(),TRUE)),
        "create real shortcut to a private test document");
}
std::string Id(const shell::OrganizerSession& session,const std::string& box,const fs::path& path){
    const auto* collection=organizer::Find(session.Snapshot(),box);
    Check(collection!=nullptr,"expected collection exists");
    const auto key=OrganizerPathKey(path.u8string());
    for(const auto& item:collection->items)if(OrganizerPathKey(item.path)==key)return item.id;
    throw std::runtime_error("file and organizer item disagree");
}
void DropFromExplorer(HWND window,const fs::path& path){
    using Microsoft::WRL::ComPtr;
    ComPtr<IDropTarget> receiver(reinterpret_cast<IDropTarget*>(GetPropW(window,L"OleDropTargetInterface")));
    Check(receiver!=nullptr,"the real window registered its OLE drop target");
    PIDLIST_ABSOLUTE item=nullptr;
    Check(SUCCEEDED(SHParseDisplayName(path.c_str(),nullptr,&item,0,nullptr))&&item,"create Explorer item identifier");
    PCIDLIST_ABSOLUTE ids[]{item};
    ComPtr<IShellItemArray> items;ComPtr<IDataObject> data;
    const HRESULT hr=SHCreateShellItemArrayFromIDLists(1,ids,&items);
    CoTaskMemFree(item);
    Check(SUCCEEDED(hr)&&SUCCEEDED(items->BindToHandler(nullptr,BHID_DataObject,IID_PPV_ARGS(&data))),
        "build a Shell file drag without sending mouse input");
    POINT p{20,120};Check(ClientToScreen(window,&p)!=FALSE,"locate the test box");
    DWORD effect=DROPEFFECT_COPY|DROPEFFECT_MOVE|DROPEFFECT_LINK;
    Check(SUCCEEDED(receiver->Drop(data.Get(),0,{p.x,p.y},&effect))&&effect!=DROPEFFECT_NONE,
        "Explorer file payload is accepted by the production drop target");
}
LPARAM SoleCell(shell::OrganizerSession& session,const std::string& box){
    const auto window=session.Handle(box);
    const auto* collection=organizer::Find(session.Snapshot(),box);
    Check(window&&collection&&collection->items.size()==1,"one physical target in the standalone window");
    RECT rect{};Check(GetClientRect(window,&rect)!=FALSE,"private organizer window dimensions");
    const int dpi=static_cast<int>(GetDpiForWindow(window));
    Check(dpi>0,"private window DPI");
    const float scale=96.f/static_cast<float>(dpi);
    const auto layout=LayoutOrganizer(static_cast<float>(rect.right)*scale,static_cast<float>(rect.bottom)*scale,*collection);
    Check(!layout.cells.empty(),"stored item has a clickable cell");
    const auto cell=layout.cells.front().bounds;
    return MAKELPARAM(MulDiv(static_cast<int>(cell.x+cell.width/2),dpi,96),
                      MulDiv(static_cast<int>(cell.y+cell.height/2),dpi,96));
}
organizer::DesktopSnapshot Scan(const fs::path& personal,const fs::path& common){
    organizer::DesktopSnapshot snapshot;snapshot.complete=true;
    unsigned index=0;
    for(const auto& root:{personal,common})for(const auto& file:fs::directory_iterator(root)){
        const auto path=file.path();const auto kind=file.is_directory()?organizer::ItemKind::Folder:
            path.extension()==L".lnk"?organizer::ItemKind::Shortcut:organizer::ItemKind::File;
        const auto uid=std::string("4bae2d78-5f4f-4c8f-9555-")+std::to_string(100000000000ULL+index++);
        snapshot.entries.push_back({{uid,path.u8string(),organizer::DisplayName(path.u8string(),kind),kind,true},
            false,file.is_directory(),path.extension().u8string()});
    }
    return snapshot;
}

void Scenario(const fs::path& fixture){
    const auto personal=fixture/L"Personal",common=fixture/L"Public",external=fixture/L"Outside";
    for(const auto& folder:{personal,common,external})fs::create_directory(folder);
    const std::vector<std::wstring> roots{personal.wstring(),common.wstring()};
    const auto storage=std::make_shared<OrganizerStorage>(fixture/L"Boxes",personal,common);
    const auto legacy=personal/L"legacy.txt",shared=common/L"shared.txt",outside=external/L"outside.txt";
    const auto original=personal/L"note.txt",shortcut=personal/L"app.lnk",target=external/L"app-target.txt";
    const auto folder=personal/L"Nested";
    Write(legacy,"existing desktop reference");Write(original,"personal original");Write(shared,"shared original");
    Write(outside,"external original");Write(target,"shortcut target");Shortcut(shortcut,target);
    fs::create_directory(folder);Write(folder/L"child.txt","nested payload");
    const auto linkBytes=Read(shortcut);
    Settings settings;
    auto seed=organizer::DesktopDefaults();
    Check(organizer::CreateCollection(seed,Box,"Physical box")==organizer::Change::Changed,"seed standalone box");
    for(auto& collection:seed.collections){collection.transparent=true;collection.frosted=false;}
    seed.collections.front().items.push_back({LegacyId,legacy.u8string(),"legacy.txt",organizer::ItemKind::File,true});
    seed.newEntries.seeded=true;seed.newEntries.enabled=true;
    seed.rules.push_back({"d1448c2f-8d78-45fd-a6e0-d5ba52aae01f","Text documents",Box,true,{}, {".txt"}});
    Check(organizer::Encode(seed,settings.data["organizer.json"]),"create legacy config with automatic references");
    const auto defaultFolder=storage->Folder("default"),boxFolder=storage->Folder(Box);
    std::wstring opened;
    const auto launch=[&](HWND,const std::wstring& path){opened=path;return true;};
    {
        shell::OrganizerSession session(GetModuleHandleW(nullptr),"organizer.json",{},[]{},&settings,launch,
            [](HWND,const std::vector<std::wstring>&){return false;},true,roots,storage);
        session.SetDesktopProbeForTest([](POINT){return true;});
        Check(session.Restore(),"restore legacy organizer on isolated desktop");
        session.SynchronizeDesktop(Scan(personal,common));
        Check(!session.Snapshot().collectNewFiles&&Read(legacy)=="existing desktop reference"&&
            !fs::exists(defaultFolder/legacy.filename())&&Read(original)=="personal original",
            "upgrade and first complete desktop scan leave original files in place");
        DropFromExplorer(session.Handle(Box),original);
        Check(!fs::exists(original)&&
            Read(boxFolder/original.filename())=="personal original","drop moves original into its box directory");
        const auto window=session.Handle(Box);const auto point=SoleCell(session,Box);
        SendMessageW(window,WM_LBUTTONDOWN,MK_LBUTTON,point);SendMessageW(window,WM_LBUTTONUP,0,point);
        SendMessageW(window,WM_KEYDOWN,VK_RETURN,0);
        Check(OrganizerPathKey(OrganizerUtf8(opened))==OrganizerPathKey((boxFolder/original.filename()).u8string()),
            "opening an icon uses the file inside the actual box");
        const auto desktopPoint=MAKELPARAM(-1000,-1000);
        SendMessageW(window,WM_LBUTTONDOWN,MK_LBUTTON,point);
        SendMessageW(window,WM_MOUSEMOVE,MK_LBUTTON,desktopPoint);
        SendMessageW(window,WM_LBUTTONUP,0,desktopPoint);
        Check(Read(original)=="personal original"&&!fs::exists(boxFolder/original.filename()),
            "dragging a stored item out of its window to the desktop returns the real file");
        DropFromExplorer(window,original);
        Check(session.AddPaths(Box,{shared.u8string(),outside.u8string(),shortcut.u8string(),folder.u8string()})&&
            !fs::exists(shared)&&!fs::exists(outside)&&!fs::exists(shortcut)&&!fs::exists(folder)&&
            Read(boxFolder/folder.filename()/L"child.txt")=="nested payload"&&
            Read(boxFolder/shortcut.filename())==linkBytes&&Read(target)=="shortcut target",
            "batch drop moves real files, an entire directory, and only the shortcut itself");
        const auto rollback=personal/L"rollback.txt";Write(rollback,"must survive");
        settings.failWrites=true;
        const auto saved=settings.data.at("organizer.json");
        const bool accepted=session.AddPaths(Box,{rollback.u8string()});
        settings.failWrites=false;
        Check(!accepted&&settings.data.at("organizer.json")==saved&&Read(rollback)=="must survive"&&
            !fs::exists(boxFolder/rollback.filename()),"a settings write failure rolls back the physical move");
        const nlohmann::json command={{"version",1},{"scope","organizer"},{"action","move-items"},
            {"targetCollectionId","default"},{"itemIds",nlohmann::json::array({Id(session,Box,boxFolder/shared.filename())})}};
        const auto reply=session.HandleCommand(OrganizerWide(command.dump()));
        Check(reply&&Read(defaultFolder/shared.filename())=="shared original"&&!fs::exists(boxFolder/shared.filename()),
            "moving between boxes changes the true containing directory");
        Check(Read(legacy)=="existing desktop reference","other explicit moves never migrate legacy references");
        session.Shutdown();
    }
    // The user can also edit this directory in Explorer while Lume is stopped.
    const auto externalAddition=boxFolder/L"added-in-explorer.txt";Write(externalAddition,"from explorer");
    {
        const auto restartedStorage=std::make_shared<OrganizerStorage>(fixture/L"Boxes",personal,common);
        shell::OrganizerSession session(GetModuleHandleW(nullptr),"organizer.json",{},[]{},&settings,launch,{},true,roots,restartedStorage);
        Check(session.Restore(),"restart with the same config and ordinary box directories");
        session.SynchronizeDesktop(Scan(personal,common));
        Check(!Id(session,Box,externalAddition).empty()&&!Id(session,Box,boxFolder/original.filename()).empty()&&
            !Id(session,"default",defaultFolder/shared.filename()).empty(),
            "files on disk and config agree after restart, including an independently added file");
        const auto returnOne=[&](const std::string& box,const fs::path& stored){
            return session.ReturnItemsToDesktop(box,{Id(session,box,stored)});
        };
        Check(returnOne("default",defaultFolder/shared.filename())&&Read(shared)=="shared original"&&
            !fs::exists(personal/shared.filename()),"return of a public desktop item preserves the public destination across boxes and restart");
        Write(personal/outside.filename(),"desktop file with the same name");
        Check(returnOne(Box,boxFolder/outside.filename())&&Read(personal/L"outside (2).txt")=="external original"&&
            Read(personal/outside.filename())=="desktop file with the same name"&&!fs::exists(outside),
            "return from a non-desktop source preserves both files on the personal desktop after a name collision");
        Check(returnOne(Box,boxFolder/folder.filename())&&Read(folder/L"child.txt")=="nested payload",
            "return restores an entire directory with its original contents");
        Check(returnOne(Box,boxFolder/shortcut.filename())&&Read(shortcut)==linkBytes&&Read(target)=="shortcut target",
            "return moves the shortcut back and leaves its target alone");
        session.HandlePage(ui::PageCommand::OrganizerCollectNewOn);
        session.SynchronizeDesktop(Scan(personal,common));
        Check(session.Snapshot().collectNewFiles&&Read(legacy)=="existing desktop reference","only explicit opt-in enables automatic moves");
        Check(returnOne(Box,boxFolder/original.filename()),"return file while auto-collect is enabled");
        const auto arrival=personal/L"arrival.txt",publicArrival=common/L"public-arrival.txt";
        const auto unmatched=personal/L"unmatched.bin";
        Write(arrival,"new personal file");Write(publicArrival,"new shared file");Write(unmatched,"unmatched personal file");
        session.SynchronizeDesktop(Scan(personal,common));
        Check(Read(original)=="personal original"&&Read(publicArrival)=="new shared file"&&!fs::exists(arrival),
            "collect only new personal files, excluding a just-returned item and new public entries");
        Check(Read(boxFolder/arrival.filename())=="new personal file","the saved classification rule selects the real box");
        const auto inbox=session.Snapshot().newEntries.collection;
        Check(!inbox.empty()&&inbox!=Box&&!fs::exists(unmatched)&&Read(storage->Folder(inbox)/unmatched.filename())=="unmatched personal file",
            "an unmatched arrival goes into the new entries box");
        const nlohmann::json migrate={{"version",1},{"scope","organizer"},{"action","move-items"},{"targetCollectionId","default"},
            {"itemIds",nlohmann::json::array({LegacyId})}};
        Check(session.HandleCommand(OrganizerWide(migrate.dump()))&&!fs::exists(legacy)&&
            Read(defaultFolder/legacy.filename())=="existing desktop reference","explicitly selecting one legacy item moves exactly that file");
        session.Shutdown();
    }
}
}
int main(){
    const auto unique=std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
    const auto desktop=CreateDesktopW((L"LumePhysicalTest-"+unique).c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
    if(!desktop)return 1;
    const auto fixture=fs::temp_directory_path()/(L"lume-organizer-files-"+unique);
    int result=1;
    std::thread thread([&]{
        try{
            Check(SetThreadDesktop(desktop)!=FALSE,"bind non-input desktop");
            Check(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)),"initialize isolated STA");
            struct Com {~Com(){CoUninitialize();}} com;
            Check(fs::create_directory(fixture),"unique temporary fixture");
            Scenario(fixture);fs::remove_all(fixture);result=0;
        }catch(const std::exception& ex){std::cerr<<"FAIL: "<<ex.what()<<'\n';}
    });
    thread.join();CloseDesktop(desktop);
    if(!result)std::cout<<"PASS physical organizer session on isolated Windows desktop\n";
    return result;
}
