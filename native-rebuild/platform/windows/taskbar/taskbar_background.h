#pragma once

#include "core/taskbar/taskbar_state.h"
#include <memory>
#include <vector>

namespace lume::platform::windows {

// These background windows belong to the taskbar worker thread.
class TaskbarBackground final {
public:
    TaskbarBackground();
    ~TaskbarBackground();
    bool Update(const std::vector<taskbar::Visibility>&, taskbar::BackgroundStyle);
    void Clear();

private:
    struct Surface;
    std::vector<std::unique_ptr<Surface>> surfaces_;
};

}  // namespace lume::platform::windows
