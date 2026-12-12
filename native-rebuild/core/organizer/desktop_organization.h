#pragma once
#include "core/organizer/organizer_model.h"
#include <set>
namespace lume::organizer {
struct DesktopEntry {
    Item item;
    bool application=false;
    bool targetFolder=false;
    std::string targetExtension;
};
struct DesktopSnapshot {std::vector<DesktopEntry> entries;bool complete=false;};
// Physical auto-collection starts with a fresh baseline each time it is
// enabled or restarted. Existing desktop files never become a migration batch.
// The caller restricts moves to the personal desktop and resolves destinations.
class DesktopArrivals {
public:
    std::vector<DesktopEntry> Observe(const DesktopSnapshot&,const TextKey&);
    // An explicit return from a box should stay on the desktop. A scan already
    // queued before the return may still arrive before the updated snapshot.
    void Ignore(std::string_view restoredPath,const TextKey&);
    void Reset(){seeded_=false;previous_.clear();returned_.clear();}
private:
    bool seeded_=false;
    std::set<std::string> previous_,returned_;
};
// Returns the collectionId of the highest-priority enabled rule matching entry, or empty.
std::string MatchClassificationRule(const State&,const DesktopEntry&);
// One window with Desktop and Files tabs for first use; no desktop I/O here.
State DesktopDefaults();
// Upgrade known desktop/file collections, retaining custom collections and groups.
// A desktop tab the user deleted (State::*Retired) is not created again.
bool EnsureDesktopCollections(State&);
// Organizer reset: brings deleted desktop tabs back.
bool RestoreDesktopCollections(State&);
struct DesktopSync {bool changed=false,limited=false;};
// Only complete desktop snapshots can remove old automatically managed references.
// No files are moved or deleted. Existing references retain IDs and user order.
// newCollectionId: a fresh id for the collection of new entries, used when
// one has to be made (State::newEntries). Without it new entries wait.
DesktopSync SyncDesktop(State&,const DesktopSnapshot&,const TextKey&,const std::string& newCollectionId={});
inline constexpr const char* NewEntriesTitle=u8"新增";
}
