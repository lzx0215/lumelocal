#include "platform/windows/organizer/organizer_storage.h"
#include <windows.h>
#include <objbase.h>
#include <winioctl.h>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace fs=std::filesystem;
using lume::platform::windows::OrganizerStorage;
namespace {
void Check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
void Write(const fs::path& path,const std::string& data){std::ofstream out(path,std::ios::binary);out<<data;Check(out.good(),"write fixture");}
std::string Read(const fs::path& path){std::ifstream in(path,std::ios::binary);return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};}
// A junction in the private fixture does not need the symbolic-link privilege.
bool Junction(const fs::path& link,const fs::path& target){
    fs::create_directory(link);
    const auto h=CreateFileW(link.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,
                             FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    if(h==INVALID_HANDLE_VALUE)return false;
    const auto sub=L"\\??\\"+target.wstring(),print=target.wstring();
    struct Data{DWORD tag;WORD size,reserved,subOffset,subBytes,printOffset,printBytes;};
    const auto len=(sub.size()+print.size()+2)*sizeof(wchar_t);
    std::vector<unsigned char> bytes(sizeof(Data)+len);
    Data data{IO_REPARSE_TAG_MOUNT_POINT,static_cast<WORD>(8+len),0,0,static_cast<WORD>(sub.size()*2),
              static_cast<WORD>((sub.size()+1)*2),static_cast<WORD>(print.size()*2)};
    std::memcpy(bytes.data(),&data,sizeof(data));
    std::memcpy(bytes.data()+sizeof(data),sub.c_str(),(sub.size()+1)*2);
    std::memcpy(bytes.data()+sizeof(data)+(sub.size()+1)*2,print.c_str(),(print.size()+1)*2);
    DWORD returned{};const bool ok=DeviceIoControl(h,FSCTL_SET_REPARSE_POINT,bytes.data(),static_cast<DWORD>(bytes.size()),
                                                  nullptr,0,&returned,nullptr)!=FALSE;
    CloseHandle(h);return ok;
}
void Scenario(const fs::path& temp){
    const auto home=temp/L"Private",shared=temp/L"Public",other=temp/L"Outside",root=temp/L"storage";
    for(const auto& p:{home,shared,other})fs::create_directories(p);
    OrganizerStorage s(root,home,shared);std::error_code ec;
    Check(s.Scan("A",ec).empty()&&!ec&&!fs::exists(root),"empty missing box is a read-only scan");
    Check(s.Folder("../A").empty()&&s.Folder("CON").empty()&&s.Folder(".origins").empty(),"invalid box names");
    Check(!s.Store("A",home/L".."/L"Outside"/L"x").ok&&!s.Store("A",home).ok,"reject traversal and desktop directory itself");
    const auto filename=L"共享 资料.lnk";Write(home/filename,"personal-link");Write(shared/filename,"public-link");
    auto a=s.Store("A",home/filename),b=s.Store("A",shared/filename);
    if(!a.ok||!b.ok)std::cerr<<"store errors: "<<a.error.value()<<", "<<b.error.value()<<"\n";
    Check(a.ok&&b.ok&&a.changed&&b.changed&&a.to!=b.to&&
          !fs::exists(home/filename)&&!fs::exists(shared/filename),"two same-named desktop entries moved");
    Check(Read(a.to)=="personal-link"&&Read(b.to)=="public-link","shortcut bytes unchanged; no overwritten target");
    auto snapshot=s.Scan("A",ec);Check(!ec&&snapshot.size()==2,"box contents come from its real directory");
    Check(s.CollectionOf(b.to)=="A"&&s.CollectionOf(root/"A"/"now-missing")=="A"&&
          !s.CollectionOf(root/"A"/"nested"/"item"),"ownership matches only immediate children");
    Check(!s.Store("A",root).ok&&!s.Store("B",s.Folder("A")).ok,"never nest storage or a box inside another box");
    auto same=s.Store("A",a.to);Check(same.ok&&!same.changed&&same.to==a.to,"already in same box");
    auto switched=s.Store("B",b.to);Check(switched.ok&&Read(switched.to)=="public-link","real move between boxes");
    OrganizerStorage restarted(root,home,shared);
    auto restored=restarted.Restore("B",switched.to);
    Check(restored.ok&&restored.to==shared/filename&&Read(restored.to)=="public-link","public origin and original filename survive restart");
    Check(restarted.Undo(restored,ec)&&fs::exists(switched.to)&&!fs::exists(restored.to),"roll back model save failure after return");
    fs::rename(switched.to,s.Folder("B")/"renamed.lnk");
    auto renamed=restarted.Restore("B",s.Folder("B")/"renamed.lnk");
    Check(renamed.ok&&renamed.to==shared/"renamed.lnk","external rename preserves public origin and new name");
    Write(home/filename,"new occupant");auto returned=s.Restore("A",a.to);
    Check(returned.ok&&returned.to!=home/filename&&Read(returned.to)=="personal-link"&&Read(home/filename)=="new occupant",
          "return cannot overwrite a new desktop file");
    fs::create_directory(other/"folder");Write(other/"folder"/"inner","payload");
    auto folder=s.Store("A",other/"folder");Check(folder.ok&&Read(folder.to/"inner")=="payload","folder and its contents moved together");
    auto released=s.Restore("A",folder.to);Check(released.ok&&released.to==home/"folder","external source is released to personal desktop");
    Write(other/"rollback.txt","payload");auto rollback=s.Store("A",other/"rollback.txt");
    Write(other/"rollback.txt","replacement");
    Check(!s.Undo(rollback,ec)&&Read(other/"rollback.txt")=="replacement"&&Read(rollback.to)=="payload","rollback collision preserves both");
    fs::remove(other/"rollback.txt");Check(s.Undo(rollback,ec)&&Read(other/"rollback.txt")=="payload","exact rollback goes to the external source");
    auto again=s.Store("A",other/"rollback.txt");fs::rename(again.to,other/"real");Write(again.to,"different file");
    Check(!s.Undo(again,ec)&&Read(again.to)=="different file","file identity checked before rollback");
    Write(s.Folder("A")/"manual.txt","manual");snapshot=s.Scan("A",ec);
    Check(!ec&&std::find(snapshot.begin(),snapshot.end(),s.Folder("A")/"manual.txt")!=snapshot.end(),"externally added box item visible");
    auto manual=s.Restore("A",s.Folder("A")/"manual.txt");
    Check(manual.ok&&manual.to==home/"manual.txt","external item has a safe personal destination");
    Check(!s.Restore("A",other/"real").ok,"cannot restore arbitrary external file");
    Write(other/"link-target.txt","still outside");const auto link=root/"links";
    Check(Junction(link,other),"create temporary directory junction");
    Check(!s.Store("A",link/"link-target.txt").ok&&!s.Store("links",other/"link-target.txt").ok&&
          !s.Restore("links",link/"link-target.txt").ok&&!s.EnsureFolder("links",ec)&&ec,"reject reparse-point ancestors and box targets");
    Check(Read(other/"link-target.txt")=="still outside","junction target never modified");
    fs::remove(link);
    // Some machines have a redirected TEMP on D: and a local per-user Temp on
    // C:. Use only a newly created private directory if a second volume exists.
    wchar_t local[32768]{};const DWORD len=GetEnvironmentVariableW(L"LOCALAPPDATA",local,32768);
    if(len && len<32768){
        const auto secondary=fs::path(local)/L"Temp";
        if(CompareStringOrdinal(secondary.root_name().c_str(),-1,temp.root_name().c_str(),-1,TRUE)!=CSTR_EQUAL){
            const auto fixture=secondary/temp.filename();ec.clear();
            if(fs::create_directory(fixture,ec)){
                const auto file=fixture/L"cross-volume.txt";Write(file,"source preserved");
                auto denied=s.Store("A",file);
                Check(!denied.ok&&Read(file)=="source preserved"&&!fs::exists(s.Folder("A")/file.filename()),
                      "cross-volume moves fail without deleting source or creating target");
                fs::remove(file);fs::remove(fixture);
                std::cout<<"PASS: cross-volume source preserved\n";
            }
        }
    }
}
}
int main(){
    GUID guid{};if(FAILED(CoCreateGuid(&guid)))return 1;wchar_t id[40]{};StringFromGUID2(guid,id,40);
    const auto temp=fs::temp_directory_path()/(std::wstring(L"lume-organizer-storage-")+id);
    try{fs::create_directory(temp);Scenario(temp);fs::remove_all(temp);}
    catch(const std::exception& ex){std::cerr<<"FAIL: "<<ex.what()<<" (private fixture: "<<temp.u8string()<<")\n";return 1;}
    std::cout<<"PASS: physical organizer storage, name conflicts, origin recovery, rollback and path boundaries\n";
}
