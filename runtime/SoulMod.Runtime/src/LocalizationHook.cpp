#include "SoulMod/LocalizationHook.hpp"

#include "SoulMod/Logger.hpp"
#include "SoulMod/StringManager.hpp"

namespace SoulMod {

namespace {

constexpr std::string_view HookIdentifier = "scr_84_get_lang_string";
constexpr std::string_view PrimaryRoutineName = "gml_Script_scr_84_get_lang_string";
constexpr std::string_view FallbackRoutineName = "scr_84_get_lang_string";

}

LocalizationHook& LocalizationHook::Instance() {
    static LocalizationHook hook;
    return hook;
}

bool LocalizationHook::Install(LocalizationHookHost& host) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (installed_) return true;

    void* target = host.FindNamedRoutine(PrimaryRoutineName);
    if (target == nullptr) target = host.FindNamedRoutine(FallbackRoutineName);
    if (target == nullptr) {
        Logger::Instance().Error("[PHASE1_ERROR] Failed to locate routine pointer for scr_84_get_lang_string");
        return false;
    }

    void* original = nullptr;
    const bool created = host.CreateHook(
            HookIdentifier,
            target,
            reinterpret_cast<void*>(HookRoutine),
            original);
    if (!created) {
        Logger::Instance().Error("[PHASE1_ERROR] Failed to install hook for scr_84_get_lang_string");
        return false;
    }
    if (original == nullptr) {
        host.RemoveHook(HookIdentifier);
        Logger::Instance().Error("[PHASE1_ERROR] Hook installed without original scr_84_get_lang_string routine");
        return false;
    }

    host_ = &host;
    original_ = original;
    installed_ = true;
    Logger::Instance().Info("[PHASE1] Installed scr_84_get_lang_string localization hook");
    return true;
}

bool LocalizationHook::Uninstall() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (!installed_) return false;

    const bool removed = host_->RemoveHook(HookIdentifier);
    if (!removed) {
        Logger::Instance().Error("[PHASE1_ERROR] Failed to remove scr_84_get_lang_string hook");
        return false;
    }
    installed_ = false;
    original_ = nullptr;
    host_ = nullptr;
    return true;
}

bool LocalizationHook::IsInstalled() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return installed_;
}

void LocalizationHook::HookRoutine(
    YYTK::RValue* result,
    YYTK::CInstance* self,
    YYTK::CInstance* other,
    const int argumentCount,
    YYTK::RValue* arguments) {
    Instance().Dispatch(result, self, other, argumentCount, arguments);
}

void LocalizationHook::Dispatch(
    YYTK::RValue* result,
    YYTK::CInstance* self,
    YYTK::CInstance* other,
    const int argumentCount,
    YYTK::RValue* arguments) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    Routine original = reinterpret_cast<Routine>(original_);
    if (!installed_ || host_ == nullptr || original == nullptr) return;

    const std::optional<std::string> language = host_->ReadGlobalString("lang");
    if (!language.has_value() || *language != "en") {
        if (result != nullptr && argumentCount >= 1 && arguments != nullptr) {
            const std::string key = arguments[0].ToString();
            const std::optional<std::string> replacement = StringManager::Instance().GetReplacement(key);
            if (replacement.has_value()) {
                const std::u8string_view utf8(
                    reinterpret_cast<const char8_t*>(replacement->data()),
                    replacement->size());
                *result = YYTK::RValue(utf8);
                return;
            }
            Logger::Instance().Warn("[PHASE1_MISSING_KEY] key=" + key);
        }
    }

    original(result, self, other, argumentCount, arguments);
}

}
