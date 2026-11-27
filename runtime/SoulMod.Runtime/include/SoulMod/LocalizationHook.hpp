#pragma once

#include <YYToolkit/YYTK_Shared.hpp>

#include <mutex>
#include <optional>
#include <string>
#include <string_view>

namespace SoulMod {

class LocalizationHookHost {
public:
    virtual ~LocalizationHookHost() = default;
    virtual void* FindNamedRoutine(std::string_view name) = 0;
    virtual bool CreateHook(
        std::string_view identifier,
        void* target,
        void* callback,
        void*& original) = 0;
    virtual bool RemoveHook(std::string_view identifier) = 0;
    virtual std::optional<std::string> ReadGlobalString(std::string_view name) = 0;
};

class LocalizationHook {
public:
    using Routine = void(*)(
        YYTK::RValue*,
        YYTK::CInstance*,
        YYTK::CInstance*,
        int,
        YYTK::RValue*);

    static LocalizationHook& Instance();
    bool Install(LocalizationHookHost& host);
    bool Uninstall();
    bool IsInstalled() const;

private:
    static void HookRoutine(
        YYTK::RValue* result,
        YYTK::CInstance* self,
        YYTK::CInstance* other,
        int argumentCount,
        YYTK::RValue* arguments);
    void Dispatch(
        YYTK::RValue* result,
        YYTK::CInstance* self,
        YYTK::CInstance* other,
        int argumentCount,
        YYTK::RValue* arguments);

    mutable std::recursive_mutex mutex_;
    LocalizationHookHost* host_ = nullptr;
    void* original_ = nullptr;
    bool installed_ = false;
};

}
