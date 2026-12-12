#include "core/organizer/desktop_organization.h"
#include <algorithm>
#include <map>
#include <set>
namespace lume::organizer {
namespace {
constexpr const char* ApplicationsId="d0c00000-0000-4000-8000-000000000001";
constexpr const char* FilesId="d0c00000-0000-4000-8000-000000000002";
Collection* Role(State& state,DesktopRole role){
    for(auto& collection:state.collections)if(collection.desktopRole==role)return &collection;
    return nullptr;
}
std::string FallbackExtension(const DesktopEntry& entry){
    if(!entry.targetExtension.empty())return entry.targetExtension;
    if(entry.targetFolder||entry.item.kind!=ItemKind::File)return {};
    const auto slash=entry.item.path.find_last_of("/\\");
    const auto base=slash==std::string::npos?std::string_view(entry.item.path):std::string_view(entry.item.path).substr(slash+1);
    const auto dot=base.rfind('.');
    if(dot==std::string_view::npos||dot==0)return {};
    const auto normalized=NormalizeExtension(base.substr(dot));
    return normalized?*normalized:std::string{};
}
bool RuleMatches(const ClassificationRule& rule,bool isApplication,bool isFolder,std::string_view extension){
    for(const auto preset:rule.presets){
        if(preset==CategoryPreset::Applications){
            if(isApplication)return true;
            if(!isFolder&&!extension.empty()){
                const auto& exts=PresetExtensions(preset);
                if(std::find(exts.begin(),exts.end(),extension)!=exts.end())return true;
            }
        }else if(preset==CategoryPreset::Folders){
            if(isFolder)return true;
        }else if(!isFolder&&!extension.empty()){
            const auto& exts=PresetExtensions(preset);
            if(std::find(exts.begin(),exts.end(),extension)!=exts.end())return true;
        }
    }
    if(!isFolder&&!extension.empty()){
        for(const auto& ext:rule.extensions)if(ext==extension)return true;
    }
    return false;
}
}
std::vector<DesktopEntry> DesktopArrivals::Observe(const DesktopSnapshot& source,const TextKey& key){
    std::vector<DesktopEntry> arrived;
    if(!source.complete||!key)return arrived;
    std::set<std::string> current;
    for(const auto& entry:source.entries){
        const auto path=NormalizeLocalPath(entry.item.path);
        if(!path||*path!=entry.item.path||!ValidId(entry.item.id))return {};
        auto identity=key(*path);if(identity.empty())return {};
        if(!current.insert(identity).second)continue;
        if(seeded_&&!previous_.count(identity)&&!returned_.count(identity))arrived.push_back(entry);
    }
    for(const auto& identity:current)returned_.erase(identity);
    previous_=std::move(current);seeded_=true;
    return arrived;
}
void DesktopArrivals::Ignore(std::string_view restoredPath,const TextKey& key){
    if(!key)return;
    if(const auto path=NormalizeLocalPath(restoredPath)){
        auto identity=key(*path);
        if(!identity.empty())returned_.insert(std::move(identity));
    }
}
std::string MatchClassificationRule(const State& state,const DesktopEntry& entry){
    const bool isFolder=entry.targetFolder||entry.item.kind==ItemKind::Folder;
    const auto extension=FallbackExtension(entry);
    for(const auto& rule:state.rules){
        if(!rule.enabled||!Find(state,rule.collectionId))continue;
        if(RuleMatches(rule,entry.application,isFolder,extension))return rule.collectionId;
    }
    return {};
}
State DesktopDefaults(){
    auto state=Defaults();auto& desktop=state.collections.front();
    desktop.title=u8"桌面";desktop.desktopRole=DesktopRole::Applications;
    desktop.bounds=Bounds{0,0,260,680};
    Collection files;files.id=FilesId;files.title=u8"文件";files.desktopRole=DesktopRole::Files;
    files.parent=DefaultCollectionId;state.collections.push_back(std::move(files));
    SyncGroups(state);
    return state;
}
bool EnsureDesktopCollections(State& state){
    bool changed=false;
    for(const auto role:{DesktopRole::Applications,DesktopRole::Files}){
        if(Role(state,role))continue;
        if(role==DesktopRole::Applications?state.applicationsRetired:state.filesRetired)continue;
        const auto title=role==DesktopRole::Applications?u8"桌面":u8"文件";
        auto found=std::find_if(state.collections.begin(),state.collections.end(),[&](const auto& collection){
            return collection.desktopRole==DesktopRole::None&&(collection.title==title||
                (role==DesktopRole::Applications&&collection.id==DefaultCollectionId&&collection.title==u8"桌面收纳"));
        });
        if(found==state.collections.end()){
            if(state.collections.size()>=MaxCollections)continue;
            std::string id=role==DesktopRole::Applications?ApplicationsId:FilesId;
            if(Find(state,id))continue;
            Collection next;next.id=id;next.title=title;state.collections.push_back(std::move(next));
            found=state.collections.end()-1;
        }
        found->desktopRole=role;
        if(role==DesktopRole::Applications&&found->title==u8"桌面收纳")found->title=title;
        changed=true;
    }
    if(changed){
        const auto* desktop=Role(state,DesktopRole::Applications);const auto* files=Role(state,DesktopRole::Files);
        if(desktop&&files){
            const std::string desktopId=desktop->id,filesId=files->id;
            const auto* desktopHost=Host(state,desktopId);const auto* filesHost=Host(state,filesId);
            if(desktopHost&&filesHost&&desktopHost!=filesHost){
                const std::string hostId=desktopHost->id;
                MergeGroup(state,filesHost->id,hostId);ActivateTab(state,hostId,desktopId);
            }
        }
    }
    return changed;
}
bool RestoreDesktopCollections(State& state){
    const bool retired=state.applicationsRetired||state.filesRetired;
    state.applicationsRetired=state.filesRetired=false;
    return EnsureDesktopCollections(state)||retired;
}
DesktopSync SyncDesktop(State& state,const DesktopSnapshot& source,const TextKey& key,const std::string& newCollectionId){
    DesktopSync result;if(!source.complete||!key)return result;
    auto next=state;result.changed=EnsureDesktopCollections(next);
    auto* applications=Role(next,DesktopRole::Applications);auto* files=Role(next,DesktopRole::Files);
    auto& fresh=next.newEntries;
    std::set<std::string> ruleTargets;
    for(const auto& rule:next.rules)if(Find(next,rule.collectionId))ruleTargets.insert(rule.collectionId);
    if(!applications&&!files&&ruleTargets.empty()&&!fresh.enabled){
        // Both desktop tabs were deleted by the user and no custom rules exist: nothing is collected.
        if(result.changed&&Valid(next,key))state=std::move(next);else result.changed=false;
        return result;
    }
    std::map<std::string,const DesktopEntry*> live;
    for(const auto& entry:source.entries){
        const auto normalized=NormalizeLocalPath(entry.item.path);
        if(!normalized||*normalized!=entry.item.path||!ValidId(entry.item.id))continue;
        live.emplace(key(entry.item.path),&entry);
    }
    // Entries the user took out stay out. A dismissal ends only when the user
    // puts the entry back into a collection: an entry missing from one desktop
    // scan (a shortcut an update rewrites, a briefly unavailable folder) must
    // not return on the next. Older dismissals are never evicted by item count.
    // Present: in any collection, so an entry the user moved to a custom tab
    // is not added to the desktop tabs a second time.
    std::set<std::string> present,dismissed;
    for(const auto& collection:next.collections)
        for(const auto& item:collection.items)present.insert(key(item.path));
    std::vector<Collection*> roles;for(auto* collection:{applications,files})if(collection)roles.push_back(collection);
    for(auto* collection:roles){
        std::vector<std::string> keep;
        for(auto& path:collection->dismissed){
            const auto identity=key(path);
            if(present.count(identity)||!dismissed.insert(identity).second){result.changed=true;continue;}
            keep.push_back(std::move(path));
        }
        collection->dismissed=std::move(keep);
    }
    for(const auto& identity:dismissed)live.erase(identity);
    // New entries (State::newEntries). The first scan with the switch on is
    // the starting point; later ones put what is new into its own collection.
    const bool collecting=fresh.enabled&&fresh.seeded;
    if(fresh.enabled){
        // An ignored entry that left the desktop, or was put into a collection
        // by the user, is no longer remembered.
        std::vector<std::string> keep;
        for(auto& path:fresh.ignored){
            const auto identity=key(path);
            if(!live.count(identity)||present.count(identity)){result.changed=true;continue;}
            live.erase(identity);keep.push_back(std::move(path));
        }
        fresh.ignored=std::move(keep);
    }else if(fresh.seeded||!fresh.ignored.empty()){
        fresh.seeded=false;fresh.ignored.clear();result.changed=true;
    }
    Collection* inbox=nullptr;
    if(fresh.enabled&&!fresh.collection.empty()){
        inbox=Find(next,fresh.collection);
        if(inbox&&inbox->desktopRole!=DesktopRole::None)inbox=nullptr;
        if(inbox){
            // An automatic reference whose desktop entry is gone goes with it.
            const auto before=inbox->items.size();
            inbox->items.erase(std::remove_if(inbox->items.begin(),inbox->items.end(),[&](const Item& item){
                return item.desktop&&!live.count(key(item.path));}),inbox->items.end());
            if(inbox->items.size()!=before)result.changed=true;
        }
    }
    // Entries already shown in a manual collection stay there only.
    // Pinned desktop items that no longer exist on the desktop are pruned.
    const auto isAutoManaged=[&](const Collection& col){
        return col.desktopRole!=DesktopRole::None||ruleTargets.count(col.id)!=0;
    };
    std::set<std::string> custom;
    for(auto& collection:next.collections){
        if(isAutoManaged(collection))continue;
        if(&collection!=inbox){
            const auto before=collection.items.size();
            collection.items.erase(std::remove_if(collection.items.begin(),collection.items.end(),[&](const Item& item){
                return item.desktop&&item.pinned&&!live.count(key(item.path));}),collection.items.end());
            if(collection.items.size()!=before)result.changed=true;
        }
        for(const auto& item:collection.items)custom.insert(key(item.path));
    }
    struct MovingEntry { DesktopEntry entry; std::string targetId; };
    std::vector<MovingEntry> moving;
    std::set<std::string> movingKeys;
    std::set<std::string> retained;
    for(auto& collection:next.collections){
        if(!isAutoManaged(collection))continue;
        std::vector<Item> keep;
        for(auto item:collection.items){
            const auto identity=key(item.path);const auto found=live.find(identity);
            if(found==live.end()){
                if(item.desktop){result.changed=true;continue;}
                keep.push_back(std::move(item));continue;
            }
            const auto& entry=*found->second;
            if(!item.desktop){item.desktop=true;result.changed=true;}
            const auto name=DisplayName(entry.item.path,entry.item.kind);
            if(item.kind!=entry.item.kind||item.name!=name){item.kind=entry.item.kind;item.name=name;result.changed=true;}
            if(item.pinned){
                retained.insert(identity);keep.push_back(std::move(item));continue;
            }
            std::string expectedTarget=MatchClassificationRule(next,entry);
            if(expectedTarget.empty()){
                expectedTarget=entry.application
                    ?(applications?applications->id:std::string{})
                    :(files?files->id:std::string{});
            }
            if(!expectedTarget.empty()&&expectedTarget!=collection.id){
                movingKeys.insert(identity);
                auto moved=entry;
                moved.item=std::move(item);
                moving.push_back({std::move(moved),std::move(expectedTarget)});
                result.changed=true;
            }else{
                retained.insert(identity);keep.push_back(std::move(item));
            }
        }
        collection.items=std::move(keep);
    }
    std::vector<DesktopEntry> arrived;
    for(const auto& [identity,entry]:live)if(!retained.count(identity)&&!custom.count(identity)&&movingKeys.insert(identity).second){
        const auto ruleTarget=MatchClassificationRule(next,*entry);
        if(!ruleTarget.empty()){
            moving.push_back({*entry,ruleTarget});
        }else if(collecting){
            arrived.push_back(*entry);
        }else if(fresh.enabled&&!(entry->application?applications:files)){
            // Starting point, and its desktop tab was deleted: it stays out.
            fresh.ignored.push_back(entry->item.path);result.changed=true;
        }else{
            const auto fallbackTarget=entry->application
                ?(applications?applications->id:std::string{})
                :(files?files->id:std::string{});
            if(!fallbackTarget.empty())moving.push_back({*entry,fallbackTarget});
        }
    }
    if(fresh.enabled&&!fresh.seeded){fresh.seeded=true;result.changed=true;}
    if(!arrived.empty()){
        if(!inbox){
            if(next.collections.size()>=MaxCollections||!ValidId(newCollectionId)||Find(next,newCollectionId))result.limited=true;
            else{
                Collection collection;collection.id=newCollectionId;collection.title=NewEntriesTitle;
                collection.bounds=Bounds{0,0,NewCollectionDefaultWidth,NewCollectionDefaultHeight};
                next.collections.push_back(std::move(collection));
                inbox=&next.collections.back();next.newEntries.collection=newCollectionId;
            }
        }
        if(inbox){
            // A collection the user closed opens again for what is new.
            inbox->enabled=true;
            if(!inbox->parent.empty())if(auto* host=Find(next,inbox->parent);host&&host->id!=DefaultCollectionId)host->enabled=true;
        }
        if(inbox)for(auto& entry:arrived){
            entry.item.desktop=true;entry.item.name=DisplayName(entry.item.path,entry.item.kind);
            inbox->items.push_back(std::move(entry.item));result.changed=true;
        }
    }
    for(auto& item:moving){
        auto* target=Find(next,item.targetId);const auto identity=key(item.entry.item.path);
        if(!target)continue;  // Target tab was deleted or unavailable.
        if(!retained.insert(identity).second)continue;
        item.entry.item.desktop=true;item.entry.item.name=DisplayName(item.entry.item.path,item.entry.item.kind);
        target->items.push_back(std::move(item.entry.item));result.changed=true;
    }
    if(result.changed&&Valid(next,key))state=std::move(next);
    else if(result.changed)result.changed=false;
    return result;
}
}
