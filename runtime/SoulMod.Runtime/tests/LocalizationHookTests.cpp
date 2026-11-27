#include "SoulMod/LocalizationHook.hpp"
#include "SoulMod/Logger.hpp"
#include "SoulMod/StringManager.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;

namespace {

using Routine = SoulMod::LocalizationHook::Routine;

int failures = 0;
int originalCalls = 0;

void Require(const bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

void OriginalRoutine(
    YYTK::RValue* result,
    YYTK::CInstance*,
    YYTK::CInstance*,
    int,
    YYTK::RValue*) {
    ++originalCalls;
    *result = YYTK::RValue(84.0);
}

class TemporaryDirectory final {
public:
    TemporaryDirectory()
        : root_(fs::temp_directory_path() / (
            "soulmod-localization-hook-" +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) {
        fs::create_directories(root_);
    }

    ~TemporaryDirectory() {
        std::error_code error;
        fs::remove_all(root_, error);
    }

    const fs::path& Root() const { return root_; }

private:
    fs::path root_;
};

class Host final : public SoulMod::LocalizationHookHost {
public:
    bool primaryAvailable = true;
    bool fallbackAvailable = false;
    bool createSucceeds = true;
    std::optional<std::string> language = "ja";
    std::vector<std::string> lookups;
    std::string installedIdentifier;
    std::string removedIdentifier;

    void* FindNamedRoutine(const std::string_view name) override {
        lookups.emplace_back(name);
        if (name == "gml_Script_scr_84_get_lang_string" && primaryAvailable) {
            return reinterpret_cast<void*>(OriginalRoutine);
        }
        if (name == "scr_84_get_lang_string" && fallbackAvailable) {
            return reinterpret_cast<void*>(OriginalRoutine);
        }
        return nullptr;
    }

    bool CreateHook(
        const std::string_view identifier,
        void*,
        void* callback,
        void*& original) override {
        installedIdentifier = identifier;
        if (!createSucceeds) return false;
        callback_ = reinterpret_cast<Routine>(callback);
        original = reinterpret_cast<void*>(OriginalRoutine);
        return true;
    }

    bool RemoveHook(const std::string_view identifier) override {
        removedIdentifier = identifier;
        callback_ = nullptr;
        return true;
    }

    std::optional<std::string> ReadGlobalString(const std::string_view name) override {
        return name == "lang" ? language : std::nullopt;
    }

    bool HasDispatch() const { return callback_ != nullptr; }

    YYTK::RValue Invoke(const std::string_view key) const {
        YYTK::RValue result(-1.0);
        YYTK::RValue argument(key);
        callback_(&result, nullptr, nullptr, 1, &argument);
        return result;
    }

private:
    Routine callback_ = nullptr;
};

std::string ReadAll(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    std::ostringstream contents;
    contents << input.rdbuf();
    return contents.str();
}

void Reset() {
    SoulMod::LocalizationHook::Instance().Uninstall();
    SoulMod::StringManager::Instance().Clear();
    SoulMod::Logger::Instance().Shutdown();
    originalCalls = 0;
}

void Test_applied_epoch_hit_returns_utf8_translation() {
    Reset();
    Host host;
    const std::string translated = "\xEC\x95\x88\xEB\x85\x95\xED\x95\x98\xEC\x84\xB8\xEC\x9A\x94";
    SoulMod::StringManager::Instance().RegisterStrings(
        { { "dialogue.greeting", translated } }, "localization.mod", false);

    Require(SoulMod::LocalizationHook::Instance().Install(host), "localization hook installs by primary script name");
    Require(host.lookups == std::vector<std::string>{ "gml_Script_scr_84_get_lang_string" },
        "primary named routine resolves without fixed addresses");

    const YYTK::RValue beforeApplied = host.Invoke("dialogue.greeting");
    Require(beforeApplied.ToDouble() == 84.0 && originalCalls == 1,
        "hidden epoch strings fall back until the epoch is applied");

    SoulMod::StringManager::Instance().SetStringsVisible(
        { { "dialogue.greeting", translated } }, "localization.mod", true);
    const YYTK::RValue afterApplied = host.Invoke("dialogue.greeting");
    Require(afterApplied.m_Kind == YYTK::VALUE_STRING && afterApplied.ToString() == translated,
        "applied epoch hit returns the exact UTF-8 translation");
    Require(originalCalls == 1, "translated hit bypasses the original routine");
}

void Test_missing_key_logs_and_calls_original() {
    Reset();
    TemporaryDirectory directory;
    const fs::path logPath = directory.Root() / "SoulMod.Runtime.log";
    SoulMod::Logger::Instance().Initialize(logPath.string());
    Host host;
    Require(SoulMod::LocalizationHook::Instance().Install(host), "hook installs for missing-key test");

    const YYTK::RValue result = host.Invoke("dialogue.missing");
    SoulMod::Logger::Instance().Shutdown();

    Require(result.ToDouble() == 84.0 && originalCalls == 1, "missing key calls the vanilla routine");
    const std::string log = ReadAll(logPath);
    Require(log.find("[PHASE1_MISSING_KEY]") != std::string::npos &&
            log.find("dialogue.missing") != std::string::npos,
        "missing key records the Phase 1 fallback marker and key");
}

void Test_english_bypass_calls_only_original() {
    Reset();
    TemporaryDirectory directory;
    const fs::path logPath = directory.Root() / "SoulMod.Runtime.log";
    SoulMod::Logger::Instance().Initialize(logPath.string());
    Host host;
    host.language = "en";
    SoulMod::StringManager::Instance().RegisterStringReplacement(
        "dialogue.greeting",
        "\xEB\xB2\x88\xEC\x97\xAD\xEB\x90\x98\xEB\xA9\xB4 \xEC\x95\x88 \xEB\x90\xA8",
        "localization.mod");
    Require(SoulMod::LocalizationHook::Instance().Install(host), "hook installs for English bypass test");

    const YYTK::RValue result = host.Invoke("dialogue.greeting");
    SoulMod::Logger::Instance().Shutdown();

    Require(result.ToDouble() == 84.0 && originalCalls == 1, "global.lang=en bypasses translation");
    Require(ReadAll(logPath).find("[PHASE1_MISSING_KEY]") == std::string::npos,
        "English bypass does not report a missing localization key");
}

void Test_fallback_lookup_and_uninstall_remove_dispatch() {
    Reset();
    Host host;
    host.primaryAvailable = false;
    host.fallbackAvailable = true;
    Require(SoulMod::LocalizationHook::Instance().Install(host), "fallback named routine installs");
    Require(host.lookups == std::vector<std::string>{
            "gml_Script_scr_84_get_lang_string", "scr_84_get_lang_string" },
        "script lookup uses the required fallback name in order");
    Require(host.HasDispatch(), "installed hook exposes callback dispatch");

    Require(SoulMod::LocalizationHook::Instance().Uninstall(), "installed hook removes cleanly");
    Require(!host.HasDispatch() && host.removedIdentifier == "scr_84_get_lang_string",
        "uninstall removes the named hook and leaves no dispatch");
}

void Test_install_failure_is_vanilla_safe() {
    Reset();
    Host host;
    host.createSucceeds = false;

    Require(!SoulMod::LocalizationHook::Instance().Install(host), "failed MmCreateHook is reported to the caller");
    Require(!SoulMod::LocalizationHook::Instance().IsInstalled() && !host.HasDispatch(),
        "failed install leaves no localization dispatch");
    Require(!SoulMod::LocalizationHook::Instance().Uninstall(), "failed install has nothing to remove");
}

}

int main() {
    Test_applied_epoch_hit_returns_utf8_translation();
    Test_missing_key_logs_and_calls_original();
    Test_english_bypass_calls_only_original();
    Test_fallback_lookup_and_uninstall_remove_dispatch();
    Test_install_failure_is_vanilla_safe();
    Reset();
    if (failures != 0) return 1;
    std::cout << "RESULT: PASS (scr_84_get_lang_string Phase 1 hook)\n";
    return 0;
}
