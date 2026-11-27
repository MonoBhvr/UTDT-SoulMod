// Epoch readiness regression: chapter-select menu gate.
//
// Retained live KO probe (ko-runtime.log) showed, with global.lang == "ja":
//   drawSetFontCalls=4800 conditionUnavailable=0 conditionMismatch=0
//   epochNotReady=4799 epochApplied=0 epochStates=[Pending]
//   redirectHits=0 restartCalls=0
// i.e. the lang_map epoch never left Pending because the target global does
// not exist yet at the menu, so no redirect was ever eligible and the guarded
// restart was never claimed. With lang == ja the epoch must reach Applied by
// publishing (creating) its target global; EN, selector mismatch, failed font
// creation, and duplicate claims stay fail-closed with a one-shot restart.
//
// The fake toolkit below models GameMaker global-variable semantics
// (absent vs present, create-on-set) and drives the REAL production host
// (ApplyVerifiedGlobalJson) plus the real FontManager, StringManager,
// GameHookEngine registration/applicability queries, and RestartCoordinator.

#include "SoulMod/FontManager.hpp"
#include "SoulMod/GameHookEngine.hpp"
#include "SoulMod/GlobalJsonEpoch.hpp"
#include "SoulMod/ModPackage.hpp"
#include "SoulMod/PackageValidation.hpp"
#include "SoulMod/RestartCoordinator.hpp"
#include "SoulMod/StringManager.hpp"

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int failures = 0;

void Require(const bool condition, const char* message) {
    if (!condition) { std::cerr << "FAIL: " << message << '\n'; ++failures; }
}

// Fake YYTK host: models global-variable existence plus create-on-set,
// verified JSON decoding, and counts game_restart invocations. Every other
// builtin is fail-closed undefined.
class MenuToolkit final : public YYTK::YYTKInterface {
public:
    std::map<std::string, YYTK::RValue> globals;
    long long gameRestartCalls = 0;

    YYTK::RValue CallBuiltin(IN const char* FunctionName, IN std::vector<YYTK::RValue> Arguments) override {
        const std::string builtin(FunctionName);
        if (builtin == "variable_global_exists" && Arguments.size() == 1) {
            return YYTK::RValue(globals.contains(Arguments[0].ToString()));
        }
        if (builtin == "variable_global_get" && Arguments.size() == 1) {
            const auto found = globals.find(Arguments[0].ToString());
            return found == globals.end() ? YYTK::RValue() : found->second;
        }
        if (builtin == "variable_global_set" && Arguments.size() == 2) {
            globals[Arguments[0].ToString()] = Arguments[1];
            return YYTK::RValue();
        }
        if (builtin == "json_decode" && Arguments.size() == 1) {
            return YYTK::RValue(7001.0);
        }
        if (builtin == "game_restart" && Arguments.empty()) {
            ++gameRestartCalls;
            return YYTK::RValue();
        }
        return YYTK::RValue();
    }

    Aurie::AurieStatus Create() override { return Aurie::AURIE_SUCCESS; }
    void Destroy() override {}
    void QueryVersion(OUT short& Major, OUT short& Minor, OUT short& Patch) override {
        Major = 0; Minor = 0; Patch = 0;
    }
    Aurie::AurieStatus GetNamedRoutineIndex(IN const char*, OUT int* FunctionIndex) override {
        *FunctionIndex = -1;
        return Aurie::AURIE_OBJECT_NOT_FOUND;
    }
    Aurie::AurieStatus GetNamedRoutinePointer(IN const char*, OUT PVOID* FunctionPointer) override {
        *FunctionPointer = nullptr;
        return Aurie::AURIE_OBJECT_NOT_FOUND;
    }
    Aurie::AurieStatus GetGlobalInstance(OUT YYTK::CInstance** Instance) override {
        *Instance = nullptr;
        return Aurie::AURIE_OBJECT_NOT_FOUND;
    }
    Aurie::AurieStatus CallBuiltinEx(OUT YYTK::RValue& Result, IN const char*, IN YYTK::CInstance*,
        IN YYTK::CInstance*, IN std::vector<YYTK::RValue>) override {
        Result = YYTK::RValue();
        return Aurie::AURIE_OBJECT_NOT_FOUND;
    }
    void Print(IN YYTK::CmColor, IN std::string_view, IN ...) override {}
    void PrintInfo(IN std::string_view, IN ...) override {}
    void PrintWarning(IN std::string_view, IN ...) override {}
    void PrintError(IN std::string_view, IN const int, IN std::string_view, IN ...) override {}
    Aurie::AurieStatus CreateCallback(IN Aurie::AurieModule*, IN YYTK::EventTriggers, IN PVOID, IN int32_t) override {
        return Aurie::AURIE_OBJECT_NOT_FOUND;
    }
    Aurie::AurieStatus RemoveCallback(IN Aurie::AurieModule*, IN PVOID) override {
        return Aurie::AURIE_OBJECT_NOT_FOUND;
    }
    Aurie::AurieStatus GetInstanceMember(IN YYTK::RValue, IN const char*, OUT YYTK::RValue*& Member) override {
        Member = nullptr;
        return Aurie::AURIE_OBJECT_NOT_FOUND;
    }
    Aurie::AurieStatus EnumInstanceMembers(IN YYTK::RValue,
        IN std::function<bool(IN const char*, YYTK::RValue*)>) override {
        return Aurie::AURIE_OBJECT_NOT_FOUND;
    }
    Aurie::AurieStatus RValueToString(IN const YYTK::RValue&, OUT std::string& String) override {
        String.clear();
        return Aurie::AURIE_OBJECT_NOT_FOUND;
    }
    Aurie::AurieStatus StringToRValue(IN const std::string_view, OUT YYTK::RValue& Value) override {
        Value = YYTK::RValue();
        return Aurie::AURIE_OBJECT_NOT_FOUND;
    }
    const YYTK::YYRunnerInterface& GetRunnerInterface() override { return runner_; }
    void InvalidateAllCaches() override {}
    Aurie::AurieStatus GetScriptData(IN int, OUT YYTK::CScript*& Script) override {
        Script = nullptr;
        return Aurie::AURIE_OBJECT_NOT_FOUND;
    }
    Aurie::AurieStatus GetBuiltinVariableIndex(IN std::string_view, OUT size_t& Index) override {
        Index = 0;
        return Aurie::AURIE_OBJECT_NOT_FOUND;
    }
    Aurie::AurieStatus GetBuiltinVariableInformation(IN size_t, OUT YYTK::RVariableRoutine*& VariableInformation) override {
        VariableInformation = nullptr;
        return Aurie::AURIE_OBJECT_NOT_FOUND;
    }
    Aurie::AurieStatus GetBuiltin(IN std::string_view, IN YYTK::CInstance*, OPTIONAL IN int, OUT YYTK::RValue& Value) override {
        Value = YYTK::RValue();
        return Aurie::AURIE_OBJECT_NOT_FOUND;
    }
    Aurie::AurieStatus SetBuiltin(IN std::string_view, IN YYTK::CInstance*, OPTIONAL IN int, IN YYTK::RValue&) override {
        return Aurie::AURIE_OBJECT_NOT_FOUND;
    }
    Aurie::AurieStatus GetArrayEntry(IN YYTK::RValue&, IN size_t, OUT YYTK::RValue*& ArrayElement) override {
        ArrayElement = nullptr;
        return Aurie::AURIE_INVALID_PARAMETER;
    }
    Aurie::AurieStatus GetArraySize(IN YYTK::RValue&, OUT size_t& Size) override {
        Size = 0;
        return Aurie::AURIE_INVALID_PARAMETER;
    }
    Aurie::AurieStatus GetRoomData(IN int32_t, OUT YYTK::CRoom*& Room) override {
        Room = nullptr;
        return Aurie::AURIE_OBJECT_NOT_FOUND;
    }
    Aurie::AurieStatus GetCurrentRoomData(OUT YYTK::CRoom*& CurrentRoom) override {
        CurrentRoom = nullptr;
        return Aurie::AURIE_OBJECT_NOT_FOUND;
    }
    Aurie::AurieStatus GetInstanceObject(IN int32_t, OUT YYTK::CInstance*& Instance) override {
        Instance = nullptr;
        return Aurie::AURIE_OBJECT_NOT_FOUND;
    }
    Aurie::AurieStatus InvokeWithObject(IN const YYTK::RValue&,
        IN std::function<void(YYTK::CInstance*, YYTK::CInstance*)>) override {
        return Aurie::AURIE_OBJECT_NOT_FOUND;
    }
    Aurie::AurieStatus GetVariableSlot(IN const YYTK::RValue&, IN const char*, OUT int32_t& Hash) override {
        Hash = 0;
        return Aurie::AURIE_OBJECT_NOT_FOUND;
    }
    Aurie::AurieStatus GetInstanceMemberCount(IN YYTK::RValue, OUT int32_t& Count) override {
        Count = 0;
        return Aurie::AURIE_INVALID_PARAMETER;
    }
    YYTK::RValue CallGameScript(IN std::string_view, IN const std::vector<YYTK::RValue>&) override {
        return YYTK::RValue();
    }
    Aurie::AurieStatus CallGameScriptEx(OUT YYTK::RValue& Result, IN std::string_view, IN YYTK::CInstance*,
        IN YYTK::CInstance*, IN const std::vector<YYTK::RValue>&) override {
        Result = YYTK::RValue();
        return Aurie::AURIE_OBJECT_NOT_FOUND;
    }
    bool IsInstanceOfObject(IN const YYTK::RValue&, IN std::string_view) override { return false; }

private:
    YYTK::YYRunnerInterface runner_{};
};

class AssetFixture final {
public:
    explicit AssetFixture(const std::string& json)
        : root_(fs::temp_directory_path() / ("soulmod-epoch-readiness-" +
              std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) {
        fs::create_directories(root_);
        std::ofstream output(root_ / "lang_ja.json", std::ios::binary);
        output << json;
    }
    ~AssetFixture() {
        std::error_code error;
        fs::remove_all(root_, error);
    }
    std::string AssetSha256() const {
        std::ifstream input(root_ / "lang_ja.json", std::ios::binary);
        const std::string json(std::istreambuf_iterator<char>(input), {});
        std::string error;
        return SoulMod::Sha256String(json, error);
    }
    const fs::path& Root() const { return root_; }

private:
    fs::path root_;
};

void ResetShared() {
    SoulMod::StringManager::Instance().Clear();
    SoulMod::FontManager::Instance().Clear();
    SoulMod::GameHookEngine::Instance().ClearGlobalJsonLoads();
}

SoulMod::ModOperation ConditionalGlobalLoad() {
    SoulMod::ModOperation operation;
    operation.id = "chapter1.language.global-map";
    operation.modId = "soulmod.runtime-proof.chapter1";
    operation.operationType = "global.json.load";
    operation.target = { "global", "lang_map" };
    operation.assetPath = "assets/lang/lang_ja.json";
    operation.conditionGlobal = "lang";
    operation.conditionEquals = "ja";
    operation.reads = { "global:lang", "asset:assets/lang/lang_ja.json" };
    operation.writes = { "global:lang_map" };
    return operation;
}

// KO ja at the menu: lang == ja, lang_map absent. The epoch must reach
// Applied by publishing its target instead of waiting Pending forever.
void Test_ja_menu_absent_target_reaches_applied() {
    ResetShared();
    AssetFixture fixture(R"({"menu.greeting":"hello"})");
    MenuToolkit toolkit;
    toolkit.globals["lang"] = YYTK::RValue(std::string_view("ja"));

    SoulMod::JsonEpoch epoch;
    const SoulMod::JsonGlobalLoad load{
        "lang_map", {}, fixture.Root() / "lang_ja.json", fixture.AssetSha256(), "epoch.mod"
    };
    std::string error;
    const SoulMod::JsonApplyResult result = SoulMod::ApplyVerifiedGlobalJson(epoch, load, toolkit, error);

    Require(result == SoulMod::JsonApplyResult::Applied, "ja menu with absent lang_map must apply the epoch");
    Require(epoch.State() == SoulMod::JsonEpochState::Applied, "ja menu epoch must reach Applied, not Pending");
    Require(toolkit.globals.contains("lang_map"), "applied epoch must publish the absent target global");
    Require(SoulMod::StringManager::Instance().GetReplacement("menu.greeting").has_value(),
        "applied epoch entries must become visible");
    std::cout << "PROBE ja-menu result=applied state=Applied target-published=true\n";
}

// EN en stays inactive: an Inactive epoch never selects restart readiness and
// publishes no translation, even though the shared table is otherwise usable.
void Test_en_stays_inactive_without_translation() {
    ResetShared();
    SoulMod::GameHookEngine::Instance().RegisterGlobalJsonLoad(ConditionalGlobalLoad(), "package");
    const SoulMod::GameHookEngine::GlobalJsonLoadState state =
        SoulMod::GameHookEngine::Instance().CaptureGlobalJsonLoadState();

    Require(state.size() == 1 && state[0].epochState == SoulMod::JsonEpochState::Inactive,
        "conditional epoch must start Inactive until its selector matches");
    const std::array<SoulMod::JsonEpochState, 1> states{ SoulMod::JsonEpochState::Inactive };
    Require(!SoulMod::AreSelectedGlobalJsonEpochsApplied(states),
        "en inactive epoch must not select restart readiness");
    Require(!SoulMod::GameHookEngine::Instance().IsPackageApplicable("soulmod.runtime-proof.chapter1"),
        "en inactive package must not be applicable");
    Require(!SoulMod::StringManager::Instance().GetReplacement("menu.greeting").has_value(),
        "inactive epoch must publish no translation");
    std::cout << "PROBE en state=Inactive restart-ready=false applicable=false\n";
}

// Selector mismatch deactivates: an Applied epoch returns to Inactive and
// hides its entries. (Deactivate only unpublishes owned strings, matching the
// present-target behavior; global restore happens on the conflict path.)
void Test_mismatch_deactivates_and_hides_entries() {
    ResetShared();
    AssetFixture fixture(R"({"menu.greeting":"hello"})");
    MenuToolkit toolkit;
    toolkit.globals["lang"] = YYTK::RValue(std::string_view("ja"));

    SoulMod::JsonEpoch epoch;
    const SoulMod::JsonGlobalLoad load{
        "lang_map", {}, fixture.Root() / "lang_ja.json", fixture.AssetSha256(), "epoch.mod"
    };
    std::string error;
    Require(SoulMod::ApplyVerifiedGlobalJson(epoch, load, toolkit, error) == SoulMod::JsonApplyResult::Applied,
        "mismatch test requires an applied epoch first");
    Require(epoch.Deactivate(), "selector mismatch must deactivate the applied epoch");
    Require(epoch.State() == SoulMod::JsonEpochState::Inactive, "deactivated epoch must be Inactive");
    Require(!SoulMod::StringManager::Instance().GetReplacement("menu.greeting").has_value(),
        "deactivated epoch must hide its entries");
    std::cout << "PROBE mismatch state=Inactive visible=false\n";
}

// Failed font creation blocks restart: the redirect is eligible and bound,
// but font_add failure means no font-ready and no restart claim.
void Test_failed_font_creation_blocks_restart() {
    ResetShared();
    SoulMod::FontManager::Instance().RegisterVirtualFont({ "soulmod.galmuri11", "assets/Galmuri11.ttf",
        -1, "epoch.mod", 10, false, false, 32, 55203, SoulMod::FontMetrics{} });
    SoulMod::FontManager::Instance().RegisterFontRedirect("fnt_ja_main", "soulmod.galmuri11", "epoch.mod");
    Require(SoulMod::FontManager::Instance().BindFontRedirects(
        [](const std::string&) { return std::optional<int32_t>{ 1 }; }),
        "eligible source font must bind through asset_get_index");
    Require(SoulMod::FontManager::Instance().GetRedirectedFontName(1) == std::optional<std::string>("soulmod.galmuri11"),
        "bound redirect must resolve the declared replacement");
    Require(SoulMod::FontManager::Instance().EnsureVirtualFontId("soulmod.galmuri11",
        [](const SoulMod::FontRegistration&) -> std::optional<int32_t> { return std::nullopt; }) == -1,
        "failed font_add must remain unavailable");
    Require(!SoulMod::RestartCoordinator::Instance().TryClaimRestart(true),
        "failed font creation must block the restart claim");
    std::cout << "PROBE font-fail redirect-bound=true font-id=-1 claim=blocked\n";
}

// Guarded restart claims exactly once: first ready request invokes
// game_restart a single time, the duplicate is rejected.
void Test_guarded_restart_claims_exactly_once() {
    ResetShared();
    MenuToolkit toolkit;
    SoulMod::RestartCoordinator::Instance().MarkFontReady();
    const std::array<SoulMod::JsonEpochState, 1> states{ SoulMod::JsonEpochState::Applied };

    Require(SoulMod::RestartCoordinator::Instance().RequestRestartIfReady(states, toolkit),
        "applied epoch plus ready font must grant the restart");
    Require(toolkit.gameRestartCalls == 1, "granted restart must invoke game_restart exactly once");
    Require(!SoulMod::RestartCoordinator::Instance().RequestRestartIfReady(states, toolkit),
        "duplicate restart claim must be rejected");
    Require(toolkit.gameRestartCalls == 1, "rejected claim must not invoke game_restart again");
    std::cout << "PROBE restart first=granted second=blocked game_restart_calls=1\n";
}

// Atomic rollback is preserved: a table conflict on a present target fails
// the epoch and restores the prior global without publishing.
void Test_conflict_rolls_back_present_target() {
    ResetShared();
    SoulMod::StringManager::Instance().RegisterStringReplacement("shared", "first", "alpha");
    AssetFixture fixture(R"({"shared":"second"})");
    MenuToolkit toolkit;
    toolkit.globals["lang_map"] = YYTK::RValue(std::string_view("before"));

    SoulMod::JsonEpoch epoch;
    const SoulMod::JsonGlobalLoad load{
        "lang_map", {}, fixture.Root() / "lang_ja.json", fixture.AssetSha256(), "beta"
    };
    std::string error;
    Require(SoulMod::ApplyVerifiedGlobalJson(epoch, load, toolkit, error) == SoulMod::JsonApplyResult::Failed,
        "table conflict must fail the epoch");
    Require(epoch.State() == SoulMod::JsonEpochState::Failed, "conflict must leave the epoch Failed");
    Require(toolkit.globals["lang_map"].ToString() == "before", "conflict must restore the prior global");
    Require(SoulMod::StringManager::Instance().GetReplacement("shared") == std::optional<std::string>("first"),
        "conflict must leave the shared table unchanged");
    Require(error.find("alpha") != std::string::npos && error.find("beta") != std::string::npos,
        "conflict error must name both mod IDs");
    std::cout << "PROBE conflict state=Failed global-restored=true table-preserved=true\n";
}

// Create-undo on conflict: when the target was absent before apply, a table
// conflict still fails closed and undoes the created global back to undefined
// so native lookups fall back instead of reading unpublished Korean.
void Test_absent_target_conflict_undoes_creation() {
    ResetShared();
    SoulMod::StringManager::Instance().RegisterStringReplacement("shared", "first", "alpha");
    AssetFixture fixture(R"({"shared":"second"})");
    MenuToolkit toolkit;

    SoulMod::JsonEpoch epoch;
    const SoulMod::JsonGlobalLoad load{
        "lang_map", {}, fixture.Root() / "lang_ja.json", fixture.AssetSha256(), "beta"
    };
    std::string error;
    Require(SoulMod::ApplyVerifiedGlobalJson(epoch, load, toolkit, error) == SoulMod::JsonApplyResult::Failed,
        "absent-target conflict must fail the epoch");
    Require(epoch.State() == SoulMod::JsonEpochState::Failed, "absent-target conflict must leave the epoch Failed");
    const auto created = toolkit.globals.find("lang_map");
    Require(created != toolkit.globals.end() && created->second.m_Kind == YYTK::VALUE_UNDEFINED,
        "absent-target conflict must undo the created global");
    Require(SoulMod::StringManager::Instance().GetReplacement("shared") == std::optional<std::string>("first"),
        "absent-target conflict must leave the shared table unchanged");
    std::cout << "PROBE absent-conflict state=Failed target-undone=true table-preserved=true\n";
}

// Hash gate is preserved: a tampered asset fails closed.
void Test_tampered_asset_fails_closed() {
    ResetShared();
    AssetFixture fixture(R"({"menu.greeting":"hello"})");
    MenuToolkit toolkit;
    toolkit.globals["lang"] = YYTK::RValue(std::string_view("ja"));

    SoulMod::JsonEpoch epoch;
    const SoulMod::JsonGlobalLoad load{
        "lang_map", {}, fixture.Root() / "lang_ja.json", std::string(64, '0'), "epoch.mod"
    };
    std::string error;
    Require(SoulMod::ApplyVerifiedGlobalJson(epoch, load, toolkit, error) == SoulMod::JsonApplyResult::Failed,
        "tampered asset hash must fail the epoch");
    Require(epoch.State() == SoulMod::JsonEpochState::Failed, "hash failure must leave the epoch Failed");
    Require(!toolkit.globals.contains("lang_map"), "hash failure must not publish the target");
    std::cout << "PROBE hash state=Failed target-published=false\n";
}

// Applicability stays all-epochs-Applied: Pending blocks, Applied selects.
void Test_package_applicability_requires_all_applied() {
    ResetShared();
    SoulMod::ModOperation operation;
    operation.id = "epoch.op";
    operation.modId = "epoch.mod";
    operation.operationType = "global.json.load";
    operation.target = { "global", "lang_map" };
    SoulMod::GameHookEngine::Instance().RegisterGlobalJsonLoad(operation, "package");
    Require(!SoulMod::GameHookEngine::Instance().IsPackageApplicable("epoch.mod"),
        "pending epoch must block package applicability");

    SoulMod::GameHookEngine::GlobalJsonLoadEntryState applied;
    applied.operation = operation;
    applied.packagePath = "package";
    applied.epochState = SoulMod::JsonEpochState::Applied;
    SoulMod::GameHookEngine::Instance().RestoreGlobalJsonLoadState({ applied });
    Require(SoulMod::GameHookEngine::Instance().IsPackageApplicable("epoch.mod"),
        "applied epoch must select package applicability");
    std::cout << "PROBE applicability pending=false applied=true\n";
}

}

int main() {
    Test_ja_menu_absent_target_reaches_applied();
    Test_en_stays_inactive_without_translation();
    Test_mismatch_deactivates_and_hides_entries();
    Test_failed_font_creation_blocks_restart();
    Test_guarded_restart_claims_exactly_once();
    Test_conflict_rolls_back_present_target();
    Test_absent_target_conflict_undoes_creation();
    Test_tampered_asset_fails_closed();
    Test_package_applicability_requires_all_applied();
    ResetShared();
    if (failures != 0) return 1;
    std::cout << "RESULT: PASS (epoch readiness menu gate)\n";
    return 0;
}
