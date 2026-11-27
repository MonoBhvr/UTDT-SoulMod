#include "SoulMod/SpriteManager.hpp"

namespace SoulMod {

SpriteManager& SpriteManager::Instance() {
    static SpriteManager instance;
    return instance;
}

void SpriteManager::RegisterReplacement(std::string targetName, std::filesystem::path assetPath,
    const std::optional<int32_t> frame, std::string modId) {
    std::lock_guard lock(mutex_);
    registrations_.push_back({ std::move(targetName), std::move(assetPath), frame, std::move(modId) });
}

SpriteBindingResult SpriteManager::BindReplacements(
    const std::function<std::optional<int32_t>(const std::string&)>& resolveAssetIndex,
    const std::function<std::optional<int32_t>(const std::filesystem::path&)>& addSprite,
    const std::function<void(int32_t)>& removeSprite) {
    std::vector<SpriteRegistration> registrations;
    {
        std::lock_guard lock(mutex_);
        registrations = registrations_;
    }

    std::unordered_map<int32_t, ResolvedSpriteReplacement> resolved;
    std::vector<int32_t> addedSprites;
    for (const SpriteRegistration& registration : registrations) {
        const std::optional<int32_t> sourceId = resolveAssetIndex(registration.targetName);
        if (!sourceId) {
            for (const int32_t spriteId : addedSprites) removeSprite(spriteId);
            return { SpriteBindingOutcome::MissingTarget, registration.targetName };
        }
        const std::optional<int32_t> replacementId = addSprite(registration.assetPath);
        if (!replacementId || !resolved.emplace(*sourceId, ResolvedSpriteReplacement{ *replacementId, registration.frame }).second) {
            if (replacementId) addedSprites.push_back(*replacementId);
            for (const int32_t spriteId : addedSprites) removeSprite(spriteId);
            return { SpriteBindingOutcome::LoadFailed, registration.targetName };
        }
        addedSprites.push_back(*replacementId);
    }

    std::lock_guard lock(mutex_);
    resolvedReplacements_ = std::move(resolved);
    return {};
}

std::optional<int32_t> SpriteManager::ReplacementFor(const int32_t originalId, const int32_t frame) const {
    std::lock_guard lock(mutex_);
    const auto found = resolvedReplacements_.find(originalId);
    if (found == resolvedReplacements_.end() || (found->second.frame && *found->second.frame != frame)) return std::nullopt;
    return found->second.replacementId;
}

bool SpriteManager::HasRegistrations() const {
    std::lock_guard lock(mutex_);
    return !registrations_.empty();
}

bool SpriteManager::HasResolvedReplacements() const {
    std::lock_guard lock(mutex_);
    return !resolvedReplacements_.empty();
}

SpriteManager::State SpriteManager::CaptureState() const {
    std::lock_guard lock(mutex_);
    return { registrations_, resolvedReplacements_ };
}

void SpriteManager::RestoreState(State state) {
    std::lock_guard lock(mutex_);
    registrations_ = std::move(state.registrations);
    resolvedReplacements_ = std::move(state.resolvedReplacements);
}

void SpriteManager::Clear() {
    std::lock_guard lock(mutex_);
    registrations_.clear();
    resolvedReplacements_.clear();
}

}
