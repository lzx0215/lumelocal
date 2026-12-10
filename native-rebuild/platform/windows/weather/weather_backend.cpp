#include "platform/windows/weather/weather_backend.h"
#include <windows.h>
#include <array>
#include <atomic>
#include <fstream>

namespace lume::platform::windows {
namespace {
class LocalBackend final : public IWeatherBackend {
public:
    LocalBackend(WeatherLocalStore store, weather::Clock clock)
        : store_(std::move(store)), clock_(clock ? std::move(clock) : weather::Clock{WeatherNow}) {}
    std::optional<weather::Snapshot> Load(std::string_view city) override {
        const auto text = store_.read ? store_.read() : std::nullopt;
        return text ? weather::ParseLocalObservation(*text, city, clock_()) : std::nullopt;
    }
    WeatherFetch Fetch(std::string_view city, const weather::Cancellation& cancel) override {
        if (cancel.Cancelled()) return {{{}, weather::ProviderError::Cancelled, 0}, false};
        auto observation = Load(city);
        const auto status = observation ? weather::ProviderError::None : weather::ProviderError::Unavailable;
        return {{std::move(observation), status, 0}, false};
    }
private:
    WeatherLocalStore store_;
    weather::Clock clock_;
};
}
WeatherLocalStore LocalWeatherStore(std::filesystem::path directory) {
    if (!directory.is_absolute() || directory.root_name().native().rfind(L"\\\\", 0) == 0) return {};
    const auto drive = GetDriveTypeW(directory.root_path().c_str());
    if (drive != DRIVE_FIXED && drive != DRIVE_REMOVABLE && drive != DRIVE_RAMDISK) return {};
    return {
        [directory]() -> std::optional<std::string> {
            if (directory.empty()) return {};
            constexpr auto bound = weather::LocalObservationMaxBytes;
            std::ifstream input(directory / L"weather-local-observation.json", std::ios::binary);
            if (!input) return {};
            std::array<char, 16384> buffer{};
            std::string text;
            while (input) {
                input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
                const auto read = static_cast<std::size_t>(input.gcount());
                if (read > bound - text.size()) return {};
                text.append(buffer.data(), read);
            }
            if (!input.eof()) return {};
            return text;
        },
        [directory](std::string_view text) {
            if (directory.empty() || text.size() > weather::LocalObservationMaxBytes) return false;
            std::error_code error;
            std::filesystem::create_directories(directory, error);
            if (error) return false;
            const auto target = directory / L"weather-local-observation.json";
            static std::atomic<unsigned> sequence{0};
            const auto temporary = target.wstring() + L".tmp-" + std::to_wstring(GetCurrentProcessId()) +
                L"-" + std::to_wstring(++sequence);
            const auto handle = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr,
                CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (handle == INVALID_HANDLE_VALUE) return false;
            DWORD written = 0;
            bool success = WriteFile(handle, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) &&
                written == text.size() && FlushFileBuffers(handle);
            if (!CloseHandle(handle)) success = false;
            if (success) success = MoveFileExW(temporary.c_str(), target.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
            if (!success) DeleteFileW(temporary.c_str());
            return success;
        }
    };
}
weather::Millis WeatherNow() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}
std::unique_ptr<IWeatherBackend> CreateWeatherBackend(WeatherLocalStore store, weather::Clock clock) {
    return std::make_unique<LocalBackend>(std::move(store), std::move(clock));
}
}
