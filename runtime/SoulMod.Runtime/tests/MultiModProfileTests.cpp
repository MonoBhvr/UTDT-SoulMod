#include "SoulMod/MultiModProfile.hpp"
#include "SoulMod/HookManager.hpp"
#include "SoulMod/RuntimeHookExecutor.hpp"
#include "SoulMod/StringManager.hpp"

#include <algorithm>
#include <iostream>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

int failures = 0;

void Require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

class HookHost final : public SoulMod::RuntimeHookHost {
public:
    bool ResolveRoutine(std::string_view, SoulMod::RuntimeRoutine& routine) override {
        routine = { SoulMod::RuntimeRoutineKind::Builtin, reinterpret_cast<void*>(1) };
        return true;
    }

    bool CreateRuntimeHook(std::string_view identifier, const SoulMod::RuntimeRoutine&, void*, void*& original) override {
        installed.push_back(std::string(identifier));
        original = reinterpret_cast<void*>(1);
        return true;
    }

    bool RemoveRuntimeHook(std::string_view identifier) override {
        std::erase(installed, std::string(identifier));
        return true;
    }

    bool InvokeRoutine(const SoulMod::RuntimeRoutine&, SoulMod::HookInvocation&) override { return true; }

    std::vector<std::string> installed;
};

HookHost hookHost;

SoulMod::ModOperation MakeOperation(
    std::string id,
    std::string type,
    std::string target,
    std::string value,
    std::string expected = {}) {
    SoulMod::ModOperation operation;
    operation.id = std::move(id);
    operation.operationType = std::move(type);
    const size_t separator = target.find(':');
    operation.target = { target.substr(0, separator), target.substr(separator + 1) };
    operation.value = std::move(value);
    operation.reads = { target };
    operation.writes = { std::move(target) };
    if (!expected.empty()) operation.precondition = SoulMod::OperationPrecondition{ std::move(expected), {} };
    return operation;
}

SoulMod::LoadedModPackage MakePackage(
    std::string id,
    std::string archiveSha256,
    std::vector<SoulMod::ModOperation> operations) {
    SoulMod::LoadedModPackage package;
    package.manifest.id = std::move(id);
    package.manifest.version = "1.0.0";
    package.manifest.packageArchiveSha256 = std::move(archiveSha256);
    for (SoulMod::ModOperation& operation : operations) operation.modId = package.manifest.id;
    package.operations = std::move(operations);
    return package;
}

void ResetState() {
    SoulMod::StringManager::Instance().Clear();
    SoulMod::RuntimeHookExecutor::Instance().UninstallAll();
    SoulMod::RuntimeHookExecutor::Instance().Detach();
    hookHost.installed.clear();
    SoulMod::RuntimeHookExecutor::Instance().Attach(hookHost);
    SoulMod::OperationsResolver::Instance().SetCommitFailureAfterForTesting(std::nullopt);
}

void Test_two_package_profile_is_byte_identical_across_runs() {
    const auto alpha = MakePackage("alpha", std::string(64, 'a'), {
        MakeOperation("alpha.string", "string.replace", "string:alpha", "new-alpha", "old-alpha"),
    });
    const auto beta = MakePackage("beta", std::string(64, 'b'), {
        MakeOperation("beta.string", "string.replace", "string:beta", "new-beta", "old-beta"),
    });

    const SoulMod::ProfileBuildResult first = SoulMod::MultiModProfileRuntime::Build(
        SoulMod::OperationsResolver::ResolvePackages({ beta, alpha }));
    const SoulMod::ProfileBuildResult second = SoulMod::MultiModProfileRuntime::Build(
        SoulMod::OperationsResolver::ResolvePackages({ alpha, beta }));

    Require(first.success && second.success, "two independent packages must build profiles");
    Require(first.profile.serialization == second.profile.serialization, "profile serialization must be byte-identical");
    Require(first.profile.sha256 == second.profile.sha256, "profile hash must be reproducible");
    Require(first.profile.enabledPackages.size() == 2 && first.profile.enabledPackages[0].packageId == "alpha",
        "profile packages must use resolved lexical order");
}

void Test_profile_rejects_a_noncanonical_package_identity() {
    const auto package = MakePackage("alpha", {}, {
            MakeOperation("alpha.string", "string.replace", "string:alpha", "new-alpha", "old-alpha"),
        });
    const SoulMod::ProfileBuildResult result = SoulMod::MultiModProfileRuntime::Build(
        SoulMod::OperationsResolver::ResolvePackages({ package }));
    Require(!result.success && result.profile.conflicts.size() == 1 &&
        result.profile.conflicts[0].reason == "canonical package archive SHA-256 is required",
        "profiles must reject cache-directory identities without a canonical archive digest");
    ResetState();
    const SoulMod::ProfileApplyResult applied = SoulMod::MultiModProfileRuntime::Apply({ package });
    Require(!applied.report.success && SoulMod::StringManager::Instance().GetReplacementCount() == 0,
        "a package without a canonical archive digest must never begin application");
}

void Test_hard_conflict_returns_launcher_data_before_hooks() {
    ResetState();
    const auto first = MakePackage("first", std::string(64, 'c'), {
        MakeOperation("first.replace", "hook.replace", "hook:draw", "first.payload"),
    });
    const auto second = MakePackage("second", std::string(64, 'd'), {
        MakeOperation("second.replace", "hook.replace", "hook:draw", "second.payload"),
    });

    const SoulMod::ProfileApplyResult applied = SoulMod::MultiModProfileRuntime::Apply({ second, first });

    Require(!applied.report.success && applied.profile.conflicts.size() == 1,
        "exclusive hooks must return one structured profile conflict");
    const SoulMod::ProfileConflict& conflict = applied.profile.conflicts.front();
    Require(conflict.classification == SoulMod::ResolutionClass::HardReplacement &&
        conflict.packageId == "second" && conflict.otherPackageId == "first" && conflict.targetKey == "hook:draw",
        "launcher conflict data must name both operations and their semantic target");
    Require(hookHost.installed.empty() && SoulMod::HookManager::Instance().GetActiveHookCount() == 0,
        "hard conflicts must block physical and logical hooks before commit");
}

void Test_mergeable_profiles_apply_together_and_rollback_completely() {
    ResetState();
    const auto alpha = MakePackage("alpha", std::string(64, 'e'), {
        MakeOperation("alpha.string", "string.add", "string:alpha", "translated-alpha"),
    });
    const auto beta = MakePackage("beta", std::string(64, 'f'), {
        MakeOperation("beta.hook", "hook.before", "hook:draw", "beta.payload"),
    });

    const SoulMod::ProfileApplyResult applied = SoulMod::MultiModProfileRuntime::Apply({ beta, alpha });
    Require(applied.report.success && applied.profile.resolutions.size() == 2,
        "mergeable effects must share one profile transaction");
    Require(SoulMod::StringManager::Instance().GetReplacement("alpha") == std::optional<std::string>("translated-alpha") &&
        SoulMod::HookManager::Instance().GetActiveHookCount() == 1 && hookHost.installed.size() == 1,
        "both mergeable effects must commit together");

    ResetState();
    SoulMod::OperationsResolver::Instance().SetCommitFailureAfterForTesting(2);
    const SoulMod::ProfileApplyResult rolledBack = SoulMod::MultiModProfileRuntime::Apply({ alpha, beta });
    Require(!rolledBack.report.success && rolledBack.report.outcome == SoulMod::ResolutionOutcome::ApplyFailed,
        "injected profile commit failure must fail the transaction");
    Require(SoulMod::StringManager::Instance().GetReplacementCount() == 0 &&
        SoulMod::HookManager::Instance().GetActiveHookCount() == 0 && hookHost.installed.empty(),
        "profile rollback must leave zero committed side effects");
}

}

int main() {
    Test_two_package_profile_is_byte_identical_across_runs();
    Test_profile_rejects_a_noncanonical_package_identity();
    Test_hard_conflict_returns_launcher_data_before_hooks();
    Test_mergeable_profiles_apply_together_and_rollback_completely();
    ResetState();
    if (failures != 0) return 1;
    std::cout << "RESULT: PASS (deterministic multi-mod profiles)\n";
    return 0;
}
