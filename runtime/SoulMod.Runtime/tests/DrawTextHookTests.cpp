#include "SoulMod/DrawTextHook.hpp"

#include <array>
#include <iostream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace {

using Routine = SoulMod::DrawTextHook::Routine;

constexpr std::array<std::string_view, 7> RoutineNames{
    "draw_text",
    "draw_text_ext",
    "draw_text_transformed",
    "draw_text_ext_transformed",
    "draw_text_colour",
    "draw_text_ext_colour",
    "draw_text_ext_transformed_colour",
};

int failures = 0;
int originalCalls = 0;
std::string originalText;
Routine reentrantCallback = nullptr;
bool invokeReentrantly = false;

void Require(const bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

void OriginalRoutine(
    YYTK::RValue* result,
    YYTK::CInstance* self,
    YYTK::CInstance* other,
    const int argumentCount,
    YYTK::RValue* arguments) {
    ++originalCalls;
    originalText = argumentCount >= 3 && arguments != nullptr ? arguments[2].ToString() : std::string();
    if (invokeReentrantly && originalCalls == 1 && reentrantCallback != nullptr) {
        reentrantCallback(result, self, other, argumentCount, arguments);
    }
}

class Host final : public SoulMod::DrawTextHookHost {
public:
    ~Host() override { SoulMod::DrawTextHook::Instance().Uninstall(); }

    std::string nullOriginalName;
    std::vector<std::string> lookups;
    std::vector<std::string> removals;

    void* FindNamedRoutine(const std::string_view name) override {
        lookups.emplace_back(name);
        return reinterpret_cast<void*>(OriginalRoutine);
    }

    bool CreateHook(
        const std::string_view identifier,
        void*,
        void* callback,
        void*& original) override {
        callbacks_[std::string(identifier)] = reinterpret_cast<Routine>(callback);
        original = identifier == nullOriginalName ? nullptr : reinterpret_cast<void*>(OriginalRoutine);
        return true;
    }

    bool RemoveHook(const std::string_view identifier) override {
        removals.emplace_back(identifier);
        callbacks_.erase(std::string(identifier));
        return true;
    }

    size_t HookCount() const { return callbacks_.size(); }

    void Invoke(const std::string_view routineName, const std::string_view text) const {
        YYTK::RValue result;
        std::array arguments{ YYTK::RValue(10.0), YYTK::RValue(20.0), YYTK::RValue(text) };
        callbacks_.at(std::string(routineName))(&result, nullptr, nullptr, static_cast<int>(arguments.size()), arguments.data());
    }

    Routine Callback(const std::string_view routineName) const {
        return callbacks_.at(std::string(routineName));
    }

private:
    std::unordered_map<std::string, Routine> callbacks_;
};

void Reset() {
    SoulMod::DrawTextHook::Instance().Uninstall();
    originalCalls = 0;
    originalText.clear();
    reentrantCallback = nullptr;
    invokeReentrantly = false;
}

void Test_all_seven_hooks_filter_specifiers_and_preserve_utf8() {
    Reset();
    Host host;
    Require(SoulMod::DrawTextHook::Instance().Install(host), "all draw-text hooks install");
    Require(host.lookups == std::vector<std::string>(RoutineNames.begin(), RoutineNames.end()),
        "the exact seven GameMaker routines resolve in order");
    Require(host.HookCount() == RoutineNames.size(), "seven hook callbacks are active");

    const std::string utf8 = "\xEC\x95\x88\xEB\x85\x95 UTF-8";
    for (const std::string_view name : RoutineNames) {
        originalCalls = 0;
        originalText.clear();
        host.Invoke(name, "f 1 %:");
        Require(originalCalls == 1 && originalText.empty(), "spaced raw specifier is suppressed before the rasterizer");

        originalCalls = 0;
        originalText.clear();
        host.Invoke(name, "f1%:");
        Require(originalCalls == 1 && originalText.empty(), "compact raw specifier is suppressed before the rasterizer");

        originalCalls = 0;
        originalText.clear();
        host.Invoke(name, utf8);
        Require(originalCalls == 1 && originalText == utf8, "ordinary UTF-8 reaches the original byte-identically");

        originalCalls = 0;
        originalText.clear();
        host.Invoke(name, "\\M2\xEC\x95\x88^3&\xEB\x85\x95%%");
        Require(originalCalls == 1 && originalText == "\xEC\x95\x88\xEB\x85\x95",
            "recognized controls are stripped without splitting UTF-8 text");
    }
}

void Test_reentrancy_calls_original_without_filtering_twice() {
    Reset();
    Host host;
    Require(SoulMod::DrawTextHook::Instance().Install(host), "hooks install for reentrancy test");
    reentrantCallback = host.Callback("draw_text");
    invokeReentrantly = true;

    host.Invoke("draw_text", "ordinary");
    Require(originalCalls == 2 && originalText == "ordinary", "same-thread reentry bypasses filtering and calls the original");
}

void Test_null_original_rolls_back_and_leaves_no_dispatch() {
    Reset();
    Host host;
    host.nullOriginalName = "draw_text_ext_transformed";
    Require(!SoulMod::DrawTextHook::Instance().Install(host), "a null original rejects the hook set safely");
    Require(!SoulMod::DrawTextHook::Instance().IsInstalled(), "null-original failure leaves the component uninstalled");
    Require(host.HookCount() == 0, "null-original failure rolls back every created callback");
}

void Test_uninstall_removes_all_seven_hooks() {
    Reset();
    Host host;
    Require(SoulMod::DrawTextHook::Instance().Install(host), "hooks install for cleanup test");
    Require(SoulMod::DrawTextHook::Instance().InstalledHookCount() == RoutineNames.size(), "engine state records seven installed hooks");
    Require(SoulMod::DrawTextHook::Instance().Uninstall(), "all installed hooks uninstall cleanly");
    Require(host.HookCount() == 0 && SoulMod::DrawTextHook::Instance().InstalledHookCount() == 0,
        "uninstall hook count returns to zero");
    Require(host.removals == std::vector<std::string>(RoutineNames.rbegin(), RoutineNames.rend()),
        "uninstall removes all seven hooks in reverse installation order");
}

}

int main() {
    Test_all_seven_hooks_filter_specifiers_and_preserve_utf8();
    Test_reentrancy_calls_original_without_filtering_twice();
    Test_null_original_rolls_back_and_leaves_no_dispatch();
    Test_uninstall_removes_all_seven_hooks();
    Reset();
    if (failures != 0) return 1;
    std::cout << "RESULT: PASS (7/7 draw-text family hooks)\n";
    return 0;
}
