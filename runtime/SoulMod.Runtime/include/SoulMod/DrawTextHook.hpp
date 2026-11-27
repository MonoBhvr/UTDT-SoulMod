#pragma once

#include <YYToolkit/YYTK_Shared.hpp>

#include <array>
#include <cstddef>
#include <mutex>
#include <string_view>

namespace SoulMod {

class DrawTextHookHost {
public:
    virtual ~DrawTextHookHost() = default;
    virtual void* FindNamedRoutine(std::string_view name) = 0;
    virtual bool CreateHook(
        std::string_view identifier,
        void* target,
        void* callback,
        void*& original) = 0;
    virtual bool RemoveHook(std::string_view identifier) = 0;
};

class DrawTextHook {
public:
    using Routine = void(*)(
        YYTK::RValue*,
        YYTK::CInstance*,
        YYTK::CInstance*,
        int,
        YYTK::RValue*);

    static DrawTextHook& Instance();
    bool Install(DrawTextHookHost& host);
    bool Uninstall();
    bool IsInstalled() const;
    size_t InstalledHookCount() const;

private:
    static void HookDrawText(YYTK::RValue*, YYTK::CInstance*, YYTK::CInstance*, int, YYTK::RValue*);
    static void HookDrawTextExt(YYTK::RValue*, YYTK::CInstance*, YYTK::CInstance*, int, YYTK::RValue*);
    static void HookDrawTextTransformed(YYTK::RValue*, YYTK::CInstance*, YYTK::CInstance*, int, YYTK::RValue*);
    static void HookDrawTextExtTransformed(YYTK::RValue*, YYTK::CInstance*, YYTK::CInstance*, int, YYTK::RValue*);
    static void HookDrawTextColour(YYTK::RValue*, YYTK::CInstance*, YYTK::CInstance*, int, YYTK::RValue*);
    static void HookDrawTextExtColour(YYTK::RValue*, YYTK::CInstance*, YYTK::CInstance*, int, YYTK::RValue*);
    static void HookDrawTextExtTransformedColour(YYTK::RValue*, YYTK::CInstance*, YYTK::CInstance*, int, YYTK::RValue*);
    void Dispatch(
        size_t hookIndex,
        YYTK::RValue* result,
        YYTK::CInstance* self,
        YYTK::CInstance* other,
        int argumentCount,
        YYTK::RValue* arguments);

    mutable std::recursive_mutex mutex_;
    DrawTextHookHost* host_ = nullptr;
    std::array<void*, 7> originals_{};
    bool installed_ = false;
};

}
