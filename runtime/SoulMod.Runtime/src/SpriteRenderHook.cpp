#include "SoulMod/SpriteRenderHook.hpp"

#include "SoulMod/SpriteManager.hpp"

#include <vector>

namespace SoulMod {

SpriteRenderHook& SpriteRenderHook::Instance() {
    static SpriteRenderHook hook;
    return hook;
}

bool SpriteRenderHook::Install(SpriteRenderHookHost& host) {
    if (original_ != nullptr) return true;
    void* target = host.FindNamedRoutine("draw_sprite");
    if (target == nullptr || !host.CreateHook("draw_sprite", target, reinterpret_cast<void*>(HookDrawSprite), original_) || original_ == nullptr) {
        if (original_ != nullptr) host.RemoveHook("draw_sprite");
        original_ = nullptr;
        return false;
    }
    host_ = &host;
    return true;
}

bool SpriteRenderHook::Uninstall() {
    if (original_ == nullptr) return false;
    if (!host_->RemoveHook("draw_sprite")) return false;
    original_ = nullptr;
    host_ = nullptr;
    return true;
}

bool SpriteRenderHook::IsInstalled() const { return original_ != nullptr; }

void SpriteRenderHook::HookDrawSprite(YYTK::RValue* result, YYTK::CInstance* self, YYTK::CInstance* other,
    const int argumentCount, YYTK::RValue* arguments) {
    SpriteRenderHook& hook = Instance();
    Routine original = reinterpret_cast<Routine>(hook.original_);
    if (original == nullptr) return;
    if (argumentCount >= 2 && arguments != nullptr) {
        const auto replacement = SpriteManager::Instance().ReplacementFor(
            static_cast<int32_t>(arguments[0].ToDouble()), static_cast<int32_t>(arguments[1].ToDouble()));
        if (replacement) {
            std::vector<YYTK::RValue> redirected(arguments, arguments + argumentCount);
            redirected[0] = YYTK::RValue(static_cast<double>(*replacement));
            original(result, self, other, argumentCount, redirected.data());
            return;
        }
    }
    original(result, self, other, argumentCount, arguments);
}

}
