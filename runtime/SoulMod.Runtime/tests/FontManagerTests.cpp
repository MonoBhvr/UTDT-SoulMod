#include "SoulMod/FontManager.hpp"
#include "SoulMod/ModLoader.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>

namespace {

int failures = 0;
namespace fs = std::filesystem;
constexpr char AssetHash[] = "d59386e0ae435e292fbe0ebcdb954b75ed5fb3922091277cb19f798fc5d50718";

void Require(const bool condition, const char* message) {
    if (!condition) { std::cerr << "FAIL: " << message << '\n'; ++failures; }
}

SoulMod::FontRegistration Registration(const SoulMod::FontMetrics metrics = {}) {
    return { "soulmod.galmuri", "assets/Galmuri11.ttf", -1, "font.metric.fixture", 10, false, false, 32, 55203, metrics };
}

class FontPackageFixture final {
public:
    explicit FontPackageFixture(const std::string& metrics)
        : root_(fs::temp_directory_path() / ("soulmod-font-metrics-" +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) {
        fs::create_directories(root_ / "assets");
        std::ofstream(root_ / "assets" / "font.ttf", std::ios::binary) << "asset";
        std::ofstream(root_ / "manifest.json") <<
            R"({"formatVersion":1,"id":"font.metric.fixture","name":"Font","version":"1.0.0","targetFile":"data.win","operationsFile":"operations.json"})";
        std::ofstream(root_ / "operations.json") <<
            R"([{"id":"font.metric.register","operationVersion":1,"modId":"font.metric.fixture","target":{"type":"font","name":"soulmod.galmuri"},"operation":"font.register","selector":{"size":10,"bold":false,"italic":false,"first":32,"last":55203)"
            << metrics << R"(},"assetPath":"assets/font.ttf","assetSha256":")" << AssetHash <<
            R"(","reads":["asset:assets/font.ttf"],"writes":["font:soulmod.galmuri"]}])";
    }

    ~FontPackageFixture() {
        std::error_code error;
        fs::remove_all(root_, error);
    }

    const fs::path& Path() const { return root_; }

private:
    fs::path root_;
};

void Test_runtime_parser_retains_metrics_and_rejects_invalid_bounds() {
    FontPackageFixture valid(R"(,"advance":16,"width":13,"lineHeight":20,"offsetY":-2)");
    SoulMod::LoadedModPackage package;
    Require(SoulMod::ModLoader::Instance().LoadSinglePackageFromDir(valid.Path().string(), package),
        "runtime package parser must accept bounded font metrics");
    Require(package.operations.size() == 1 && package.operations.front().fontMetrics == SoulMod::FontMetrics{ 16, 13, 20, -2 },
        "runtime package parser must retain every font metric override");

    FontPackageFixture invalid(R"(,"advance":32768)");
    SoulMod::LoadedModPackage rejected;
    Require(!SoulMod::ModLoader::Instance().LoadSinglePackageFromDir(invalid.Path().string(), rejected),
        "runtime package parser must reject an out-of-range font metric");
}

void Test_omitted_metrics_preserve_galmuri_calibration_defaults() {
    SoulMod::FontManager::Instance().Clear();

    const SoulMod::FontMetricError result = SoulMod::FontManager::Instance().RegisterVirtualFont(Registration());

    const auto stored = SoulMod::FontManager::Instance().GetVirtualFontRegistration("soulmod.galmuri");
    Require(result == SoulMod::FontMetricError::None, "default Galmuri metrics must be accepted");
    Require(stored.has_value() && stored->metrics == SoulMod::FontMetrics{ 14, 12, 18, 0 },
        "omitted metric fields must retain the proven Galmuri calibration");
}

void Test_explicit_metrics_apply_after_semantic_font_creation() {
    SoulMod::FontManager::Instance().Clear();
    const SoulMod::FontMetrics metrics{ 16, 13, 20, -2 };
    Require(SoulMod::FontManager::Instance().RegisterVirtualFont(Registration(metrics)) == SoulMod::FontMetricError::None,
        "valid explicit metrics must register");
    bool fontCreated = false;

    const int32_t fontId = SoulMod::FontManager::Instance().EnsureVirtualFontId(
        "soulmod.galmuri", [&fontCreated](const SoulMod::FontRegistration& registration) -> std::optional<int32_t> {
            fontCreated = registration.fontName == "soulmod.galmuri";
            return 91;
        });

    Require(fontCreated && fontId == 91, "virtual font must be created through its semantic registration");
    Require(SoulMod::FontManager::Instance().GetAppliedFontMetrics(91) == metrics,
        "all metric overrides must be applied to fake virtual-font state after creation");
}

void Test_invalid_metric_bounds_return_typed_errors_without_storage() {
    struct InvalidCase { SoulMod::FontMetrics metrics; SoulMod::FontMetricError expected; };
    const InvalidCase cases[] = {
        { { 0, 12, 18, 0 }, SoulMod::FontMetricError::AdvanceOutOfRange },
        { { 14, 0, 18, 0 }, SoulMod::FontMetricError::WidthOutOfRange },
        { { 14, 12, 0, 0 }, SoulMod::FontMetricError::LineHeightOutOfRange },
        { { 14, 12, 18, 32768 }, SoulMod::FontMetricError::OffsetYOutOfRange },
    };

    for (const InvalidCase& invalid : cases) {
        SoulMod::FontManager::Instance().Clear();
        Require(SoulMod::FontManager::Instance().RegisterVirtualFont(Registration(invalid.metrics)) == invalid.expected,
            "invalid metric must return its typed bound error");
        Require(!SoulMod::FontManager::Instance().GetVirtualFontRegistration("soulmod.galmuri").has_value(),
            "invalid metric registration must not mutate virtual-font storage");
    }
}

void Test_failed_semantic_creation_applies_no_metric_state() {
    SoulMod::FontManager::Instance().Clear();
    Require(SoulMod::FontManager::Instance().RegisterVirtualFont(Registration()) == SoulMod::FontMetricError::None,
        "valid default registration must be stored before creation failure");

    const int32_t fontId = SoulMod::FontManager::Instance().EnsureVirtualFontId(
        "soulmod.galmuri", [](const SoulMod::FontRegistration&) -> std::optional<int32_t> { return std::nullopt; });

    Require(fontId == -1, "failed semantic font creation must remain unavailable");
    Require(!SoulMod::FontManager::Instance().GetAppliedFontMetrics(91).has_value(),
        "failed semantic font creation must not publish metric state");
}

}

int main() {
    Test_runtime_parser_retains_metrics_and_rejects_invalid_bounds();
    Test_omitted_metrics_preserve_galmuri_calibration_defaults();
    Test_explicit_metrics_apply_after_semantic_font_creation();
    Test_invalid_metric_bounds_return_typed_errors_without_storage();
    Test_failed_semantic_creation_applies_no_metric_state();
    SoulMod::FontManager::Instance().Clear();
    if (failures != 0) return 1;
    std::cout << "RESULT: PASS (font metric selector storage and semantic application)\n";
    return 0;
}
