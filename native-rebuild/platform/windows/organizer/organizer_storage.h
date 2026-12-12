#pragma once
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace lume::platform::windows {
class OrganizerStorage;
struct OrganizerStorageMove {
    bool ok = false, changed = false;
    std::filesystem::path from, to;
    std::error_code error;
private:
    friend class OrganizerStorage;
    std::string identity;
    std::optional<std::string> before, after;
};

// A box is an ordinary directory. The separate origin records only describe how
// to return an item to the desktop; they are never used to enumerate its contents.
class OrganizerStorage {
public:
    using Path = std::filesystem::path;
    OrganizerStorage(Path root, Path personalDesktop, Path publicDesktop = {});
    static OrganizerStorage Default();
    const Path& PersonalDesktop() const {return personal_;}
    const Path& PublicDesktop() const {return public_;}
    const Path& Root() const {return root_;}
    Path Folder(std::string_view id) const;
    bool EnsureFolder(std::string_view id, std::error_code& error) const;
    std::optional<std::string> CollectionOf(const Path& item) const;
    std::vector<Path> Scan(std::string_view id, std::error_code& error) const;
    OrganizerStorageMove Store(std::string_view id, const Path& source) const;
    OrganizerStorageMove Restore(std::string_view id, const Path& stored) const;
    // Only undo this exact rename, and only while the same file occupies the
    // recorded destination and the original name is still free.
    bool Undo(const OrganizerStorageMove&, std::error_code&) const;
private:
    OrganizerStorageMove Move(std::string_view id, const Path& source, bool restore) const;
    Path root_, personal_, public_;
};
}
