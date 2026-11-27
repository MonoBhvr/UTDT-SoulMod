#include "SoulMod/StringManager.hpp"
#include "SoulMod/Logger.hpp"
#include <utility>

namespace SoulMod {

StringManager& StringManager::Instance() {
    static StringManager instance;
    return instance;
}

std::optional<StringConflict> StringManager::RegisterStringReplacement(
    const std::string& originalText,
    const std::string& replacementText,
    const std::string& modId) {
    return RegisterStrings({ { originalText, replacementText } }, modId);
}

std::optional<StringConflict> StringManager::RegisterStrings(
    const std::vector<StringWrite>& writes,
    const std::string& modId,
    const bool visible) {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::unordered_map<std::string, StringRegistration> pending;
    for (const StringWrite& write : writes) {
        const auto existing = m_stringMap.find(write.key);
        if (existing != m_stringMap.end()) {
            if (existing->second.modId == modId && existing->second.replacementText == write.replacementText) continue;
            return StringConflict{ write.key, existing->second.modId, modId };
        }
        if (!pending.emplace(write.key, StringRegistration{ write.replacementText, modId, visible }).second) {
            return StringConflict{ write.key, modId, modId };
        }
    }

    for (auto& [key, registration] : pending) {
        Logger::Instance().Debug("Registered string replacement key=" + key + " mod=" + modId);
        m_stringMap.emplace(std::move(key), std::move(registration));
    }
    return std::nullopt;
}

void StringManager::SetStringsVisible(
    const std::vector<StringWrite>& writes,
    const std::string& modId,
    const bool visible) {
    std::lock_guard<std::mutex> lock(m_mutex);
    for (const StringWrite& write : writes) {
        const auto existing = m_stringMap.find(write.key);
        if (existing != m_stringMap.end() && existing->second.modId == modId &&
            existing->second.replacementText == write.replacementText) {
            existing->second.visible = visible;
        }
    }
}

void StringManager::UnregisterStrings(const std::vector<StringWrite>& writes, const std::string& modId) {
    std::lock_guard<std::mutex> lock(m_mutex);
    for (const StringWrite& write : writes) {
        const auto existing = m_stringMap.find(write.key);
        if (existing != m_stringMap.end() && existing->second.modId == modId &&
            existing->second.replacementText == write.replacementText) {
            m_stringMap.erase(existing);
        }
    }
}

std::optional<std::string> StringManager::GetReplacement(const std::string& originalText) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_stringMap.find(originalText);
    if (it != m_stringMap.end() && it->second.visible) {
        return it->second.replacementText;
    }
    return std::nullopt;
}

size_t StringManager::GetReplacementCount() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_stringMap.size();
}

StringManager::State StringManager::CaptureState() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return { m_stringMap };
}

void StringManager::RestoreState(State state) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_stringMap = std::move(state.entries);
}

void StringManager::Clear() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_stringMap.clear();
}

} // namespace SoulMod
