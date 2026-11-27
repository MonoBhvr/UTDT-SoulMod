#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace SoulMod {

enum class SpriteBindingOutcome {
    Bound,
    MissingTarget,
    LoadFailed,
};

struct SpriteBindingResult {
    SpriteBindingOutcome outcome = SpriteBindingOutcome::Bound;
    std::string targetName;

    bool success() const { return outcome == SpriteBindingOutcome::Bound; }
};

struct SpriteRegistration {
    std::string targetName;
    std::filesystem::path assetPath;
    std::optional<int32_t> frame;
    std::string modId;

    bool operator==(const SpriteRegistration&) const = default;
};

struct ResolvedSpriteReplacement {
    int32_t replacementId;
    std::optional<int32_t> frame;

    bool operator==(const ResolvedSpriteReplacement&) const = default;
};

class SpriteManager {
public:
    struct State {
        std::vector<SpriteRegistration> registrations;
        std::unordered_map<int32_t, ResolvedSpriteReplacement> resolvedReplacements;
    };

    static SpriteManager& Instance();

    void RegisterReplacement(std::string targetName, std::filesystem::path assetPath,
        std::optional<int32_t> frame, std::string modId);
    SpriteBindingResult BindReplacements(
        const std::function<std::optional<int32_t>(const std::string&)>& resolveAssetIndex,
        const std::function<std::optional<int32_t>(const std::filesystem::path&)>& addSprite,
        const std::function<void(int32_t)>& removeSprite);
    std::optional<int32_t> ReplacementFor(int32_t originalId, int32_t frame) const;
    bool HasRegistrations() const;
    bool HasResolvedReplacements() const;

    State CaptureState() const;
    void RestoreState(State state);
    void Clear();

private:
    SpriteManager() = default;

    std::vector<SpriteRegistration> registrations_;
    std::unordered_map<int32_t, ResolvedSpriteReplacement> resolvedReplacements_;
    mutable std::mutex mutex_;
};

}
