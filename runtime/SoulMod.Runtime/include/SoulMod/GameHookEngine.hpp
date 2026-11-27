#pragma once

#include <Aurie/shared.hpp>
#include <YYToolkit/YYTK_Shared.hpp>

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "SoulMod/GlobalJsonEpoch.hpp"
#include "SoulMod/CodeReplaceExecutor.hpp"
#include "SoulMod/DrawTextHook.hpp"
#include "SoulMod/LocalizationHook.hpp"
#include "SoulMod/ModPackage.hpp"
#include "SoulMod/RuntimeHookExecutor.hpp"
#include "SoulMod/SpriteRenderHook.hpp"

namespace SoulMod {

class GameHookEngine final : private LocalizationHookHost, private DrawTextHookHost, private SpriteRenderHookHost,
    private RuntimeHookHost, private CodeReplaceHost {
public:
    struct GlobalJsonLoadEntryState {
        ModOperation operation;
        std::string packagePath;
        JsonEpochState epochState;
        std::vector<JsonStringEntry> publishedStrings;
        std::string publisherModId;
    };
    using GlobalJsonLoadState = std::vector<GlobalJsonLoadEntryState>;

    static GameHookEngine& Instance();
    void ConfigureGlobalJsonLoads(const std::vector<LoadedModPackage>& packages);
    bool RegisterGlobalJsonLoad(const ModOperation& operation, const std::string& packagePath);
    bool RegisterSpriteReplacement(const ModOperation& operation, const std::string& packagePath, std::string& error);
    void ClearGlobalJsonLoads();
    size_t GetGlobalJsonLoadCount() const;
    bool IsPackageApplicable(const std::string& packageId) const;
    GlobalJsonLoadState CaptureGlobalJsonLoadState() const;
    void RestoreGlobalJsonLoadState(GlobalJsonLoadState state);
    void AttachRuntimeHooks(Aurie::AurieModule& module, YYTK::YYTKInterface& toolkit);
    bool InstallHooks(Aurie::AurieModule& module, YYTK::YYTKInterface& toolkit);
    void UninstallHooks();
    void LogLifecycleSummary() const;

private:
    using Routine = void(*)(YYTK::RValue*, YYTK::CInstance*, YYTK::CInstance*, int, YYTK::RValue*);
    struct EpochBinding {
        ModOperation operation;
        std::string packagePath;
        JsonGlobalLoad load;
        JsonEpoch epoch;
    };

    static void HookDrawSetFont(YYTK::RValue* result, YYTK::CInstance* self, YYTK::CInstance* other, int argc, YYTK::RValue* args);
    bool InstallRequiredHook(const char* name, void* callback, void*& original);
    bool BindFontRedirects();
    bool BindSpriteReplacements(std::string& error);
    bool IsFontApplicable(const std::string& fontName) const;
    void ApplyGlobalJsonLoads();
    void RequestRestartIfReady();
    void* FindNamedRoutine(std::string_view name) override;
    bool CreateHook(std::string_view identifier, void* target, void* callback, void*& original) override;
    bool RemoveHook(std::string_view identifier) override;
    std::optional<std::string> ReadGlobalString(std::string_view name) override;
    bool ResolveRoutine(std::string_view name, RuntimeRoutine& routine) override;
    bool CreateRuntimeHook(std::string_view identifier, const RuntimeRoutine& target, void* callback, void*& original) override;
    bool RemoveRuntimeHook(std::string_view identifier) override;
    bool InvokeRoutine(const RuntimeRoutine& routine, HookInvocation& invocation) override;
    // Function-unit CODE host. Every GameMaker object/room/script body is one
    // named CODE entry, so line-level GML edits arrive here only as
    // whole-function candidates. ResolveCode stays empty and ResolveReplacement
    // stays false until a proven YYTK routine plus payload loader is supplied
    // in the same change with tests; no success may be stubbed. Install path
    // delegates to CreateHook so the original is captured and RemoveHook
    // supports rollback.
    std::vector<RuntimeCodeCandidate> ResolveCode(std::string_view name) override;
    bool ResolveReplacement(std::string_view bytecodeSha256, int instructionCount, void*& routine) override;
    bool InstallCodeReplacement(const RuntimeCodeBinding& binding, void*& original) override;
    bool RemoveCodeReplacement(std::string_view identifier) override;

    Aurie::AurieModule* module_ = nullptr;
    YYTK::YYTKInterface* interface_ = nullptr;
    void* originalDrawSetFont_ = nullptr;
    std::vector<std::unique_ptr<EpochBinding>> epochs_;
    bool installed_ = false;
};

}
