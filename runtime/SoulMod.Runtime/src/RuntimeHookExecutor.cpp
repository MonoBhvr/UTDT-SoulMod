#include "SoulMod/RuntimeHookExecutor.hpp"

#include "SoulMod/Logger.hpp"

#include <algorithm>
#include <array>
#include <utility>
#include <vector>

namespace SoulMod {
namespace {

thread_local std::array<bool, 64> activeDispatches{};

class DispatchScope final {
public:
    explicit DispatchScope(const size_t slot) : slot_(slot) { activeDispatches[slot_] = true; }
    ~DispatchScope() { activeDispatches[slot_] = false; }
private:
    size_t slot_;
};

}

RuntimeHookExecutor& RuntimeHookExecutor::Instance() {
    static RuntimeHookExecutor executor;
    return executor;
}

void RuntimeHookExecutor::Attach(RuntimeHookHost& host) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    host_ = &host;
}

void RuntimeHookExecutor::Detach() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (InstalledTargetCount() == 0) host_ = nullptr;
}

template<size_t Slot>
void RuntimeHookExecutor::BuiltinThunk(
    YYTK::RValue* result,
    YYTK::CInstance* self,
    YYTK::CInstance* other,
    const int argumentCount,
    YYTK::RValue* arguments) {
    HookInvocation invocation{ result, self, other, argumentCount, arguments };
    Instance().Dispatch(Slot, invocation);
}

template<size_t Slot>
YYTK::RValue& RuntimeHookExecutor::ScriptThunk(
    YYTK::CInstance* self,
    YYTK::CInstance* other,
    YYTK::RValue& result,
    const int argumentCount,
    YYTK::RValue** arguments) {
    std::vector<YYTK::RValue> values;
    values.reserve(static_cast<size_t>(std::max(argumentCount, 0)));
    for (int index = 0; index < argumentCount; ++index) values.push_back(*arguments[index]);
    HookInvocation invocation{ &result, self, other, argumentCount, values.empty() ? nullptr : values.data() };
    Instance().Dispatch(Slot, invocation);
    for (int index = 0; index < argumentCount; ++index) *arguments[index] = values[static_cast<size_t>(index)];
    return result;
}

template<size_t... Slots>
auto BuiltinThunks(std::index_sequence<Slots...>) {
    return std::array<void*, sizeof...(Slots)>{ reinterpret_cast<void*>(&RuntimeHookExecutor::BuiltinThunk<Slots>)... };
}

template<size_t... Slots>
auto ScriptThunks(std::index_sequence<Slots...>) {
    return std::array<void*, sizeof...(Slots)>{ reinterpret_cast<void*>(&RuntimeHookExecutor::ScriptThunk<Slots>)... };
}

HookRegistrationResult RuntimeHookExecutor::Register(
    const std::string_view operationType,
    std::string targetName,
    std::string payloadName,
    std::string modId,
    const int32_t priority) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (host_ == nullptr) return { HookRegistrationOutcome::InstallFailed, "runtime hook host is not attached" };

    RuntimeRoutine target{};
    if (!host_->ResolveRoutine(targetName, target)) {
        return { HookRegistrationOutcome::MissingTarget, "named hook target is unavailable: " + targetName };
    }
    RuntimeRoutine payload{};
    if (payloadName.empty() || !host_->ResolveRoutine(payloadName, payload)) {
        return { HookRegistrationOutcome::MissingPayload, "named hook payload is unavailable: " + payloadName };
    }

    auto binding = std::find_if(bindings_.begin(), bindings_.end(), [&](const Binding& candidate) {
        return candidate.active && candidate.targetName == targetName;
    });
    bool created = false;
    if (binding == bindings_.end()) {
        binding = std::find_if(bindings_.begin(), bindings_.end(), [](const Binding& candidate) { return !candidate.active; });
        if (binding == bindings_.end()) return { HookRegistrationOutcome::CapacityExceeded, "runtime hook target capacity exceeded" };
        const size_t slot = static_cast<size_t>(binding - bindings_.begin());
        static const auto builtinThunks = BuiltinThunks(std::make_index_sequence<MaxBindings>{});
        static const auto scriptThunks = ScriptThunks(std::make_index_sequence<MaxBindings>{});
        binding->targetName = targetName;
        binding->identifier = "soulmod.operation." + targetName;
        binding->kind = target.kind;
        if (!host_->CreateRuntimeHook(binding->identifier, target,
                target.kind == RuntimeRoutineKind::Builtin ? builtinThunks[slot] : scriptThunks[slot], binding->original) ||
            binding->original == nullptr) {
            if (binding->original != nullptr) host_->RemoveRuntimeHook(binding->identifier);
            *binding = {};
            return { HookRegistrationOutcome::InstallFailed, "failed to install named runtime hook: " + targetName };
        }
        binding->active = true;
        created = true;
    } else if (binding->kind != target.kind) {
        return { HookRegistrationOutcome::InstallFailed, "named runtime hook ABI changed: " + targetName };
    }

    HookCallback callback = [this, payload](void* context) {
        auto* invocation = static_cast<HookInvocation*>(context);
        host_->InvokeRoutine(payload, *invocation);
    };
    bool registered = false;
    if (operationType == "hook.before") registered = HookManager::Instance().RegisterBeforeHook(targetName, modId, priority, std::move(callback));
    else if (operationType == "hook.after") registered = HookManager::Instance().RegisterAfterHook(targetName, modId, priority, std::move(callback));
    else if (operationType == "hook.replace") registered = HookManager::Instance().RegisterReplaceHook(targetName, modId, priority, std::move(callback));
    if (!registered) {
        if (created) { host_->RemoveRuntimeHook(binding->identifier); *binding = {}; }
        return { HookRegistrationOutcome::Conflict, "runtime hook registration conflicts on target: " + targetName };
    }
    return {};
}

void RuntimeHookExecutor::Dispatch(const size_t slot, HookInvocation& invocation) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    Binding& binding = bindings_[slot];
    if (!binding.active || binding.original == nullptr || host_ == nullptr) return;
    const RuntimeRoutine original{ binding.kind, binding.original };
    if (activeDispatches[slot]) {
        host_->InvokeRoutine(original, invocation);
        return;
    }
    DispatchScope scope(slot);
    HookManager::Instance().DispatchBefore(binding.targetName, &invocation);
    if (!HookManager::Instance().DispatchReplace(binding.targetName, &invocation)) host_->InvokeRoutine(original, invocation);
    HookManager::Instance().DispatchAfter(binding.targetName, &invocation);
}

bool RuntimeHookExecutor::RestoreState(HookManager::State state, std::string& error) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (!UninstallAll()) {
        error = "failed to uninstall existing named runtime hooks before restoring state";
        return false;
    }
    HookManager::Instance().RestoreState(std::move(state));
    const HookManager::State restored = HookManager::Instance().CaptureState();
    std::vector<std::string> targets;
    const auto collect = [&targets](const std::vector<HookEntry>& hooks) {
        for (const HookEntry& entry : hooks) if (std::find(targets.begin(), targets.end(), entry.functionName) == targets.end()) targets.push_back(entry.functionName);
    };
    collect(restored.beforeHooks); collect(restored.afterHooks); collect(restored.replaceHooks);
    for (const std::string& targetName : targets) {
        RuntimeRoutine target{};
        if (host_ == nullptr || !host_->ResolveRoutine(targetName, target)) { error = "failed to restore named hook target: " + targetName; return false; }
        auto binding = std::find_if(bindings_.begin(), bindings_.end(), [](const Binding& candidate) { return !candidate.active; });
        if (binding == bindings_.end()) {
            error = "runtime hook target capacity exceeded during restore";
            UninstallAll();
            return false;
        }
        const size_t slot = static_cast<size_t>(binding - bindings_.begin());
        static const auto builtinThunks = BuiltinThunks(std::make_index_sequence<MaxBindings>{});
        static const auto scriptThunks = ScriptThunks(std::make_index_sequence<MaxBindings>{});
        binding->targetName = targetName; binding->identifier = "soulmod.operation." + targetName; binding->kind = target.kind;
        if (!host_->CreateRuntimeHook(binding->identifier, target, target.kind == RuntimeRoutineKind::Builtin ? builtinThunks[slot] : scriptThunks[slot], binding->original) || binding->original == nullptr) {
            error = "failed to restore named runtime hook: " + targetName; UninstallAll(); return false;
        }
        binding->active = true;
    }
    return true;
}

bool RuntimeHookExecutor::UninstallAll() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    bool removedAll = true;
    for (auto binding = bindings_.rbegin(); binding != bindings_.rend(); ++binding) {
        if (!binding->active) continue;
        if (host_ == nullptr || !host_->RemoveRuntimeHook(binding->identifier)) {
            removedAll = false;
            continue;
        }
        HookManager::Instance().RemoveHooksForTarget(binding->targetName);
        *binding = {};
    }
    return removedAll;
}

size_t RuntimeHookExecutor::InstalledTargetCount() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return static_cast<size_t>(std::count_if(bindings_.begin(), bindings_.end(), [](const Binding& binding) { return binding.active; }));
}

}
