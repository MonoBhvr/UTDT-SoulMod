#include <Aurie/shared.hpp>

#include "SoulMod/FontManager.hpp"
#include "SoulMod/CodeReplaceExecutor.hpp"
#include "SoulMod/GameHookEngine.hpp"
#include "SoulMod/HookManager.hpp"
#include "SoulMod/Logger.hpp"
#include "SoulMod/MultiModProfile.hpp"
#include "SoulMod/ModLoader.hpp"
#include "SoulMod/OperationsResolver.hpp"
#include "SoulMod/StringManager.hpp"
#include "SoulMod/SpriteManager.hpp"
#include "SoulMod/YYToolkitAdapter.hpp"

#include <filesystem>
#include <string>

namespace fs = std::filesystem;

EXPORTED Aurie::AurieStatus ModuleInitialize(IN Aurie::AurieModule* module, IN const fs::path& modulePath) {
    SoulMod::Logger::Instance().Initialize((modulePath.parent_path() / "SoulMod.Runtime.log").string());
    if (module == nullptr || !SoulMod::YYToolkitAdapter::Instance().Initialize()) return Aurie::AURIE_MODULE_DEPENDENCY_NOT_RESOLVED;
    wchar_t executable[MAX_PATH] = {};
    if (GetModuleFileNameW(nullptr, executable, MAX_PATH) == 0) return Aurie::AURIE_MODULE_INITIALIZATION_FAILED;
    SoulMod::ModLoader::Instance().SetRuntimeTargetDirectory(fs::path(executable).parent_path());
    const fs::path modsDirectory = modulePath.parent_path() / "mods";
    const std::vector<SoulMod::LoadedModPackage> packages = SoulMod::ModLoader::Instance().DiscoverAndLoadMods(modsDirectory.string());
    SoulMod::Logger::Instance().Info("discovered " + std::to_string(packages.size()) + " mod packages under " + modsDirectory.string() +
        " in host process " + std::to_string(static_cast<unsigned long long>(GetCurrentProcessId())));
    SoulMod::GameHookEngine::Instance().ConfigureGlobalJsonLoads(packages);
    YYTK::YYTKInterface* toolkit = SoulMod::YYToolkitAdapter::Instance().GetInterface();
    if (toolkit == nullptr) return Aurie::AURIE_MODULE_DEPENDENCY_NOT_RESOLVED;
    SoulMod::GameHookEngine::Instance().AttachRuntimeHooks(*module, *toolkit);
    const SoulMod::ProfileApplyResult applied = SoulMod::MultiModProfileRuntime::Apply(packages);
    const SoulMod::ResolutionReport& report = applied.report;
    const bool hooksInstalled = report.success && SoulMod::GameHookEngine::Instance().InstallHooks(*module, *toolkit);
    if (!report.success || !hooksInstalled) {
        SoulMod::Logger::Instance().Error("ModuleInitialize failed: profile applied=" +
            std::string(report.success ? "true" : "false") + " hooks installed=" +
            std::string(hooksInstalled ? "true" : "false") + " packages=" +
            std::to_string(packages.size()) + " issues=" + std::to_string(report.issues.size()));
        for (const SoulMod::ResolutionIssue& issue : report.issues) {
            SoulMod::Logger::Instance().Error("resolution issue: " + issue.packageId + "/" +
                issue.operationId + " target=" + issue.targetKey + " reason=" + issue.reason);
        }
        SoulMod::GameHookEngine::Instance().UninstallHooks();
        SoulMod::GameHookEngine::Instance().ClearGlobalJsonLoads();
        SoulMod::HookManager::Instance().RemoveAllHooks();
        SoulMod::FontManager::Instance().Clear();
        SoulMod::SpriteManager::Instance().Clear();
        SoulMod::StringManager::Instance().Clear();
        SoulMod::YYToolkitAdapter::Instance().ClearFileRedirects();
        SoulMod::YYToolkitAdapter::Instance().Shutdown();
        return Aurie::AURIE_MODULE_INITIALIZATION_FAILED;
    }
    return Aurie::AURIE_SUCCESS;
}

EXPORTED Aurie::AurieStatus ModuleUnload(IN Aurie::AurieModule*) {
    SoulMod::CodeReplaceExecutor::Instance().UninstallAll();
    SoulMod::GameHookEngine::Instance().LogLifecycleSummary();
    SoulMod::GameHookEngine::Instance().UninstallHooks();
    SoulMod::GameHookEngine::Instance().ClearGlobalJsonLoads();
    SoulMod::HookManager::Instance().RemoveAllHooks();
    SoulMod::FontManager::Instance().Clear();
    SoulMod::SpriteManager::Instance().Clear();
    SoulMod::StringManager::Instance().Clear();
    SoulMod::YYToolkitAdapter::Instance().ClearFileRedirects();
    SoulMod::YYToolkitAdapter::Instance().Shutdown();
    SoulMod::Logger::Instance().Shutdown();
    return Aurie::AURIE_SUCCESS;
}
