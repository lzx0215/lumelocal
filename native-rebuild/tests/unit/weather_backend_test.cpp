#include "platform/windows/weather/weather_backend.h"
#include <windows.h>
#include <cstdlib>
#include <filesystem>
#include <iostream>
using namespace lume::weather;
using namespace lume::platform::windows;
namespace {
void Expect(bool ok, const char* reason) {
    if (!ok) { std::cerr << reason << '\n'; std::exit(1); }
}
}
int main() {
    const auto now = *ParseUtc("2026-12-09T10:00:00Z");
    const std::string current = R"({"city":"Office","condition":"clear","temperature":12.5,"humidity":47,"observedAt":"2026-12-01T09:00:00Z"})";
    const auto directory = std::filesystem::temp_directory_path() /
        ("lume-offline-weather-test-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
    auto store = LocalWeatherStore(directory);
    auto backend = CreateWeatherBackend(store, [now]{return now;});
    Cancellation cancel;
    Expect(!backend->Fetch("auto", cancel).result.snapshot, "fresh install has no observation");
    Expect(store.write(current), "save local observation");
    const auto snapshot = backend->Fetch("auto",cancel).result.snapshot;
    Expect(snapshot && snapshot->source == Source::Local && snapshot->temperature == 12.5 &&
        snapshot->cityName == "Office" && snapshot->forecast.empty() && snapshot->sourceUrl.empty(),
        "read historical observation without fabricating forecasts");
    auto fresh = CreateWeatherBackend(LocalWeatherStore(directory), [now]{return now;});
    Expect(fresh->Load("auto")->validAt == *ParseUtc("2026-12-01T09:00:00Z"), "restart preserves observation time");
    const std::string extended = current.substr(0,current.size()-1) +
        R"(,"forecast":[{"date":"2026-12-10","condition":"rain","low":8,"high":15}],"hourly":[{"time":"2026-12-09T13:00","temperature":13,"condition":"rain"}]})";
    const auto forecast = ParseLocalObservation(extended,"auto",now);
    Expect(forecast && forecast->forecast.size()==1 && forecast->hourly.size()==1,"import local forecasts");
    auto invalid = current; invalid.replace(invalid.find("47"),2,"108");
    Expect(!ParseLocalObservation(invalid,"auto",now), "invalid humidity rejected");
    Expect(!ParseLocalObservation(current,"auto",1), "future observation rejected");
    Expect(!store.write(std::string(LocalObservationMaxBytes+1,'x')), "oversized write rejected");
    Expect(store.read() == current, "failed update preserves last valid bytes");
    cancel.Cancel();
    Expect(backend->Fetch("auto",cancel).result.error == ProviderError::Cancelled,"cancelled reads");
    std::filesystem::remove(directory / "weather-local-observation.json");
    std::filesystem::remove(directory);
    std::cout << "Offline weather tests passed\n";
}
