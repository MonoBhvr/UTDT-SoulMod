#include "SoulMod/RuntimeHookExecutor.hpp"

#include <algorithm>
#include <iostream>
#include <map>
#include <string>
#include <vector>

namespace {

using BuiltinRoutine = void(*)(YYTK::RValue*, YYTK::CInstance*, YYTK::CInstance*, int, YYTK::RValue*);
using ScriptRoutine = YYTK::RValue&(*)(YYTK::CInstance*, YYTK::CInstance*, YYTK::RValue&, int, YYTK::RValue**);

int failures = 0;
int originalCalls = 0;

void Require(bool condition, const char* message) {
    if (!condition) { std::cerr << "FAIL: " << message << '\n'; ++failures; }
}

void OriginalBuiltin(YYTK::RValue* result, YYTK::CInstance*, YYTK::CInstance*, int, YYTK::RValue*) {
    ++originalCalls;
    *result = YYTK::RValue(42.0);
}

YYTK::RValue& OriginalScript(YYTK::CInstance*, YYTK::CInstance*, YYTK::RValue& result, int, YYTK::RValue**) {
    ++originalCalls;
    result = YYTK::RValue(42.0);
    return result;
}

class Host final : public SoulMod::RuntimeHookHost {
public:
    std::vector<std::string> events;
    std::map<std::string, SoulMod::RuntimeRoutine> routines;
    std::map<std::string, void*> callbacks;
    std::map<std::string, void*> originals;
    std::string removalFailureIdentifier;

    bool ResolveRoutine(std::string_view name, SoulMod::RuntimeRoutine& routine) override {
        const auto found = routines.find(std::string(name));
        if (found == routines.end()) return false;
        routine = found->second;
        return true;
    }

    bool CreateRuntimeHook(std::string_view identifier, const SoulMod::RuntimeRoutine& target, void* callback, void*& original) override {
        callbacks[std::string(identifier)] = callback;
        original = target.address;
        originals[std::string(identifier)] = original;
        return true;
    }

    bool RemoveRuntimeHook(std::string_view identifier) override {
        if (identifier == removalFailureIdentifier) return false;
        callbacks.erase(std::string(identifier));
        originals.erase(std::string(identifier));
        return true;
    }

    bool InvokeRoutine(const SoulMod::RuntimeRoutine& routine, SoulMod::HookInvocation& invocation) override {
        for (const auto& [name, candidate] : routines) {
            if (candidate.address != routine.address) continue;
            if (name.starts_with("payload.")) {
                events.push_back(name);
                if (name == "payload.reenter") Invoke("builtin.target");
            } else if (routine.kind == SoulMod::RuntimeRoutineKind::Builtin) {
                reinterpret_cast<BuiltinRoutine>(routine.address)(invocation.result, invocation.self, invocation.other,
                    invocation.argumentCount, invocation.arguments);
            } else {
                std::vector<YYTK::RValue*> arguments;
                for (int index = 0; index < invocation.argumentCount; ++index) arguments.push_back(&invocation.arguments[index]);
                reinterpret_cast<ScriptRoutine>(routine.address)(invocation.self, invocation.other, *invocation.result,
                    invocation.argumentCount, arguments.empty() ? nullptr : arguments.data());
            }
            return true;
        }
        return false;
    }

    YYTK::RValue Invoke(const std::string& target) {
        YYTK::RValue result(-1.0);
        const auto routine = routines.at(target);
        void* callback = callbacks.at("soulmod.operation." + target);
        if (routine.kind == SoulMod::RuntimeRoutineKind::Builtin) {
            reinterpret_cast<BuiltinRoutine>(callback)(&result, nullptr, nullptr, 0, nullptr);
        } else {
            reinterpret_cast<ScriptRoutine>(callback)(nullptr, nullptr, result, 0, nullptr);
        }
        return result;
    }
};

void Reset(Host& host) {
    SoulMod::RuntimeHookExecutor::Instance().UninstallAll();
    SoulMod::RuntimeHookExecutor::Instance().Detach();
    SoulMod::HookManager::Instance().RemoveAllHooks();
    host.routines = {
        { "builtin.target", { SoulMod::RuntimeRoutineKind::Builtin, reinterpret_cast<void*>(OriginalBuiltin) } },
        { "script.target", { SoulMod::RuntimeRoutineKind::Script, reinterpret_cast<void*>(OriginalScript) } },
        { "payload.first", { SoulMod::RuntimeRoutineKind::Builtin, reinterpret_cast<void*>(1) } },
        { "payload.second", { SoulMod::RuntimeRoutineKind::Builtin, reinterpret_cast<void*>(2) } },
        { "payload.after", { SoulMod::RuntimeRoutineKind::Script, reinterpret_cast<void*>(3) } },
        { "payload.replace", { SoulMod::RuntimeRoutineKind::Script, reinterpret_cast<void*>(4) } },
        { "payload.reenter", { SoulMod::RuntimeRoutineKind::Builtin, reinterpret_cast<void*>(5) } },
    };
    host.events.clear();
    host.removalFailureIdentifier.clear();
    originalCalls = 0;
    SoulMod::RuntimeHookExecutor::Instance().Attach(host);
}

void Test_before_after_order_and_script_abi() {
    Host host;
    Reset(host);
    auto& executor = SoulMod::RuntimeHookExecutor::Instance();
    Require(executor.Register("hook.before", "builtin.target", "payload.second", "second", 20).success(), "second before hook registers");
    Require(executor.Register("hook.before", "builtin.target", "payload.first", "first", 10).success(), "first before hook registers");
    Require(executor.Register("hook.after", "builtin.target", "payload.after", "after", 30).success(), "after hook registers");
    host.Invoke("builtin.target");
    Require(host.events == std::vector<std::string>{ "payload.first", "payload.second", "payload.after" }, "before and after payloads run in priority order around original");
    Require(originalCalls == 1, "before/after chain calls original exactly once");

    Reset(host);
    Require(executor.Register("hook.before", "script.target", "payload.first", "script", 1).success(), "script target registers with script ABI");
    Require(host.Invoke("script.target").ToDouble() == 42.0 && originalCalls == 1, "script detour invokes script original");
    executor.UninstallAll();
    executor.Detach();
}

void Test_replace_reentrancy_missing_and_uninstall() {
    Host host;
    Reset(host);
    auto& executor = SoulMod::RuntimeHookExecutor::Instance();
    Require(executor.Register("hook.replace", "builtin.target", "payload.replace", "replace", 1).success(), "replace hook registers");
    host.Invoke("builtin.target");
    Require(host.events == std::vector<std::string>{ "payload.replace" } && originalCalls == 0, "replace payload short-circuits original");

    Reset(host);
    Require(executor.Register("hook.before", "builtin.target", "payload.reenter", "reentry", 1).success(), "reentrant payload registers");
    host.Invoke("builtin.target");
    Require(originalCalls == 2, "same-target reentry bypasses callbacks and reaches original once per invocation");
    Require(host.events == std::vector<std::string>{ "payload.reenter" }, "reentry guard suppresses recursive payload dispatch");

    const auto missing = executor.Register("hook.before", "missing.target", "payload.first", "missing", 1);
    Require(missing.outcome == SoulMod::HookRegistrationOutcome::MissingTarget && !missing.reason.empty(), "missing target returns typed capability failure");
    const auto missingPayload = executor.Register("hook.before", "builtin.target", "payload.missing", "missing", 1);
    Require(missingPayload.outcome == SoulMod::HookRegistrationOutcome::MissingPayload, "missing payload returns typed capability failure");
    executor.UninstallAll();
    Require(host.callbacks.empty() && executor.InstalledTargetCount() == 0 && SoulMod::HookManager::Instance().GetActiveHookCount() == 0,
        "uninstall removes physical and logical hooks");
    executor.Detach();
}

void Test_restore_state_rebuilds_physical_hooks() {
    Host host;
    Reset(host);
    auto& executor = SoulMod::RuntimeHookExecutor::Instance();
    Require(executor.Register("hook.before", "builtin.target", "payload.first", "baseline", 1).success(), "baseline hook registers");
    const SoulMod::HookManager::State baseline = SoulMod::HookManager::Instance().CaptureState();
    Require(executor.Register("hook.after", "script.target", "payload.after", "temporary", 2).success(), "temporary hook registers");
    std::string error;
    Require(executor.RestoreState(baseline, error), "rollback state restores through executor");
    Require(executor.InstalledTargetCount() == 1 && host.callbacks.contains("soulmod.operation.builtin.target") &&
        !host.callbacks.contains("soulmod.operation.script.target"), "rollback removes temporary target and reinstalls baseline target");
    host.events.clear(); originalCalls = 0;
    host.Invoke("builtin.target");
    Require(host.events == std::vector<std::string>{ "payload.first" } && originalCalls == 1, "restored hook remains callable");
    executor.UninstallAll(); executor.Detach();
}

void Test_uninstall_failure_retains_physical_and_logical_binding() {
    Host host;
    Reset(host);
    auto& executor = SoulMod::RuntimeHookExecutor::Instance();
    Require(executor.Register("hook.before", "builtin.target", "payload.first", "retained", 1).success(),
        "hook registers before failed-removal test");
    host.removalFailureIdentifier = "soulmod.operation.builtin.target";

    executor.UninstallAll();

    Require(host.callbacks.contains(host.removalFailureIdentifier) && executor.InstalledTargetCount() == 1 &&
            SoulMod::HookManager::Instance().GetActiveHookCount() == 1,
        "failed removal retains the installed physical and logical binding for retry");
    host.removalFailureIdentifier.clear();
    Require(executor.UninstallAll() && host.callbacks.empty() && executor.InstalledTargetCount() == 0 &&
            SoulMod::HookManager::Instance().GetActiveHookCount() == 0,
        "a later successful removal clears the retained binding");
    executor.Detach();
}

}

int main() {
    Test_before_after_order_and_script_abi();
    Test_replace_reentrancy_missing_and_uninstall();
    Test_restore_state_rebuilds_physical_hooks();
    Test_uninstall_failure_retains_physical_and_logical_binding();
    SoulMod::RuntimeHookExecutor::Instance().UninstallAll();
    SoulMod::RuntimeHookExecutor::Instance().Detach();
    if (failures != 0) return 1;
    std::cout << "RESULT: PASS (functional named runtime hook executor)\n";
    return 0;
}
