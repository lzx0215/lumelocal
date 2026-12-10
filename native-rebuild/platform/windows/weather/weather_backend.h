#pragma once
#include "platform/windows/weather/weather_worker.h"
#include <filesystem>
namespace lume::platform::windows {
struct WeatherLocalStore {
    std::function<std::optional<std::string>()> read;
    std::function<bool(std::string_view)> write;
};
WeatherLocalStore LocalWeatherStore(std::filesystem::path directory);
weather::Millis WeatherNow();
std::unique_ptr<IWeatherBackend> CreateWeatherBackend(WeatherLocalStore store, weather::Clock clock);
}
