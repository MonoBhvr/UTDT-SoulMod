#include "SoulMod/HookManager.hpp"
#include "SoulMod/Logger.hpp"
#include <algorithm>
#include <sstream>
#include <utility>

namespace SoulMod {

HookManager& HookManager::Instance() {
    static HookManager instance;
    return instance;
}

bool HookManager::RegisterBeforeHook(const std::string& functionName, const std::string& modId, int32_t priority, HookCallback callback) {
    if (!callback) return false;
    std::lock_guard<std::mutex> lock(m_mutex);
    m_beforeHooks.push_back({ functionName, modId, priority, callback });
    
    std::stringstream ss;
    ss << "Registered 'before' hook on [" << functionName << "] for Mod [" << modId << "] (Priority: " << priority << ")";
    Logger::Instance().Info(ss.str());
    return true;
}

bool HookManager::RegisterAfterHook(const std::string& functionName, const std::string& modId, int32_t priority, HookCallback callback) {
    if (!callback) return false;
    std::lock_guard<std::mutex> lock(m_mutex);
    m_afterHooks.push_back({ functionName, modId, priority, callback });
    
    std::stringstream ss;
    ss << "Registered 'after' hook on [" << functionName << "] for Mod [" << modId << "] (Priority: " << priority << ")";
    Logger::Instance().Info(ss.str());
    return true;
}

bool HookManager::RegisterReplaceHook(const std::string& functionName, const std::string& modId, int32_t priority, HookCallback callback) {
    if (!callback) return false;
    std::lock_guard<std::mutex> lock(m_mutex);
    
    for (const auto& entry : m_replaceHooks) {
        if (entry.functionName == functionName) {
            std::stringstream ss;
            ss << "CONFLICT: Function [" << functionName << "] already has a replace hook registered by Mod [" 
               << entry.modId << "]. Mod [" << modId << "] cannot overwrite it!";
            Logger::Instance().Error(ss.str());
            return false;
        }
    }

    m_replaceHooks.push_back({ functionName, modId, priority, callback });
    
    std::stringstream ss;
    ss << "Registered 'replace' hook on [" << functionName << "] for Mod [" << modId << "]";
    Logger::Instance().Info(ss.str());
    return true;
}

namespace {

std::vector<HookEntry> MatchingHooks(const std::vector<HookEntry>& hooks, const std::string& functionName) {
    std::vector<HookEntry> matches;
    std::copy_if(hooks.begin(), hooks.end(), std::back_inserter(matches), [&](const HookEntry& entry) {
        return entry.functionName == functionName;
    });
    std::stable_sort(matches.begin(), matches.end(), [](const HookEntry& left, const HookEntry& right) {
        return left.priority < right.priority;
    });
    return matches;
}

}

void HookManager::DispatchBefore(const std::string& functionName, void* context) const {
    std::vector<HookEntry> matches;
    { std::lock_guard<std::mutex> lock(m_mutex); matches = MatchingHooks(m_beforeHooks, functionName); }
    for (const HookEntry& entry : matches) entry.callback(context);
}

void HookManager::DispatchAfter(const std::string& functionName, void* context) const {
    std::vector<HookEntry> matches;
    { std::lock_guard<std::mutex> lock(m_mutex); matches = MatchingHooks(m_afterHooks, functionName); }
    for (const HookEntry& entry : matches) entry.callback(context);
}

bool HookManager::DispatchReplace(const std::string& functionName, void* context) const {
    std::vector<HookEntry> matches;
    { std::lock_guard<std::mutex> lock(m_mutex); matches = MatchingHooks(m_replaceHooks, functionName); }
    if (matches.empty()) return false;
    matches.front().callback(context);
    return true;
}

size_t HookManager::GetActiveHookCount() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_beforeHooks.size() + m_afterHooks.size() + m_replaceHooks.size();
}

HookManager::State HookManager::CaptureState() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return { m_beforeHooks, m_afterHooks, m_replaceHooks };
}

void HookManager::RestoreState(State state) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_beforeHooks = std::move(state.beforeHooks);
    m_afterHooks = std::move(state.afterHooks);
    m_replaceHooks = std::move(state.replaceHooks);
}

void HookManager::RemoveHooksForTarget(const std::string& functionName) {
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto remove = [&](std::vector<HookEntry>& hooks) {
        std::erase_if(hooks, [&](const HookEntry& entry) { return entry.functionName == functionName; });
    };
    remove(m_beforeHooks);
    remove(m_afterHooks);
    remove(m_replaceHooks);
}

void HookManager::RemoveAllHooks() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_beforeHooks.clear();
    m_afterHooks.clear();
    m_replaceHooks.clear();
    Logger::Instance().Info("All runtime hooks safely uninstalled and removed.");
}

} // namespace SoulMod
