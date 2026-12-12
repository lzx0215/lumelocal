#include "platform/windows/organizer/organizer_storage.h"
#include "vendor/nlohmann/json.hpp"
#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <cwctype>
#include <memory>

namespace lume::platform::windows {
namespace {
using Path=std::filesystem::path;
using Json=nlohmann::json;
using Error=std::error_code;
struct Close {void operator()(void* p) const {if(p && p!=INVALID_HANDLE_VALUE)CloseHandle(p);}};
using Handle=std::unique_ptr<void,Close>;
using Pins=std::vector<Handle>;
bool Fail(Error& e,DWORD code){e=Error(static_cast<int>(code),std::system_category());return false;}
bool Missing(DWORD e){return e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND;}
bool Equal(const Path& a,const Path& b){
    return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_EQUAL;
}
bool Below(Path child,const Path& base){
    while(!child.empty()){
        if(Equal(child,base))return true;
        auto parent=child.parent_path();if(parent==child)break;child=std::move(parent);
    }
    return false;
}
bool Leaf(const Path& path){
    auto s=path.native();
    if(s.empty()||s.size()>255||s.back()==L' '||s.back()==L'.'||
       s.find_first_of(L"<>:\"/\\|?*")!=s.npos||std::any_of(s.begin(),s.end(),[](wchar_t c){return c<32;}))return false;
    s=s.substr(0,s.find(L'.'));while(!s.empty()&&s.back()==L' ')s.pop_back();
    for(auto& c:s)c=static_cast<wchar_t>(std::towupper(c));
    if(s==L"CON"||s==L"PRN"||s==L"AUX"||s==L"NUL"||s==L"CONIN$"||s==L"CONOUT$")return false;
    return !(s.size()==4&&(s.substr(0,3)==L"LPT"||s.substr(0,3)==L"COM")&&
             ((s[3]>=L'0'&&s[3]<=L'9')||s[3]==L'¹'||s[3]==L'²'||s[3]==L'³'));
}
Path Clean(Path p){
    p.make_preferred();auto& s=p.native();
    if(s.size()<3||s[1]!=L':'||s[2]!=L'\\'||!((s[0]>=L'A'&&s[0]<=L'Z')||(s[0]>=L'a'&&s[0]<=L'z')))return {};
    for(const auto& part:p.relative_path())if(!Leaf(part))return {};
    return p;
}
bool Id(std::string_view id){
    return !id.empty()&&id.size()<=64&&std::all_of(id.begin(),id.end(),[](char c){
        return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_';
    })&&Leaf(Path(std::string(id)));
}
Path Known(REFKNOWNFOLDERID id){
    PWSTR raw=nullptr;Path out;
    if(SUCCEEDED(SHGetKnownFolderPath(id,KF_FLAG_DONT_VERIFY,nullptr,&raw))&&raw)out=raw;
    CoTaskMemFree(raw);return out;
}
Handle Open(const Path& p,DWORD access,DWORD share,DWORD creation=OPEN_EXISTING){
    HANDLE h=CreateFileW(p.c_str(),access,share,nullptr,creation,
                         FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    return Handle(h==INVALID_HANDLE_VALUE?nullptr:h);
}
bool Inspect(HANDLE h,bool directory,Error& e){
    FILE_ATTRIBUTE_TAG_INFO info{};
    if(!GetFileInformationByHandleEx(h,FileAttributeTagInfo,&info,sizeof(info)))return Fail(e,GetLastError());
    if(info.FileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)return Fail(e,ERROR_CANT_ACCESS_FILE);
    if(directory&&!(info.FileAttributes&FILE_ATTRIBUTE_DIRECTORY))return Fail(e,ERROR_DIRECTORY);
    return true;
}
// Holding each ancestor without FILE_SHARE_DELETE prevents directory replacement
// during an operation. Inspect the link itself, never its target.
bool PinDirs(const Path& p,bool create,Pins& pins,Error& e){
    if(Clean(p).empty())return Fail(e,ERROR_INVALID_NAME);
    Path part=p.root_path();
    for(const auto& name:p.relative_path()){
        part/=name;
        auto h=Open(part,FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE);
        if(!h){
            auto err=GetLastError();
            if(!create||!Missing(err))return Fail(e,err);
            if(!CreateDirectoryW(part.c_str(),nullptr) && GetLastError()!=ERROR_ALREADY_EXISTS)return Fail(e,GetLastError());
            h=Open(part,FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE);
            if(!h)return Fail(e,GetLastError());
        }
        if(!Inspect(h.get(),true,e))return false;
        pins.push_back(std::move(h));
    }
    return true;
}
Path FullName(HANDLE h,Error& e){
    const DWORD size=GetFinalPathNameByHandleW(h,nullptr,0,FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);
    if(!size){Fail(e,GetLastError());return {};}
    std::wstring s(size,L'\0');const DWORD n=GetFinalPathNameByHandleW(h,s.data(),size,FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);
    if(!n||n>=size){Fail(e,n?ERROR_INSUFFICIENT_BUFFER:GetLastError());return {};}
    s.resize(n);if(s.compare(0,4,L"\\\\?\\")==0)s.erase(0,4);
    auto p=Clean(s);if(p.empty())Fail(e,ERROR_INVALID_NAME);return p;
}
Path PhysicalDir(const Path& p,Error& e){
    auto h=Open(p,FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE);
    if(!h){Fail(e,GetLastError());return {};}
    return Inspect(h.get(),true,e)?FullName(h.get(),e):Path{};
}
std::string Identity(HANDLE h,Error& e,DWORD& links){
    FILE_ID_INFO id{};BY_HANDLE_FILE_INFORMATION info{};
    if(!GetFileInformationByHandleEx(h,FileIdInfo,&id,sizeof(id))||!GetFileInformationByHandle(h,&info)){
        Fail(e,GetLastError());return {};
    }
    links=info.nNumberOfLinks;
    constexpr char digits[]="0123456789abcdef";std::string result;
    auto append=[&](const void* v,size_t size){
        auto b=static_cast<const unsigned char*>(v);
        for(size_t i=0;i<size;++i){result+=digits[b[i]>>4];result+=digits[b[i]&15];}
    };
    append(&id.VolumeSerialNumber,sizeof(id.VolumeSerialNumber));append(id.FileId.Identifier,sizeof(id.FileId.Identifier));
    append(&info.ftCreationTime,sizeof(info.ftCreationTime));return result;
}
// The source handle identifies the actual file. Never use MOVEFILE_COPY_ALLOWED
// or ReplaceIfExists; a sharing conflict, collision or cross-volume rename
// must leave both the source and any competing destination untouched.
bool Rename(HANDLE h,const Path& destination,Error& e){
    const auto& s=destination.native();
    const auto bytes=s.size()*sizeof(wchar_t);
    const size_t size=sizeof(FILE_RENAME_INFO)+bytes;
    if(size>MAXDWORD)return Fail(e,ERROR_FILENAME_EXCED_RANGE);
    std::vector<unsigned char> storage(size);
    auto* info=reinterpret_cast<FILE_RENAME_INFO*>(storage.data());
    info->FileNameLength=static_cast<DWORD>(bytes);
    std::memcpy(info->FileName,s.data(),bytes);
    if(!SetFileInformationByHandle(h,FileRenameInfo,info,static_cast<DWORD>(size)))return Fail(e,GetLastError());
    return true;
}
Path FreeName(const Path& dir,const Path& name,bool folder,Error& e){
    for(unsigned i=1;i<=10000;++i){
        auto target=dir/name;
        if(i>1){
            const auto suffix=L" ("+std::to_wstring(i)+L")";
            auto ext=folder?std::wstring{}:name.extension().wstring();
            auto stem=folder?name.wstring():name.stem().wstring();
            if(ext.size()+suffix.size()>=255)return Fail(e,ERROR_FILENAME_EXCED_RANGE),Path{};
            stem.resize(std::min(stem.size(),255-ext.size()-suffix.size()));
            if(!stem.empty()&&stem.back()>=0xd800&&stem.back()<=0xdbff)stem.pop_back();
            target=dir/(stem+suffix+ext);
        }
        if(GetFileAttributesW(target.c_str())==INVALID_FILE_ATTRIBUTES){
            const auto err=GetLastError();if(Missing(err))return target;
            Fail(e,err);return {};
        }
    }
    Fail(e,ERROR_ALREADY_EXISTS);return {};
}
using Bytes=std::optional<std::string>;
bool ReadNote(const Path& note,Bytes& bytes,Error& e){
    bytes.reset();auto h=Open(note,GENERIC_READ,FILE_SHARE_READ);
    if(!h){const auto err=GetLastError();return Missing(err)||Fail(e,err);}
    if(!Inspect(h.get(),false,e))return false;
    LARGE_INTEGER len{};
    if(!GetFileSizeEx(h.get(),&len))return Fail(e,GetLastError());
    if(len.QuadPart<=0||len.QuadPart>1024*1024)return Fail(e,ERROR_INVALID_DATA);
    std::string data(static_cast<size_t>(len.QuadPart),'\0');DWORD n{};
    if(!ReadFile(h.get(),data.data(),static_cast<DWORD>(data.size()),&n,nullptr)||n!=data.size())return Fail(e,ERROR_READ_FAULT);
    bytes=std::move(data);return true;
}
bool WriteNote(const Path& note,const Bytes& bytes,Error& e){
    if(!bytes){if(DeleteFileW(note.c_str()))return true;const auto err=GetLastError();return Missing(err)||Fail(e,err);}
    if(bytes->empty()||bytes->size()>1024*1024)return Fail(e,ERROR_FILE_TOO_LARGE);
    GUID guid{};if(FAILED(CoCreateGuid(&guid)))return Fail(e,ERROR_GEN_FAILURE);
    wchar_t suffix[40]{};StringFromGUID2(guid,suffix,40);
    const auto temp=note.parent_path()/suffix;
    auto h=Open(temp,GENERIC_WRITE,0,CREATE_NEW);if(!h)return Fail(e,GetLastError());
    DWORD n{};const bool written=WriteFile(h.get(),bytes->data(),static_cast<DWORD>(bytes->size()),&n,nullptr)&&
        n==bytes->size()&&FlushFileBuffers(h.get());
    h.reset();
    if(written&&MoveFileExW(temp.c_str(),note.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))return true;
    DWORD err=written?GetLastError():ERROR_WRITE_FAULT;DeleteFileW(temp.c_str());return Fail(e,err);
}
bool Notes(const Bytes& bytes,Json& list,Error& e){
    list=bytes?Json::parse(*bytes,nullptr,false):Json::array();
    if(!list.is_array())return Fail(e,ERROR_INVALID_DATA);
    for(const auto& row:list)
        if(!row.is_object()||!row.contains("box")||!row["box"].is_string()||!Id(row["box"].get<std::string>())||
           !row.contains("name")||!row["name"].is_string()||!Leaf(std::filesystem::u8path(row["name"].get<std::string>()))||
           !row.contains("original")||!row["original"].is_string()||!Leaf(std::filesystem::u8path(row["original"].get<std::string>()))||
           !row.contains("public")||!row["public"].is_boolean())return Fail(e,ERROR_INVALID_DATA);
    return true;
}
Bytes Serialize(const Json& list){return list.empty()?Bytes{}:Bytes(list.dump());}
auto Find(Json& list,std::string_view box,const Path& leaf){
    return std::find_if(list.begin(),list.end(),[&](const Json& row){
        return Equal(Path(row.at("box").get<std::string>()),Path(std::string(box)))&&
               Equal(std::filesystem::u8path(row.at("name").get<std::string>()),leaf);
    });
}
Handle Lock(const Path& metadata){
    return Open(metadata/L"lock",FILE_READ_ATTRIBUTES,0,OPEN_ALWAYS);
}
}

OrganizerStorage::OrganizerStorage(Path root,Path personal,Path shared):
    root_(Clean(std::move(root))),personal_(Clean(std::move(personal))),public_(Clean(std::move(shared))){}
OrganizerStorage OrganizerStorage::Default(){
    const auto local=Known(FOLDERID_LocalAppData);
    return {local.empty()?Path{}:local/L"LocalDesktopPersonal"/L"OrganizerFiles",Known(FOLDERID_Desktop),Known(FOLDERID_PublicDesktop)};
}
OrganizerStorage::Path OrganizerStorage::Folder(std::string_view id)const{
    return !root_.empty()&&root_!=root_.root_path()&&Id(id)?root_/std::string(id):Path{};
}
bool OrganizerStorage::EnsureFolder(std::string_view id,Error& e)const{
    e.clear();Pins pins;return PinDirs(Folder(id),true,pins,e);
}
std::optional<std::string> OrganizerStorage::CollectionOf(const Path& raw)const{
    const auto path=Clean(raw),parent=path.parent_path();if(root_.empty()||path.empty()||!Equal(parent.parent_path(),root_))return {};
    const auto id=parent.filename().u8string();if(!Id(id))return {};
    Pins pins;Error e;if(!PinDirs(parent,false,pins,e)&&!Missing(static_cast<DWORD>(e.value())))return {};
    const auto attr=GetFileAttributesW(path.c_str());
    if(attr!=INVALID_FILE_ATTRIBUTES&&(attr&FILE_ATTRIBUTE_REPARSE_POINT))return {};
    return id;
}
std::vector<OrganizerStorage::Path> OrganizerStorage::Scan(std::string_view id,Error& e)const{
    e.clear();const auto dir=Folder(id);Pins pins;
    if(!PinDirs(dir,false,pins,e)){if(Missing(static_cast<DWORD>(e.value())))e.clear();return {};}
    std::vector<Path> list;
    for(std::filesystem::directory_iterator it(dir,e),end;!e&&it!=end;it.increment(e)){
        const auto p=it->path();auto attr=GetFileAttributesW(p.c_str());
        if(attr==INVALID_FILE_ATTRIBUTES){auto err=GetLastError();if(Missing(err))continue;Fail(e,err);return {};}
        if(!(attr&FILE_ATTRIBUTE_REPARSE_POINT)&&Leaf(p.filename()))list.push_back(p);
    }
    if(e)return {};
    std::sort(list.begin(),list.end());return list;
}
OrganizerStorageMove OrganizerStorage::Store(std::string_view id,const Path& source)const{return Move(id,source,false);}
OrganizerStorageMove OrganizerStorage::Restore(std::string_view id,const Path& stored)const{return Move(id,stored,true);}
OrganizerStorageMove OrganizerStorage::Move(std::string_view id,const Path& raw,bool restore)const{
    OrganizerStorageMove r;r.from=Clean(raw);auto& e=r.error;
    try{
        const auto box=Folder(id);if(box.empty()||r.from.filename().empty()){Fail(e,ERROR_INVALID_NAME);return r;}
        Pins pins;
        if(!PinDirs(r.from.parent_path(),false,pins,e))return r;
        const auto metadata=root_/L".origins";
        if(!PinDirs(metadata,true,pins,e))return r;
        auto lock=Lock(metadata);if(!lock){Fail(e,GetLastError());return r;}
        auto h=Open(r.from,DELETE|FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE);
        if(!h){Fail(e,GetLastError());return r;}
        if(!Inspect(h.get(),false,e))return r;
        auto actual=FullName(h.get(),e),root=PhysicalDir(root_,e);if(e)return r;
        const auto physicalParent=actual.parent_path();
        const auto owner=CollectionOf(r.from);
        if(Below(root,actual)||(Below(actual,root)&&(!owner||!Equal(physicalParent.parent_path(),root)))||
           (owner&&!Equal(physicalParent.parent_path(),root))||
           (restore&&(!owner||!Equal(Path(*owner),Path(std::string(id)))))){
            Fail(e,ERROR_ACCESS_DENIED);return r;
        }
        Error ignore;
        const auto personal=PhysicalDir(personal_,ignore);ignore.clear();
        const auto shared=PhysicalDir(public_,ignore);
        if((!personal.empty()&&Below(personal,actual))||(!shared.empty()&&Below(shared,actual))){
            Fail(e,ERROR_ACCESS_DENIED);return r;
        }
        if(!restore&&owner&&Equal(Path(*owner),Path(std::string(id)))){r.ok=true;r.to=r.from;return r;}
        DWORD links{};r.identity=Identity(h.get(),e,links);if(e)return r;
        const auto note=metadata/(r.identity+".json");
        Json records;if(!ReadNote(note,r.before,e)||!Notes(r.before,records,e))return r;
        bool isPublic=!shared.empty()&&Equal(physicalParent,shared);
        auto name=actual.filename();
        Json after=records;
        if(owner){
            auto old=Find(after,*owner,name);
            // A user may rename the item in Explorer. Its file identity survives
            // the rename; an ambiguous hard link must never borrow another origin.
            if(old==after.end()&&links==1&&after.size()==1)old=after.begin();
            if(old!=after.end()){
                isPublic=old->at("public").get<bool>();
                if(Equal(std::filesystem::u8path(old->at("name").get<std::string>()),name))
                    name=std::filesystem::u8path(old->at("original").get<std::string>());
                after.erase(old);
            }
        }
        const auto dest=restore?(isPublic?public_:personal_):box;
        if(!PinDirs(dest,!restore,pins,e))return r;
        const auto physicalDest=PhysicalDir(dest,e);if(e)return r;
        if(Below(physicalDest,actual)){Fail(e,ERROR_ACCESS_DENIED);return r;}
        BY_HANDLE_FILE_INFORMATION info{};if(!GetFileInformationByHandle(h.get(),&info)){Fail(e,GetLastError());return r;}
        r.to=FreeName(dest,restore?name:actual.filename(),(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0,e);if(e)return r;
        Bytes prepared=r.before;
        if(!restore){
            Json entry={{"box",std::string(id)},{"name",r.to.filename().u8string()},{"original",name.u8string()},{"public",isPublic}};
            // Flush the destination origin before the rename. Keep the old record
            // until commit, so a crash on either side never loses its public origin.
            auto put=[&](Json& data){auto found=Find(data,id,r.to.filename());if(found!=data.end())data.erase(found);data.push_back(entry);};
            put(records);put(after);prepared=Serialize(records);
            if(!WriteNote(note,prepared,e))return r;
        }
        const auto compact=Serialize(after);
        r.after=prepared;
        if(!Rename(h.get(),r.to,e)){
            if(prepared!=r.before)WriteNote(note,r.before,ignore);
            return r;
        }
        r.ok=r.changed=true;
        if(compact!=prepared&&WriteNote(note,compact,ignore))r.after=compact;
        return r;
    }catch(const std::exception&){Fail(e,ERROR_INVALID_DATA);return r;}
}
bool OrganizerStorage::Undo(const OrganizerStorageMove& r,Error& e)const{
    e.clear();if(!r.ok)return Fail(e,ERROR_INVALID_PARAMETER);if(!r.changed)return true;
    const auto metadata=root_/L".origins";Pins pins;
    if(!PinDirs(metadata,false,pins,e)||!PinDirs(r.from.parent_path(),false,pins,e)||!PinDirs(r.to.parent_path(),false,pins,e))return false;
    auto lock=Lock(metadata);if(!lock)return Fail(e,GetLastError());
    auto h=Open(r.to,DELETE|FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE);
    if(!h)return Fail(e,GetLastError());
    DWORD links{};
    if(!Inspect(h.get(),false,e)||Identity(h.get(),e,links)!=r.identity)return Fail(e,ERROR_FILE_INVALID);
    const auto note=metadata/(r.identity+".json");
    Bytes current;if(!ReadNote(note,current,e))return false;
    if(current!=r.after)return Fail(e,ERROR_REVISION_MISMATCH);
    // Merge the pre- and post-move origin until this inverse rename commits.
    Json original,merged;if(!Notes(r.before,original,e)||!Notes(current,merged,e))return false;
    for(const auto& row:original)
        if(Find(merged,row.at("box").get<std::string>(),std::filesystem::u8path(row.at("name").get<std::string>()))==merged.end())merged.push_back(row);
    const auto prepared=Serialize(merged);if(prepared!=current&&!WriteNote(note,prepared,e))return false;
    Error ignore;
    if(!Rename(h.get(),r.from,e)){if(prepared!=current)WriteNote(note,current,ignore);return false;}
    if(prepared!=r.before)WriteNote(note,r.before,ignore);
    return true;
}
} // namespace lume::platform::windows
