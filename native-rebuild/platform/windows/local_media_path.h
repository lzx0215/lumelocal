#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <filesystem>

namespace lume::platform::windows {

// Check ancestors from the drive root before touching descendants. Following a junction
// or reading an unhydrated cloud file could otherwise start a network transfer.
inline bool IsLocalMediaPath(const std::filesystem::path& path, bool allowMissing = false) {
    const auto drive = path.root_name().wstring();
    if (!path.is_absolute() || drive.size() != 2 || drive[1] != L':') return false;
    const auto type = GetDriveTypeW(path.root_path().c_str());
    if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE && type != DRIVE_CDROM && type != DRIVE_RAMDISK)
        return false;
    auto prefix = path.root_path();
    for (const auto& part : path.relative_path()) {
        if (part == L".." || part.native().find(L':') != std::wstring::npos) return false;
        prefix /= part;
        const auto attrs = GetFileAttributesW(prefix.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES) {
            const auto error = GetLastError();
            if (allowMissing && (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)) continue;
            return false;
        }
        if ((attrs & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE |
                      FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS)) != 0) return false;
    }
    return true;
}
} // namespace lume::platform::windows
