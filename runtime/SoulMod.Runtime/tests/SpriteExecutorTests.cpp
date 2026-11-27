#include "SoulMod/SpriteManager.hpp"
#include "SoulMod/SpriteRenderHook.hpp"

#include <filesystem>
#include <iostream>
#include <map>
#include <optional>
#include <vector>

namespace {

using Routine = void(*)(YYTK::RValue*, YYTK::CInstance*, YYTK::CInstance*, int, YYTK::RValue*);

int failures = 0;
int originalCalls = 0;
std::vector<double> renderedArguments;

void Require(const bool condition, const char* message) {
    if (!condition) { std::cerr << "FAIL: " << message << '\n'; ++failures; }
}

void OriginalDrawSprite(YYTK::RValue*, YYTK::CInstance*, YYTK::CInstance*, const int count, YYTK::RValue* arguments) {
    ++originalCalls;
    renderedArguments.clear();
    for (int index = 0; index < count; ++index) renderedArguments.push_back(arguments[index].ToDouble());
}

class Host final : public SoulMod::SpriteRenderHookHost {
public:
    void* FindNamedRoutine(const std::string_view name) override {
        return name == "draw_sprite" && available ? reinterpret_cast<void*>(OriginalDrawSprite) : nullptr;
    }

    bool CreateHook(const std::string_view identifier, void*, void* callback, void*& original) override {
        created = identifier == "draw_sprite";
        if (!created) return false;
        detour = callback;
        original = reinterpret_cast<void*>(OriginalDrawSprite);
        return true;
    }

    bool RemoveHook(const std::string_view identifier) override {
        removed = identifier == "draw_sprite";
        return removed;
    }

    void Render(const int spriteId, const int frame) const {
        YYTK::RValue arguments[] { YYTK::RValue(static_cast<double>(spriteId)), YYTK::RValue(static_cast<double>(frame)), YYTK::RValue(7.0) };
        reinterpret_cast<Routine>(detour)(nullptr, nullptr, nullptr, 3, arguments);
    }

    bool available = true;
    bool created = false;
    bool removed = false;
    void* detour = nullptr;
};

void Reset() {
    SoulMod::SpriteRenderHook::Instance().Uninstall();
    SoulMod::SpriteManager::Instance().Clear();
    originalCalls = 0;
    renderedArguments.clear();
}

void Test_semantic_binding_and_consumption_redirect() {
    Reset();
    SoulMod::SpriteManager::Instance().RegisterReplacement("spr_hero", "synthetic-hero.png", std::nullopt, "sprite.test");
    const auto result = SoulMod::SpriteManager::Instance().BindReplacements(
        [](const std::string& name) -> std::optional<int32_t> { return name == "spr_hero" ? std::optional<int32_t>(41) : std::nullopt; },
        [](const std::filesystem::path& path) -> std::optional<int32_t> { return path.filename() == "synthetic-hero.png" ? std::optional<int32_t>(99) : std::nullopt; },
        [](int32_t) {});
    Require(result.success(), "named target binds through semantic asset_get_index resolution");

    Host host;
    Require(SoulMod::SpriteRenderHook::Instance().Install(host) && host.created, "draw_sprite consumption seam installs");
    host.Render(41, 3);
    Require(originalCalls == 1 && renderedArguments == std::vector<double>{ 99.0, 3.0, 7.0 }, "bound sprite redirects only the asset argument at consumption");
    SoulMod::SpriteRenderHook::Instance().Uninstall();
}

void Test_frame_binding_and_original_behavior() {
    Reset();
    SoulMod::SpriteManager::Instance().RegisterReplacement("spr_hero", "synthetic-frame.png", 2, "sprite.test");
    Require(SoulMod::SpriteManager::Instance().BindReplacements(
        [](const std::string&) { return std::optional<int32_t>(17); },
        [](const std::filesystem::path&) { return std::optional<int32_t>(23); },
        [](int32_t) {}).success(), "frame fixture binds");
    Host host;
    Require(SoulMod::SpriteRenderHook::Instance().Install(host), "frame fixture installs consumption seam");
    host.Render(17, 1);
    Require(renderedArguments == std::vector<double>{ 17.0, 1.0, 7.0 }, "unmatched frame preserves original render");
    host.Render(17, 2);
    Require(renderedArguments == std::vector<double>{ 23.0, 2.0, 7.0 }, "matched frame redirects render");
    SoulMod::SpriteRenderHook::Instance().Uninstall();
}

void Test_missing_target_rolls_back_without_redirect() {
    Reset();
    SoulMod::SpriteManager::Instance().RegisterReplacement("spr_hero", "synthetic-hero.png", std::nullopt, "sprite.test");
    SoulMod::SpriteManager::Instance().RegisterReplacement("spr_missing", "synthetic-missing.png", std::nullopt, "sprite.test");
    std::vector<int32_t> removed;
    const auto result = SoulMod::SpriteManager::Instance().BindReplacements(
        [](const std::string& name) -> std::optional<int32_t> { return name == "spr_hero" ? std::optional<int32_t>(41) : std::nullopt; },
        [](const std::filesystem::path&) { return std::optional<int32_t>(99); },
        [&removed](const int32_t id) { removed.push_back(id); });
    Require(result.outcome == SoulMod::SpriteBindingOutcome::MissingTarget && result.targetName == "spr_missing", "missing semantic target has typed failure");
    Require(removed == std::vector<int32_t>{ 99 }, "failed binding removes added sprites before publication");
    Require(!SoulMod::SpriteManager::Instance().ReplacementFor(41, 0).has_value(), "failed binding publishes no redirect");
}

void Test_transaction_state_restores_original_behavior() {
    Reset();
    SoulMod::SpriteManager::Instance().RegisterReplacement("spr_baseline", "baseline.png", std::nullopt, "sprite.test");
    const SoulMod::SpriteManager::State baseline = SoulMod::SpriteManager::Instance().CaptureState();
    SoulMod::SpriteManager::Instance().RegisterReplacement("spr_temporary", "temporary.png", std::nullopt, "sprite.test");
    SoulMod::SpriteManager::Instance().RestoreState(baseline);
    Require(SoulMod::SpriteManager::Instance().BindReplacements(
        [](const std::string& name) { return name == "spr_baseline" ? std::optional<int32_t>(8) : std::nullopt; },
        [](const std::filesystem::path&) { return std::optional<int32_t>(18); },
        [](int32_t) {}).success(), "restored baseline rebinds");
    Require(!SoulMod::SpriteManager::Instance().ReplacementFor(9, 0).has_value(), "rollback leaves non-target original behavior intact");
}

}

int main() {
    Test_semantic_binding_and_consumption_redirect();
    Test_frame_binding_and_original_behavior();
    Test_missing_target_rolls_back_without_redirect();
    Test_transaction_state_restores_original_behavior();
    SoulMod::SpriteRenderHook::Instance().Uninstall();
    SoulMod::SpriteManager::Instance().Clear();
    if (failures != 0) return 1;
    std::cout << "RESULT: PASS (semantic sprite executor)\n";
    return 0;
}
