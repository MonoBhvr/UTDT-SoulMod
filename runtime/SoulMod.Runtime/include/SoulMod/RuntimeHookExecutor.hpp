#pragma once

#include "SoulMod/HookManager.hpp"

#include <YYToolkit/YYTK_Shared.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>

namespace SoulMod {

enum class RuntimeRoutineKind {
    Builtin,
    Script,
};

struct RuntimeRoutine {
    RuntimeRoutineKind kind;
    void* address;
};

struct HookInvocation {
    YYTK::RValue* result;
    YYTK::CInstance* self;
    YYTK::CInstance* other;
    int argumentCount;
    YYTK::RValue* arguments;
};

class RuntimeHookHost {
public:
    virtual ~RuntimeHookHost() = default;
    virtual bool ResolveRoutine(std::string_view name, RuntimeRoutine& routine) = 0;
    virtual bool CreateRuntimeHook(
        std::string_view identifier,
        const RuntimeRoutine& target,
        void* callback,
        void*& original) = 0;
    virtual bool RemoveRuntimeHook(std::string_view identifier) = 0;
    virtual bool InvokeRoutine(const RuntimeRoutine& routine, HookInvocation& invocation) = 0;
};

enum class HookRegistrationOutcome {
    Registered,
    MissingTarget,
    MissingPayload,
    InstallFailed,
    Conflict,
    CapacityExceeded,
};

struct HookRegistrationResult {
    HookRegistrationOutcome outcome = HookRegistrationOutcome::Registered;
    std::string reason;
    bool success() const { return outcome == HookRegistrationOutcome::Registered; }
};

class RuntimeHookExecutor {
public:
    static RuntimeHookExecutor& Instance();

    void Attach(RuntimeHookHost& host);
    void Detach();
    HookRegistrationResult Register(
        std::string_view operationType,
        std::string targetName,
        std::string payloadName,
        std::string modId,
        int32_t priority);
    bool RestoreState(HookManager::State state, std::string& error);
    bool UninstallAll();
    size_t InstalledTargetCount() const;

    template<size_t Slot>
    static void BuiltinThunk(YYTK::RValue*, YYTK::CInstance*, YYTK::CInstance*, int, YYTK::RValue*);
    template<size_t Slot>
    static YYTK::RValue& ScriptThunk(YYTK::CInstance*, YYTK::CInstance*, YYTK::RValue&, int, YYTK::RValue**);

private:
    RuntimeHookExecutor() = default;
    void Dispatch(size_t slot, HookInvocation& invocation);

    struct Binding {
        bool active = false;
        std::string targetName;
        std::string identifier;
        RuntimeRoutineKind kind = RuntimeRoutineKind::Builtin;
        void* original = nullptr;
    };
    static constexpr size_t MaxBindings = 64;
    mutable std::recursive_mutex mutex_;
    RuntimeHookHost* host_ = nullptr;
    std::array<Binding, MaxBindings> bindings_{};
};

}
