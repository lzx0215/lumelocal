#pragma once
#include "core/weather/weather.h"
#include <atomic>

namespace lume::weather {
class Cancellation final {
public:
    void Cancel() noexcept { cancelled_.store(true, std::memory_order_release); }
    bool Cancelled() const noexcept { return cancelled_.load(std::memory_order_acquire); }
private:
    std::atomic<bool> cancelled_{false};
};
using Clock = std::function<Millis()>;
enum class ProviderError { None, InvalidLocation, Unavailable, RetryDelayed, Cancelled };
struct ProviderResult {
    std::optional<Snapshot> snapshot;
    ProviderError error = ProviderError::Unavailable;
    Millis retryAt = 0;
};
} // namespace lume::weather
