#include "SoulMod/DrawTextHook.hpp"

#include "SoulMod/DeltaruneTagParser.hpp"
#include "SoulMod/Logger.hpp"

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace SoulMod {

namespace {

constexpr std::array<std::string_view, 7> RoutineNames{
    "draw_text",
    "draw_text_ext",
    "draw_text_transformed",
    "draw_text_ext_transformed",
    "draw_text_colour",
    "draw_text_ext_colour",
    "draw_text_ext_transformed_colour",
};

thread_local bool inDrawTextHook = false;

class ReentrancyScope final {
public:
    ReentrancyScope() { inDrawTextHook = true; }
    ~ReentrancyScope() { inDrawTextHook = false; }
    ReentrancyScope(const ReentrancyScope&) = delete;
    ReentrancyScope& operator=(const ReentrancyScope&) = delete;
};

bool IsRawSpecifier(const std::string_view text) {
    return text == "f 1 %:" || text == "f1%:";
}

}

DrawTextHook& DrawTextHook::Instance() {
    static DrawTextHook hook;
    return hook;
}

bool DrawTextHook::Install(DrawTextHookHost& host) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (installed_) return true;

    constexpr std::array<Routine, 7> hookRoutines{
        HookDrawText,
        HookDrawTextExt,
        HookDrawTextTransformed,
        HookDrawTextExtTransformed,
        HookDrawTextColour,
        HookDrawTextExtColour,
        HookDrawTextExtTransformedColour,
    };

    host_ = &host;
    size_t createdCount = 0;
    for (size_t index = 0; index < RoutineNames.size(); ++index) {
        void* target = host.FindNamedRoutine(RoutineNames[index]);
        if (target == nullptr) {
            Logger::Instance().Error("[PHASE2A_ERROR] Failed to locate routine pointer for " + std::string(RoutineNames[index]));
            break;
        }

        void* original = nullptr;
        if (!host.CreateHook(
                RoutineNames[index],
                target,
                reinterpret_cast<void*>(hookRoutines[index]),
                original)) {
            Logger::Instance().Error("[PHASE2A_ERROR] Failed to install hook for " + std::string(RoutineNames[index]));
            break;
        }
        if (original == nullptr) {
            host.RemoveHook(RoutineNames[index]);
            Logger::Instance().Error("[PHASE2A_ERROR] Hook installed without original routine for " + std::string(RoutineNames[index]));
            break;
        }

        originals_[index] = original;
        ++createdCount;
    }

    if (createdCount != RoutineNames.size()) {
        while (createdCount > 0) {
            --createdCount;
            host.RemoveHook(RoutineNames[createdCount]);
            originals_[createdCount] = nullptr;
        }
        host_ = nullptr;
        return false;
    }

    installed_ = true;
    Logger::Instance().Info("[PHASE2A] Installed 7/7 draw-text family hooks");
    return true;
}

bool DrawTextHook::Uninstall() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (!installed_) return false;

    bool removedAll = true;
    for (size_t index = RoutineNames.size(); index > 0; --index) {
        if (!host_->RemoveHook(RoutineNames[index - 1])) {
            removedAll = false;
            Logger::Instance().Error("[PHASE2A_ERROR] Failed to remove hook for " + std::string(RoutineNames[index - 1]));
        }
    }
    if (!removedAll) return false;

    originals_.fill(nullptr);
    host_ = nullptr;
    installed_ = false;
    return true;
}

bool DrawTextHook::IsInstalled() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return installed_;
}

size_t DrawTextHook::InstalledHookCount() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (!installed_) return 0;
    size_t count = 0;
    for (void* original : originals_) {
        if (original != nullptr) ++count;
    }
    return count;
}

void DrawTextHook::Dispatch(
    const size_t hookIndex,
    YYTK::RValue* result,
    YYTK::CInstance* self,
    YYTK::CInstance* other,
    const int argumentCount,
    YYTK::RValue* arguments) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    Routine original = reinterpret_cast<Routine>(originals_[hookIndex]);
    if (!installed_ || original == nullptr) return;
    if (inDrawTextHook) {
        original(result, self, other, argumentCount, arguments);
        return;
    }

    ReentrancyScope scope;
    if (argumentCount >= 3 && arguments != nullptr && arguments[2].m_Kind == YYTK::VALUE_STRING) {
        const std::string text = arguments[2].ToString();
        if (IsRawSpecifier(text)) {
            std::vector<YYTK::RValue> filtered(arguments, arguments + argumentCount);
            filtered[2] = YYTK::RValue(std::u8string_view{});
            original(result, self, other, argumentCount, filtered.data());
            return;
        }
        const std::string visibleText = ExtractVisibleDeltaruneText(text);
        if (visibleText != text) {
            std::vector<YYTK::RValue> filtered(arguments, arguments + argumentCount);
            filtered[2] = YYTK::RValue(std::u8string_view(
                reinterpret_cast<const char8_t*>(visibleText.data()), visibleText.size()));
            original(result, self, other, argumentCount, filtered.data());
            return;
        }
    }
    original(result, self, other, argumentCount, arguments);
}

void DrawTextHook::HookDrawText(YYTK::RValue* result, YYTK::CInstance* self, YYTK::CInstance* other, const int count, YYTK::RValue* arguments) { Instance().Dispatch(0, result, self, other, count, arguments); }
void DrawTextHook::HookDrawTextExt(YYTK::RValue* result, YYTK::CInstance* self, YYTK::CInstance* other, const int count, YYTK::RValue* arguments) { Instance().Dispatch(1, result, self, other, count, arguments); }
void DrawTextHook::HookDrawTextTransformed(YYTK::RValue* result, YYTK::CInstance* self, YYTK::CInstance* other, const int count, YYTK::RValue* arguments) { Instance().Dispatch(2, result, self, other, count, arguments); }
void DrawTextHook::HookDrawTextExtTransformed(YYTK::RValue* result, YYTK::CInstance* self, YYTK::CInstance* other, const int count, YYTK::RValue* arguments) { Instance().Dispatch(3, result, self, other, count, arguments); }
void DrawTextHook::HookDrawTextColour(YYTK::RValue* result, YYTK::CInstance* self, YYTK::CInstance* other, const int count, YYTK::RValue* arguments) { Instance().Dispatch(4, result, self, other, count, arguments); }
void DrawTextHook::HookDrawTextExtColour(YYTK::RValue* result, YYTK::CInstance* self, YYTK::CInstance* other, const int count, YYTK::RValue* arguments) { Instance().Dispatch(5, result, self, other, count, arguments); }
void DrawTextHook::HookDrawTextExtTransformedColour(YYTK::RValue* result, YYTK::CInstance* self, YYTK::CInstance* other, const int count, YYTK::RValue* arguments) { Instance().Dispatch(6, result, self, other, count, arguments); }

}
