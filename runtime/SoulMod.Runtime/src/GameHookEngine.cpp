#include "SoulMod/GameHookEngine.hpp"

#include "SoulMod/FontManager.hpp"
#include "SoulMod/Logger.hpp"
#include "SoulMod/RestartCoordinator.hpp"
#include "SoulMod/SpriteManager.hpp"

#include <cmath>
#include <algorithm>
#include <atomic>
#include <limits>

namespace SoulMod {

namespace {
std::atomic<long long> lifecycleDrawSetFontCalls{ 0 };
std::atomic<long long> lifecycleRedirectHits{ 0 };
std::atomic<long long> lifecycleRestartCalls{ 0 };
std::atomic<long long> lifecycleConditionUnavailable{ 0 };
std::atomic<long long> lifecycleConditionMismatch{ 0 };
std::atomic<long long> lifecycleEpochNotReady{ 0 };
std::atomic<long long> lifecycleEpochAlready{ 0 };
std::atomic<long long> lifecycleEpochApplied{ 0 };
std::atomic<long long> lifecycleEpochFailed{ 0 };

const char* EpochStateName(const JsonEpochState state) {
    switch (state) {
    case JsonEpochState::Inactive: return "Inactive";
    case JsonEpochState::Pending: return "Pending";
    case JsonEpochState::Applying: return "Applying";
    case JsonEpochState::Applied: return "Applied";
    case JsonEpochState::Failed: return "Failed";
    }
    return "Unknown";
}
}

GameHookEngine& GameHookEngine::Instance() { static GameHookEngine engine; return engine; }

void GameHookEngine::ConfigureGlobalJsonLoads(const std::vector<LoadedModPackage>& packages) {
    epochs_.clear();
    for (const LoadedModPackage& package : packages) {
        for (const ModOperation& operation : package.operations) {
            if (operation.operationType != "global.json.load") continue;
            RegisterGlobalJsonLoad(operation, package.manifest.packagePath);
        }
    }
}

bool GameHookEngine::RegisterGlobalJsonLoad(const ModOperation& operation, const std::string& packagePath) {
    // Configure() and the resolver Apply path each register the same operations;
    // without this guard every op binds twice and applies twice.
    for (const auto& existing : epochs_) {
        if (existing && existing->operation.id == operation.id) return true;
    }
    auto binding = std::make_unique<EpochBinding>();
    binding->operation = operation;
    binding->packagePath = packagePath;
    binding->load = {
        operation.target.name,
        operation.mirrorGlobals,
        std::filesystem::path(packagePath) / operation.assetPath,
        operation.assetSha256,
        operation.modId,
    };
    if (!operation.conditionGlobal.empty()) binding->epoch.RestoreState(JsonEpochState::Inactive);
    epochs_.push_back(std::move(binding));
    return true;
}

bool GameHookEngine::RegisterSpriteReplacement(const ModOperation& operation, const std::string& packagePath, std::string& error) {
    SpriteManager::Instance().RegisterReplacement(operation.target.name, std::filesystem::path(packagePath) / operation.assetPath,
        operation.operationType == "sprite.frame.replace" ? std::optional<int32_t>(operation.spriteFrame) : std::nullopt, operation.modId);
    return BindSpriteReplacements(error);
}

void GameHookEngine::ClearGlobalJsonLoads() { epochs_.clear(); }

size_t GameHookEngine::GetGlobalJsonLoadCount() const { return epochs_.size(); }

bool GameHookEngine::IsPackageApplicable(const std::string& packageId) const {
    for (const std::unique_ptr<EpochBinding>& binding : epochs_) {
        if (binding->operation.modId != packageId) continue;
        if (binding->epoch.State() != JsonEpochState::Applied) return false;
    }
    return true;
}

GameHookEngine::GlobalJsonLoadState GameHookEngine::CaptureGlobalJsonLoadState() const {
    GlobalJsonLoadState state;
    state.reserve(epochs_.size());
    for (const std::unique_ptr<EpochBinding>& binding : epochs_) {
        state.push_back({
            binding->operation,
            binding->packagePath,
            binding->epoch.State(),
            binding->epoch.PublishedStrings(),
            binding->epoch.PublisherModId(),
        });
    }
    return state;
}

void GameHookEngine::RestoreGlobalJsonLoadState(GlobalJsonLoadState state) {
    epochs_.clear();
    for (const GlobalJsonLoadEntryState& entry : state) {
        RegisterGlobalJsonLoad(entry.operation, entry.packagePath);
        epochs_.back()->epoch.RestoreState(entry.epochState);
        epochs_.back()->epoch.RestorePublishedStrings(entry.publishedStrings, entry.publisherModId);
    }
}

bool GameHookEngine::InstallRequiredHook(const char* name, void* callback, void*& original) {
    PVOID target = nullptr;
    const Aurie::AurieStatus lookup = interface_->GetNamedRoutinePointer(name, &target);
    if (!Aurie::AurieSuccess(lookup) || target == nullptr) return false;
    return Aurie::AurieSuccess(Aurie::MmCreateHook(module_, name, target, callback, &original));
}

void GameHookEngine::AttachRuntimeHooks(Aurie::AurieModule& module, YYTK::YYTKInterface& toolkit) {
    module_ = &module;
    interface_ = &toolkit;
    RuntimeHookExecutor::Instance().Attach(*this);
    CodeReplaceExecutor::Instance().Attach(*this);
}

bool GameHookEngine::InstallHooks(Aurie::AurieModule& module, YYTK::YYTKInterface& toolkit) {
    if (installed_) return true;
    AttachRuntimeHooks(module, toolkit);
    if (!BindFontRedirects()) {
        Logger::Instance().Error("[PHASE1_ERROR] BindFontRedirects failed; a redirected source font index could not be resolved");
        CodeReplaceExecutor::Instance().UninstallAll();
        CodeReplaceExecutor::Instance().Detach();
        RuntimeHookExecutor::Instance().UninstallAll();
        RuntimeHookExecutor::Instance().Detach();
        module_ = nullptr; interface_ = nullptr;
        return false;
    }
    if (!InstallRequiredHook("draw_set_font", reinterpret_cast<PVOID>(HookDrawSetFont), originalDrawSetFont_)) {
        Logger::Instance().Error("[PHASE1_ERROR] draw_set_font hook install failed; restart and epoch triggers are unavailable");
        CodeReplaceExecutor::Instance().UninstallAll();
        CodeReplaceExecutor::Instance().Detach();
        RuntimeHookExecutor::Instance().UninstallAll();
        RuntimeHookExecutor::Instance().Detach();
        module_ = nullptr; interface_ = nullptr;
        return false;
    }
    if (!DrawTextHook::Instance().Install(*this)) {
        Aurie::MmRemoveHook(module_, "draw_set_font");
        originalDrawSetFont_ = nullptr;
        CodeReplaceExecutor::Instance().UninstallAll();
        CodeReplaceExecutor::Instance().Detach();
        RuntimeHookExecutor::Instance().UninstallAll();
        RuntimeHookExecutor::Instance().Detach();
        module_ = nullptr; interface_ = nullptr;
        return false;
    }
    if (SpriteManager::Instance().HasRegistrations() && !SpriteRenderHook::Instance().Install(*this)) {
        Logger::Instance().Error("[PHASE1_ERROR] sprite render hook install failed");
        DrawTextHook::Instance().Uninstall();
        Aurie::MmRemoveHook(module_, "draw_set_font");
        originalDrawSetFont_ = nullptr;
        CodeReplaceExecutor::Instance().UninstallAll();
        CodeReplaceExecutor::Instance().Detach();
        RuntimeHookExecutor::Instance().UninstallAll();
        RuntimeHookExecutor::Instance().Detach();
        module_ = nullptr; interface_ = nullptr;
        return false;
    }
    if (!LocalizationHook::Instance().Install(*this)) {
        Logger::Instance().Error("[PHASE1_ERROR] Localization hook unavailable; continuing with vanilla string lookup");
    }
    installed_ = true;
    return true;
}

void GameHookEngine::UninstallHooks() {
    CodeReplaceExecutor::Instance().UninstallAll();
    CodeReplaceExecutor::Instance().Detach();
    RuntimeHookExecutor::Instance().UninstallAll();
    RuntimeHookExecutor::Instance().Detach();
    if (!installed_) {
        interface_ = nullptr;
        module_ = nullptr;
        return;
    }
    LocalizationHook::Instance().Uninstall();
    if (SpriteRenderHook::Instance().IsInstalled()) SpriteRenderHook::Instance().Uninstall();
    DrawTextHook::Instance().Uninstall();
    Aurie::MmRemoveHook(module_, "draw_set_font");
    originalDrawSetFont_ = nullptr;
    interface_ = nullptr;
    module_ = nullptr;
    installed_ = false;
}

bool GameHookEngine::BindFontRedirects() {
    return FontManager::Instance().BindFontRedirects([this](const std::string& sourceName) -> std::optional<int32_t> {
        const YYTK::RValue sourceIndex = interface_->CallBuiltin("asset_get_index", { YYTK::RValue(sourceName) });
        if (sourceIndex.m_Kind == YYTK::VALUE_UNDEFINED) return std::nullopt;
        const double numericIndex = sourceIndex.ToDouble();
        if (!std::isfinite(numericIndex) || numericIndex < 0 ||
            numericIndex > static_cast<double>(std::numeric_limits<int32_t>::max())) return std::nullopt;
        const int32_t sourceId = static_cast<int32_t>(numericIndex);
        return static_cast<double>(sourceId) == numericIndex && sourceId >= 0 ? std::optional<int32_t>(sourceId) : std::nullopt;
    });
}

bool GameHookEngine::BindSpriteReplacements(std::string& error) {
    if (interface_ == nullptr) { error = "YYToolkit interface is unavailable"; return false; }
    const SpriteBindingResult result = SpriteManager::Instance().BindReplacements(
        [this](const std::string& sourceName) -> std::optional<int32_t> {
            const YYTK::RValue sourceIndex = interface_->CallBuiltin("asset_get_index", { YYTK::RValue(sourceName) });
            if (sourceIndex.m_Kind == YYTK::VALUE_UNDEFINED) return std::nullopt;
            const double numericIndex = sourceIndex.ToDouble();
            if (!std::isfinite(numericIndex) || numericIndex < 0 || numericIndex > static_cast<double>(std::numeric_limits<int32_t>::max())) return std::nullopt;
            const int32_t sourceId = static_cast<int32_t>(numericIndex);
            return static_cast<double>(sourceId) == numericIndex ? std::optional<int32_t>(sourceId) : std::nullopt;
        },
        [this](const std::filesystem::path& assetPath) -> std::optional<int32_t> {
            const YYTK::RValue added = interface_->CallBuiltin("sprite_add", { YYTK::RValue(assetPath.string()), YYTK::RValue(1.0),
                YYTK::RValue(false), YYTK::RValue(false), YYTK::RValue(0.0), YYTK::RValue(0.0) });
            if (added.m_Kind == YYTK::VALUE_UNDEFINED) return std::nullopt;
            const double numericId = added.ToDouble();
            if (!std::isfinite(numericId) || numericId < 0 || numericId > static_cast<double>(std::numeric_limits<int32_t>::max())) return std::nullopt;
            const int32_t spriteId = static_cast<int32_t>(numericId);
            return static_cast<double>(spriteId) == numericId ? std::optional<int32_t>(spriteId) : std::nullopt;
        },
        [this](const int32_t spriteId) { interface_->CallBuiltin("sprite_delete", { YYTK::RValue(static_cast<double>(spriteId)) }); });
    if (result.success()) return true;
    error = result.outcome == SpriteBindingOutcome::MissingTarget ? "missing sprite target: " + result.targetName : "sprite_add failed: " + result.targetName;
    return false;
}

void* GameHookEngine::FindNamedRoutine(const std::string_view name) {
    PVOID target = nullptr;
    const std::string routineName(name);
    const Aurie::AurieStatus status = interface_->GetNamedRoutinePointer(routineName.c_str(), &target);
    return Aurie::AurieSuccess(status) ? target : nullptr;
}

bool GameHookEngine::CreateHook(
    const std::string_view identifier,
    void* target,
    void* callback,
    void*& original) {
    return Aurie::AurieSuccess(Aurie::MmCreateHook(module_, identifier, target, callback, &original));
}

bool GameHookEngine::RemoveHook(const std::string_view identifier) {
    return Aurie::AurieSuccess(Aurie::MmRemoveHook(module_, identifier));
}

bool GameHookEngine::ResolveRoutine(const std::string_view name, RuntimeRoutine& routine) {
    const std::string routineName(name);
    int index = -1;
    if (!Aurie::AurieSuccess(interface_->GetNamedRoutineIndex(routineName.c_str(), &index))) return false;
    PVOID resolved = nullptr;
    if (!Aurie::AurieSuccess(interface_->GetNamedRoutinePointer(routineName.c_str(), &resolved)) || resolved == nullptr) return false;
    if (index >= 100000 && index < 500000) {
        auto* script = static_cast<YYTK::CScript*>(resolved);
        if (script->m_Functions == nullptr || script->m_Functions->m_ScriptFunction == nullptr) return false;
        routine = { RuntimeRoutineKind::Script, reinterpret_cast<void*>(script->m_Functions->m_ScriptFunction) };
        return true;
    }
    if (index < 0 || index >= 500000) return false;
    routine = { RuntimeRoutineKind::Builtin, resolved };
    return true;
}

bool GameHookEngine::CreateRuntimeHook(const std::string_view identifier, const RuntimeRoutine& target, void* callback, void*& original) {
    return CreateHook(identifier, target.address, callback, original);
}

bool GameHookEngine::RemoveRuntimeHook(const std::string_view identifier) {
    return RemoveHook(identifier);
}

bool GameHookEngine::InvokeRoutine(const RuntimeRoutine& routine, HookInvocation& invocation) {
    if (routine.kind == RuntimeRoutineKind::Builtin) {
        reinterpret_cast<Routine>(routine.address)(invocation.result, invocation.self, invocation.other, invocation.argumentCount, invocation.arguments);
        return true;
    }
    using ScriptRoutine = YYTK::RValue&(*)(YYTK::CInstance*, YYTK::CInstance*, YYTK::RValue&, int, YYTK::RValue**);
    if (invocation.result == nullptr) return false;
    std::vector<YYTK::RValue*> arguments;
    arguments.reserve(static_cast<size_t>(std::max(invocation.argumentCount, 0)));
    for (int index = 0; index < invocation.argumentCount; ++index) arguments.push_back(&invocation.arguments[index]);
    reinterpret_cast<ScriptRoutine>(routine.address)(invocation.self, invocation.other, *invocation.result,
        invocation.argumentCount, arguments.empty() ? nullptr : arguments.data());
    return true;
}

std::vector<RuntimeCodeCandidate> GameHookEngine::ResolveCode(const std::string_view) {
    // Fail-closed: no proven YYTK routine resolver exists yet, so no named
    // CODE entry (scr_*, gml_Object_*, gml_Room_*) resolves. Callers must
    // surface ManualReviewRequired instead of mutating the VM.
    return {};
}

bool GameHookEngine::ResolveReplacement(const std::string_view, const int, void*&) {
    // Fail-closed: no replacement payload loader exists yet. Returning false
    // forces ManualReviewRequired; do not stub success or synthesize bytes.
    return false;
}

bool GameHookEngine::InstallCodeReplacement(
    const RuntimeCodeBinding& binding,
    void*& original) {
    // Whole-function install only: delegates to the Aurie CreateHook seam so
    // the original routine is captured and RemoveCodeReplacement can roll
    // back. Never writes CCode, process memory, or bytecode buffers here.
    return CreateHook(binding.identifier, binding.target, binding.replacement, original);
}

bool GameHookEngine::RemoveCodeReplacement(const std::string_view identifier) {
    return RemoveHook(identifier);
}

std::optional<std::string> GameHookEngine::ReadGlobalString(const std::string_view name) {
    const std::string globalName(name);
    const YYTK::RValue exists = interface_->CallBuiltin("variable_global_exists", { YYTK::RValue(globalName) });
    if (exists.m_Kind == YYTK::VALUE_UNDEFINED || !exists.ToBoolean()) return std::nullopt;
    const YYTK::RValue value = interface_->CallBuiltin("variable_global_get", { YYTK::RValue(globalName) });
    if (value.m_Kind != YYTK::VALUE_STRING) return std::nullopt;
    return value.ToString();
}

bool GameHookEngine::IsFontApplicable(const std::string& fontName) const {
    const std::optional<FontRegistration> registration = FontManager::Instance().GetVirtualFontRegistration(fontName);
    return registration.has_value() && IsPackageApplicable(registration->modId);
}

void GameHookEngine::ApplyGlobalJsonLoads() {
    for (const std::unique_ptr<EpochBinding>& binding : epochs_) {
        if (!binding->operation.conditionGlobal.empty()) {
            const YYTK::RValue exists = interface_->CallBuiltin("variable_global_exists", { YYTK::RValue(binding->operation.conditionGlobal) });
            if (exists.m_Kind == YYTK::VALUE_UNDEFINED || !exists.ToBoolean()) {
                ++lifecycleConditionUnavailable;
                static bool conditionUnavailableLogged = false;
                if (!conditionUnavailableLogged) {
                    conditionUnavailableLogged = true;
                    Logger::Instance().Info("global JSON epoch waiting: condition global '" +
                        binding->operation.conditionGlobal + "' is not available yet");
                }
                binding->epoch.Deactivate(); continue;
            }
            const YYTK::RValue value = interface_->CallBuiltin("variable_global_get", { YYTK::RValue(binding->operation.conditionGlobal) });
            if (value.m_Kind == YYTK::VALUE_UNDEFINED || value.ToString() != binding->operation.conditionEquals) {
                ++lifecycleConditionMismatch;
                static bool conditionMismatchLogged = false;
                if (!conditionMismatchLogged) {
                    conditionMismatchLogged = true;
                    Logger::Instance().Info("global JSON epoch waiting: condition global '" +
                        binding->operation.conditionGlobal + "' observed='" + value.ToString() +
                        "' expected='" + binding->operation.conditionEquals + "'");
                }
                binding->epoch.Deactivate(); continue;
            }
        }
        std::string error;
        const JsonApplyResult result = ApplyVerifiedGlobalJson(binding->epoch, binding->load, *interface_, error);
        if (result == JsonApplyResult::Failed) {
            ++lifecycleEpochFailed;
            Logger::Instance().Error("global JSON epoch failed: " + error);
        } else if (result == JsonApplyResult::Applied) {
            ++lifecycleEpochApplied;
            Logger::Instance().Info("global JSON epoch applied: target='" + binding->load.target + "'");
        } else if (result == JsonApplyResult::NotReady) {
            ++lifecycleEpochNotReady;
        } else {
            ++lifecycleEpochAlready;
        }
    }
}

void GameHookEngine::LogLifecycleSummary() const {
    std::string states;
    for (const std::unique_ptr<EpochBinding>& binding : epochs_) {
        if (!states.empty()) states += ",";
        states += EpochStateName(binding->epoch.State());
    }
    Logger::Instance().Info("lifecycle summary: drawSetFontCalls=" +
        std::to_string(lifecycleDrawSetFontCalls.load()) + " redirectHits=" +
        std::to_string(lifecycleRedirectHits.load()) + " restartCalls=" +
        std::to_string(lifecycleRestartCalls.load()) + " conditionUnavailable=" +
        std::to_string(lifecycleConditionUnavailable.load()) + " conditionMismatch=" +
        std::to_string(lifecycleConditionMismatch.load()) + " epochNotReady=" +
        std::to_string(lifecycleEpochNotReady.load()) + " epochAlready=" +
        std::to_string(lifecycleEpochAlready.load()) + " epochApplied=" +
        std::to_string(lifecycleEpochApplied.load()) + " epochFailed=" +
        std::to_string(lifecycleEpochFailed.load()) + " epochStates=[" + states + "]");
}

void GameHookEngine::RequestRestartIfReady() {
    std::vector<JsonEpochState> states;
    states.reserve(epochs_.size());
    for (const std::unique_ptr<EpochBinding>& binding : epochs_) states.push_back(binding->epoch.State());
    RestartCoordinator::Instance().RequestRestartIfReady(states, *interface_);
}

void GameHookEngine::HookDrawSetFont(YYTK::RValue* result, YYTK::CInstance* self, YYTK::CInstance* other, const int argc, YYTK::RValue* args) {
    GameHookEngine& engine = Instance();
    const long long calls = ++lifecycleDrawSetFontCalls;
    static bool firstHookLogged = false;
    if (!firstHookLogged) {
        firstHookLogged = true;
        Logger::Instance().Info("draw_set_font hook invoked: argc=" + std::to_string(argc));
    }
    if (calls % 600 == 0) engine.LogLifecycleSummary();
    engine.ApplyGlobalJsonLoads();
    if (engine.originalDrawSetFont_ == nullptr || argc < 1 || args == nullptr) return;
    Routine original = reinterpret_cast<Routine>(engine.originalDrawSetFont_);
    const auto redirected = FontManager::Instance().GetRedirectedFontName(static_cast<int32_t>(args[0].ToDouble()));
    if (redirected && engine.IsFontApplicable(*redirected)) {
        ++lifecycleRedirectHits;
        const int32_t replacementId = FontManager::Instance().EnsureVirtualFontId(*redirected, *engine.interface_);
        if (replacementId >= 0) {
            YYTK::RValue replacement(static_cast<double>(replacementId));
            original(result, self, other, 1, &replacement);
            RestartCoordinator::Instance().MarkFontReady();
            ++lifecycleRestartCalls;
            engine.RequestRestartIfReady();
            return;
        }
    }
    original(result, self, other, argc, args);
}

}
