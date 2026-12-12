#pragma once
#include "core/organizer/desktop_organization.h"
#include <windows.h>
#include <functional>
#include <memory>
namespace lume::platform::windows {
// UI-thread owner, background filesystem/shortcut reads, message-only receiver.
// Reads only the user/public desktop. Changes inside the organizer root can also request a refresh.
class DesktopOrganizerSource final {
public:
    using Receive=std::function<void(organizer::DesktopSnapshot)>;
    DesktopOrganizerSource(HINSTANCE,Receive,std::vector<std::wstring> roots={},std::wstring collectionRoot={});
    ~DesktopOrganizerSource();
    bool Start();
    void Refresh();
    void Stop();
    bool Running()const;
    bool CanRecycle(const std::vector<std::string>& paths) const;
    // Returns only desktop entries removed by the shell, including partial completion.
    std::vector<std::string> Recycle(HWND owner,const std::vector<std::string>& paths) const;
private:
    struct Impl;std::unique_ptr<Impl> impl_;
};
}
