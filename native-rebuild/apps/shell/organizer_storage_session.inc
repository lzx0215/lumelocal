// Part of OrganizerSession::Impl. Explorer owns the real files; the saved model
// supplies display order, stable item IDs and legacy references.
using StorageJournal=std::vector<OrganizerStorageMove>;
bool Owned(std::string_view collection,const std::string& pathText)const{
    const auto parent=std::filesystem::u8path(pathText).parent_path();
    return storage && PathKey(parent.u8string())==PathKey(storage->Folder(collection).u8string());
}
static organizer::Item PhysicalItem(const std::filesystem::path& location,std::string id){
    const auto attr=GetFileAttributesW(location.c_str());
    const auto kind=attr!=INVALID_FILE_ATTRIBUTES&&(attr&FILE_ATTRIBUTE_DIRECTORY)?organizer::ItemKind::Folder:
        PathKey(location.extension().u8string())==".lnk"?organizer::ItemKind::Shortcut:organizer::ItemKind::File;
    const auto pathText=location.u8string();
    return {std::move(id),pathText,organizer::DisplayName(pathText,kind),kind,false,true};
}
bool StorageFailure(const std::error_code& ec){
    if(ec==std::errc::cross_device_link)error="cross-volume";
    else if(ec==std::errc::file_exists)error="conflict";
    else if(ec==std::errc::permission_denied||ec==std::errc::device_or_resource_busy)error="access";
    else if(ec==std::errc::no_such_file_or_directory)error="target";
    else if(ec==std::errc::invalid_argument)error="invalid";
    else error="storage";
    return false;
}
bool OpenFolder(const std::string& id){
    if(!storage||!organizer::Find(state,id)){error="invalid";return false;}
    std::error_code ec;
    if(!storage->EnsureFolder(id,ec))return StorageFailure(ec);
    if(!open(GetActiveWindow(),storage->Folder(id).wstring())){error="open";return false;}
    error.clear();return true;
}
bool ConfirmCollect(HWND owner,const std::string& id,const std::vector<std::string>& ids){
    const auto* box=organizer::Find(state,id);if(!storage||!box){error="invalid";return false;}
    std::vector<std::string> pending;std::size_t shared=0;
    for(const auto& item:box->items){
        if(std::find(ids.begin(),ids.end(),item.id)==ids.end()||Owned(id,item.path))continue;
        pending.push_back(item.id);
        if(PathKey(std::filesystem::u8path(item.path).parent_path().u8string())==PathKey(storage->PublicDesktop().u8string()))++shared;
    }
    if(pending.empty()){error.clear();return true;}
    const std::wstring text=L"将 "+std::to_wstring(pending.size())+L" 个原件移入“"+Wide(box->title)+
        L"”的文件夹？移动后原位置将不再有这些项目，快捷方式只移动 .lnk 文件，同名项目会另取名称。"+
        (shared?L"\n\n其中 "+std::to_wstring(shared)+L" 项来自公共桌面；移动后其他账户的桌面也不再显示这些项目。":std::wstring{});
    applying=true;
    const auto answer=MessageBoxW(owner,text.c_str(),L"收纳原件",MB_OKCANCEL|MB_ICONQUESTION|MB_DEFBUTTON2);
    applying=false;
    if(stopped)return false;
    if(answer!=IDOK){error.clear();return true;}
    return CollectIds(id,pending);
}
bool FilesTransaction(const std::function<bool(organizer::State&,StorageJournal&)>& update){
    StorageJournal journal;
    const bool ok=CommitChanges([&](auto& s){return update(s,journal);},&journal);
    if(ok)for(const auto& move:journal)if(move.changed&&!storage->CollectionOf(move.to))
        arrivals.Ignore(move.to.u8string(),PathKey);
    if(!journal.empty()){
        // Never reuse paths/IDs from the scan that preceded this transaction.
        if(ok&&lastDesktopSnapshot)for(const auto& move:journal)if(move.changed){
            auto& items=lastDesktopSnapshot->entries;const auto key=PathKey(move.from.u8string());
            items.erase(std::remove_if(items.begin(),items.end(),[&](const auto& e){return PathKey(e.item.path)==key;}),items.end());
        }
        desktopSource.Refresh();
    }
    return ok;
}
bool StoreOne(organizer::State& s,const std::string& destination,organizer::Item item,StorageJournal& journal){
    auto* box=organizer::Find(s,destination);if(!box){error="invalid";return false;}
    const auto sourcePath=std::filesystem::u8path(item.path);
    auto move=storage->Store(destination,sourcePath);
    if(!move.ok)return StorageFailure(move.error);
    // Record the completed rename before mutating display state.
    journal.push_back(std::move(move));
    const auto sourceKey=PathKey(item.path),destKey=PathKey(journal.back().to.u8string());
    auto stored=PhysicalItem(journal.back().to,item.id);
    bool placed=false;
    for(auto& c:s.collections){
        auto& items=c.items;
        for(auto i=items.begin();i!=items.end();){
            const auto k=PathKey(i->path);
            if(k!=sourceKey&&k!=destKey){++i;continue;}
            if(!placed&&c.id==destination){*i=stored;placed=true;++i;}
            else i=items.erase(i);
        }
    }
    if(!placed)box->items.push_back(std::move(stored));
    if(box->parent.empty()&&!box->enabled)box->enabled=true;
    return true;
}
bool StoreIds(organizer::State& s,const std::string& dest,const std::vector<std::string>& ids,StorageJournal& journal){
    std::vector<organizer::Item> selected;std::set<std::string> paths;
    std::map<std::string,const organizer::Item*> byId;
    for(const auto& c:s.collections)for(const auto& item:c.items)byId.emplace(item.id,&item);
    if(lastDesktopSnapshot)for(const auto& e:lastDesktopSnapshot->entries)byId.emplace(e.item.id,&e.item);
    for(const auto& id:ids){
        const auto it=byId.find(id);
        if(it==byId.end()){error="target";return false;}
        if(paths.insert(PathKey(it->second->path)).second)selected.push_back(*it->second);
    }
    journal.reserve(journal.size()+selected.size());
    for(const auto& i:selected)if(!StoreOne(s,dest,i,journal))return false;
    return true;
}
bool CollectIds(const std::string& dest,const std::vector<std::string>& ids){
    return FilesTransaction([&](auto& s,auto& journal){return StoreIds(s,dest,ids,journal);});
}
bool CollectPaths(const std::string& dest,const std::vector<std::string>& paths){
    return FilesTransaction([&](auto& s,auto& journal){
        std::set<std::string> seen;std::vector<organizer::Item> batch;
        for(const auto& p:paths){
            const auto normalized=organizer::NormalizeLocalPath(p);
            if(!normalized){error="invalid";return false;}
            const auto key=PathKey(*normalized);if(!seen.insert(key).second)continue;
            std::string id;
            for(const auto& c:s.collections)for(const auto& item:c.items)if(PathKey(item.path)==key){id=item.id;break;}
            if(id.empty())id=CreateUuid();if(id.empty()){error="runtime";return false;}
            batch.push_back(PhysicalItem(std::filesystem::u8path(*normalized),std::move(id)));
        }
        journal.reserve(batch.size());
        for(auto& item:batch)if(!StoreOne(s,dest,std::move(item),journal))return false;
        return true;
    });
}
bool CollectIntoNew(const std::string& id,const std::string& title,organizer::Bounds bounds,bool frosted,bool transparent,const std::vector<std::string>& ids){
    return FilesTransaction([&](auto& s,auto& journal){
        const auto result=organizer::CreateCollection(s,id,title,bounds);
        if(result!=organizer::Change::Changed){error=result==organizer::Change::Limit?"limit":"invalid";return false;}
        auto* box=organizer::Find(s,id);box->frosted=frosted;box->transparent=transparent;
        std::error_code ec;if(!storage->EnsureFolder(id,ec))return StorageFailure(ec);
        return StoreIds(s,id,ids,journal);
    });
}
bool RestoreIds(organizer::State& s,const std::string& id,const std::vector<std::string>& ids,StorageJournal& journal){
    auto* box=organizer::Find(s,id);if(!box){error="invalid";return false;}
    journal.reserve(journal.size()+ids.size());
    for(const auto& selection:ids){
        const auto it=std::find_if(box->items.begin(),box->items.end(),[&](const auto& item){return item.id==selection;});
        if(it==box->items.end()){error="target";return false;}
        if(Owned(id,it->path)){
            auto move=storage->Restore(id,std::filesystem::u8path(it->path));
            if(!move.ok)return StorageFailure(move.error);
            journal.push_back(std::move(move));
        }
        organizer::RemoveItem(s,id,selection);
    }
    return true;
}
bool ReturnItems(const std::string& id,const std::vector<std::string>& ids){
    if(storage)return FilesTransaction([&](auto& s,auto& journal){return RestoreIds(s,id,ids,journal);});
    return Apply([&](auto& s){for(const auto& item:ids)organizer::RemoveItem(s,id,item);});
}
bool ReadBox(organizer::Collection& box,bool& changed){
    std::error_code ec;
    const auto paths=storage->Scan(box.id,ec);
    if(ec)return StorageFailure(ec);
    std::map<std::string,std::filesystem::path> remaining;
    for(const auto& p:paths)remaining.emplace(PathKey(p.u8string()),p);
    for(auto iter=box.items.begin();iter!=box.items.end();){
        if(!Owned(box.id,iter->path)){++iter;continue;}
        const auto match=remaining.find(PathKey(iter->path));
        if(match==remaining.end()){iter=box.items.erase(iter);changed=true;continue;}
        auto disk=PhysicalItem(match->second,iter->id);
        if(iter->path!=disk.path||iter->kind!=disk.kind||iter->name!=disk.name||iter->desktop){
            *iter=std::move(disk);changed=true;
        }
        remaining.erase(match);++iter;
    }
    for(const auto& pair:remaining){
        const auto id=CreateUuid();if(id.empty()){error="runtime";return false;}
        box.items.push_back(PhysicalItem(pair.second,id));changed=true;
    }
    return true;
}
bool ReadBoxes(organizer::State& next,bool& changed){
    for(auto& box:next.collections)if(!ReadBox(box,changed))return false;
    // Recover an unregistered box if a crash or a restored settings backup
    // left its ordinary directory with files in it. Never delete that folder.
    const auto parent=storage->Folder(organizer::DefaultCollectionId).parent_path();
    if(parent.empty())return true;
    std::error_code ec;
    if(!std::filesystem::exists(parent,ec))return !ec||StorageFailure(ec);
    for(std::filesystem::directory_iterator it(parent,ec),end;!ec&&it!=end;it.increment(ec)){
        const auto id=it->path().filename().u8string();
        if(!organizer::ValidId(id)||organizer::Find(next,id)||it->path()!=storage->Folder(id)||
           !it->is_directory(ec))continue;
        std::error_code scanError;const auto disk=storage->Scan(id,scanError);
        if(scanError||disk.empty())continue;
        const auto result=organizer::CreateCollection(next,id,u8"找回的收纳");
        if(result==organizer::Change::Limit){error="limit";return false;}
        if(result!=organizer::Change::Changed)continue;
        changed=true;auto* added=organizer::Find(next,id);if(!ReadBox(*added,changed))return false;
    }
    return !ec||StorageFailure(ec);
}
template<class Confirm>bool DeletePhysicalCollection(Entry& entry,const std::string& id,Confirm& confirm){
    const auto text=L"删除这个收纳框？已收纳的原件会先移回桌面；旧引用的原文件保持不动。";
    if(confirm(text,L"删除收纳框",MB_OKCANCEL|MB_ICONQUESTION)!=IDOK)return false;
    entry.CancelDrag();entry.FinishTitle(false);entry.CloseSearch();
    const bool ok=FilesTransaction([&](auto& s,auto& journal){
        auto* box=organizer::Find(s,id);if(!box)return false;
        bool changed=false;if(!ReadBox(*box,changed))return false;
        std::vector<std::string> ids;for(const auto& item:box->items)ids.push_back(item.id);
        if(!RestoreIds(s,id,ids,journal))return false;
        if(organizer::DeleteTab(s,id)!=organizer::Change::Changed){error="invalid";return false;}
        return true;
    });
    Publish(!ok);return ok;
}
void SyncPhysical(organizer::DesktopSnapshot snapshot){
    for(const auto& [id,entry]:entries){
        (void)id;if(entry->interaction.Dragging()||entry->marquee||entry->windowMoving||entry->editor||entry->menu)return;
    }
    // Desktop scans generate fresh IDs. Keep candidates selected in an open
    // picker valid until the corresponding desktop path actually disappears.
    bool changedView=false;
    std::vector<organizer::DesktopEntry> added;
    if(snapshot.complete){
        std::map<std::string,std::string> oldIds;
        if(lastDesktopSnapshot)for(const auto& e:lastDesktopSnapshot->entries)oldIds.emplace(PathKey(e.item.path),e.item.id);
        changedView=!lastDesktopSnapshot||snapshot.entries.size()!=oldIds.size();
        for(auto& e:snapshot.entries){
            const auto found=oldIds.find(PathKey(e.item.path));
            if(found!=oldIds.end())e.item.id=found->second;else changedView=true;
        }
        if(state.collectNewFiles)added=arrivals.Observe(snapshot,PathKey);
        lastDesktopSnapshot=std::move(snapshot);
    }
    auto next=state;bool changed=false;
    if(!ReadBoxes(next,changed)){Publish(true);return;}
    if(changed){
        if(!Apply([&](auto& s){
            for(auto& c:next.collections)if(const auto* prior=organizer::Find(s,c.id))c.bounds=prior->bounds;
            s=std::move(next);
        })){Publish(true);return;}
    }
    bool collected=false;
    for(const auto& e:added){
        const auto key=PathKey(e.item.path);
        if(PathKey(std::filesystem::u8path(e.item.path).parent_path().u8string())!=PathKey(storage->PersonalDesktop().u8string()))continue;
        bool legacy=false;for(const auto& c:state.collections)for(const auto& item:c.items)if(PathKey(item.path)==key)legacy=true;
        if(legacy)continue;
        const bool ok=FilesTransaction([&](auto& s,auto& journal){
            auto dest=organizer::MatchClassificationRule(s,e);
            if(dest.empty()){
                auto* inbox=s.newEntries.collection.empty()?nullptr:organizer::Find(s,s.newEntries.collection);
                if(!inbox||inbox->desktopRole!=organizer::DesktopRole::None){
                    const auto id=CreateUuid();const auto result=organizer::CreateCollection(s,id,organizer::NewEntriesTitle);
                    if(result!=organizer::Change::Changed){error=result==organizer::Change::Limit?"limit":"invalid";return false;}
                    s.newEntries.collection=id;
                }
                dest=s.newEntries.collection;
            }
            journal.reserve(1);return StoreOne(s,dest,e.item,journal);
        });
        if(!ok){Publish(true);return;}
        collected=true;
    }
    if(changed||collected||changedView)Publish(false);
}
