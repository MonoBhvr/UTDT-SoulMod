#pragma once

#include <string>
#include <vector>
#include <functional>
#include <mutex>
#include <cstdint>

namespace SoulMod {

using HookCallback = std::function<void(void* context)>;

struct HookEntry {
    std::string functionName;
    std::string modId;
    int32_t priority;
    HookCallback callback;
};

class HookManager {
public:
    struct State {
        std::vector<HookEntry> beforeHooks;
        std::vector<HookEntry> afterHooks;
        std::vector<HookEntry> replaceHooks;
    };

    static HookManager& Instance();

    bool RegisterBeforeHook(const std::string& functionName, const std::string& modId, int32_t priority, HookCallback callback);
    bool RegisterAfterHook(const std::string& functionName, const std::string& modId, int32_t priority, HookCallback callback);
    bool RegisterReplaceHook(const std::string& functionName, const std::string& modId, int32_t priority, HookCallback callback);

    void DispatchBefore(const std::string& functionName, void* context) const;
    void DispatchAfter(const std::string& functionName, void* context) const;
    bool DispatchReplace(const std::string& functionName, void* context) const;

    size_t GetActiveHookCount() const;
    State CaptureState() const;
    void RestoreState(State state);
    void RemoveHooksForTarget(const std::string& functionName);
    void RemoveAllHooks();

private:
    HookManager() = default;
    ~HookManager() = default;

    std::vector<HookEntry> m_beforeHooks;
    std::vector<HookEntry> m_afterHooks;
    std::vector<HookEntry> m_replaceHooks;
    mutable std::mutex m_mutex;
};

} // namespace SoulMod
