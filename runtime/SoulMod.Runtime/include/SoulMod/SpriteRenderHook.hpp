#pragma once

#include <YYToolkit/YYTK_Shared.hpp>

#include <string_view>

namespace SoulMod {

class SpriteRenderHookHost {
public:
    virtual ~SpriteRenderHookHost() = default;
    virtual void* FindNamedRoutine(std::string_view name) = 0;
    virtual bool CreateHook(std::string_view identifier, void* target, void* callback, void*& original) = 0;
    virtual bool RemoveHook(std::string_view identifier) = 0;
};

class SpriteRenderHook {
public:
    static SpriteRenderHook& Instance();
    bool Install(SpriteRenderHookHost& host);
    bool Uninstall();
    bool IsInstalled() const;

private:
    using Routine = void(*)(YYTK::RValue*, YYTK::CInstance*, YYTK::CInstance*, int, YYTK::RValue*);
    static void HookDrawSprite(YYTK::RValue*, YYTK::CInstance*, YYTK::CInstance*, int, YYTK::RValue*);

    SpriteRenderHookHost* host_ = nullptr;
    void* original_ = nullptr;
};

}
