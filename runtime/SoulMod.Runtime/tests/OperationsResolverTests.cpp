#include "SoulMod/OperationsResolver.hpp"
#include "SoulMod/CodeReplaceExecutor.hpp"
#include "SoulMod/RuntimeHookExecutor.hpp"

#include "SoulMod/FontManager.hpp"
#include "SoulMod/GameHookEngine.hpp"
#include "SoulMod/HookManager.hpp"
#include "SoulMod/Logger.hpp"
#include "SoulMod/StringManager.hpp"
#include "SoulMod/YYToolkitAdapter.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {
namespace fs = std::filesystem;

int failures = 0;
constexpr char AssetHash[] = "d59386e0ae435e292fbe0ebcdb954b75ed5fb3922091277cb19f798fc5d50718";
constexpr char JsonHash[] = "1f1e1cbb3fd6d3091cb7f871ef26642cb0579556ed5c03a11ef4e5c73c3cfc9a";

void Require(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

struct OperationSpec {
    std::string id;
    std::string type;
    std::string key;
    std::string value;
    std::string expected;
};

class HookHost final : public SoulMod::RuntimeHookHost {
public:
    bool ResolveRoutine(std::string_view, SoulMod::RuntimeRoutine& routine) override {
        if (!resolve) return false;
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
    bool resolve = true;
    std::vector<std::string> installed;
};

class CodeHost final : public SoulMod::CodeReplaceHost {
public:
    std::vector<SoulMod::RuntimeCodeCandidate> ResolveCode(std::string_view name) override {
        return candidates;
    }
    bool ResolveReplacement(std::string_view hash, int instructionCount, void*& routine) override {
        if (hash != replacementHash || instructionCount != replacementInstructionCount) return false;
        routine = replacement;
        return true;
    }
    bool InstallCodeReplacement(const SoulMod::RuntimeCodeBinding& binding, void*& original) override {
        installed.push_back(binding.identifier);
        original = reinterpret_cast<void*>(1);
        return true;
    }
    bool RemoveCodeReplacement(std::string_view identifier) override {
        std::erase(installed, std::string(identifier));
        return true;
    }
    std::vector<SoulMod::RuntimeCodeCandidate> candidates;
    std::string replacementHash;
    int replacementInstructionCount = -1;
    void* replacement = reinterpret_cast<void*>(3);
    std::vector<std::string> installed;
};

HookHost hookHost;
CodeHost codeHost;

SoulMod::ModOperation MakeOperation(const OperationSpec& spec) {
    SoulMod::ModOperation operation;
    operation.id = spec.id;
    operation.operationType = spec.type;
    operation.target = { spec.key.substr(0, spec.key.find(':')), spec.key.substr(spec.key.find(':') + 1) };
    operation.value = spec.value;
    operation.reads = { spec.key };
    operation.writes = { spec.key };
    if (!spec.expected.empty()) operation.precondition = SoulMod::OperationPrecondition{ spec.expected, {} };
    return operation;
}

SoulMod::LoadedModPackage MakePackage(std::string id, std::vector<SoulMod::ModOperation> operations) {
    SoulMod::LoadedModPackage package;
    package.manifest.id = std::move(id);
    for (SoulMod::ModOperation& operation : operations) operation.modId = package.manifest.id;
    package.operations = std::move(operations);
    return package;
}

class TransactionFixture final {
public:
    TransactionFixture()
        : root_(fs::temp_directory_path() / ("soulmod-operation-transaction-" +
              std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) {
        fs::create_directories(root_ / "assets");
        Write(root_ / "assets" / "asset.bin", "asset");
        Write(root_ / "assets" / "lang.json", R"({"transaction":"translated"})");
    }

    ~TransactionFixture() {
        ResetManagers();
        SoulMod::Logger::Instance().Shutdown();
        std::error_code error;
        fs::remove_all(root_, error);
    }

    SoulMod::LoadedModPackage Package() const {
        std::vector<SoulMod::ModOperation> operations;
        operations.push_back(MakeOperation({ "transaction.string", "string.add", "string:new", "translated", {} }));

        SoulMod::ModOperation font = MakeOperation({ "transaction.font", "font.register", "font:new", {}, {} });
        SetAsset(font);
        operations.push_back(std::move(font));
        operations.push_back(MakeOperation({ "transaction.redirect", "font.redirect", "font:source", "new", {} }));
        operations.push_back(MakeOperation({ "transaction.hook", "hook.before", "hook:draw", "payload.transaction", {} }));

        SoulMod::ModOperation global = MakeOperation({ "transaction.global", "global.json.load", "global:lang_map", {}, {} });
        global.assetPath = "assets/lang.json";
        global.assetSha256 = JsonHash;
        operations.push_back(std::move(global));

        SoulMod::ModOperation file = MakeOperation({ "transaction.file", "resource.redirect", "file:lang.json", {}, {} });
        SetAsset(file);
        operations.push_back(std::move(file));

        SoulMod::LoadedModPackage package = MakePackage("transaction", std::move(operations));
        package.manifest.packagePath = root_.string();
        return package;
    }

    SoulMod::LoadedModPackage HookPackage() const {
        return MakePackage("hooks", {
            MakeOperation({ "hooks.before", "hook.before", "hook:before", "payload.before", {} }),
            MakeOperation({ "hooks.after", "hook.after", "hook:after", "payload.after", {} }),
            MakeOperation({ "hooks.replace", "hook.replace", "hook:replace", "payload.replace", {} }),
        });
    }

    const fs::path& Root() const { return root_; }

    static void ResetManagers() {
        SoulMod::StringManager::Instance().Clear();
        SoulMod::FontManager::Instance().Clear();
        SoulMod::RuntimeHookExecutor::Instance().UninstallAll();
        SoulMod::RuntimeHookExecutor::Instance().Detach();
        hookHost.installed.clear();
        hookHost.resolve = true;
        SoulMod::RuntimeHookExecutor::Instance().Attach(hookHost);
        SoulMod::CodeReplaceExecutor::Instance().UninstallAll();
        SoulMod::CodeReplaceExecutor::Instance().Detach();
        codeHost.candidates.clear();
        codeHost.replacementHash.clear();
        codeHost.replacementInstructionCount = -1;
        codeHost.replacement = reinterpret_cast<void*>(3);
        codeHost.installed.clear();
        SoulMod::CodeReplaceExecutor::Instance().Attach(codeHost);
        SoulMod::GameHookEngine::Instance().ClearGlobalJsonLoads();
        SoulMod::YYToolkitAdapter::Instance().ClearFileRedirects();
        SoulMod::OperationsResolver::Instance().SetCommitFailureAfterForTesting(std::nullopt);
    }

private:
    static void Write(const fs::path& path, const std::string& value) {
        std::ofstream output(path, std::ios::binary);
        output << value;
    }

    static void SetAsset(SoulMod::ModOperation& operation) {
        operation.assetPath = "assets/asset.bin";
        operation.assetSha256 = AssetHash;
    }

    fs::path root_;
};

SoulMod::ResolutionReport Resolve(std::vector<SoulMod::LoadedModPackage> packages) {
    return SoulMod::OperationsResolver::ResolvePackages(packages);
}

SoulMod::ModOperation MakeCodeOperation() {
    SoulMod::ModOperation operation = MakeOperation({ "code.demo", "code.replace", "code:gml_Script_demo",
        "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb", {} });
    operation.precondition = SoulMod::OperationPrecondition{ {},
        "55fb2ee8a3391f18b089ce819151ea4adc49bac88c6abfc3115ac26b2a9e0888" };
    operation.codeBytecodeSha256 = operation.value;
    operation.codeInstructionCount = 3;
    return operation;
}

void Test_mergeable_strings_build_a_plan() {
    const auto report = Resolve({
        MakePackage("beta", { MakeOperation({ "beta.text", "string.replace", "string:beta", "new-beta", "old-beta" }) }),
        MakePackage("alpha", { MakeOperation({ "alpha.text", "string.replace", "string:alpha", "new-alpha", "old-alpha" }) }),
    });
    Require(report.success, "independent string changes must resolve");
    Require(report.plan.size() == 2, "both string changes must be planned");
    Require(report.plan[0].packageId == "alpha" && report.plan[1].packageId == "beta", "independent packages must use lexical order");
    Require(report.plan[0].classification == SoulMod::ResolutionClass::MergeableString, "string changes must be classified as mergeable");
}

void Test_ordered_hooks_are_planned_in_package_order() {
    const auto report = Resolve({
        MakePackage("zeta", { MakeOperation({ "zeta.before", "hook.before", "hook:draw", "payload.before", {} }) }),
        MakePackage("alpha", { MakeOperation({ "alpha.after", "hook.after", "hook:draw", "payload.after", {} }) }),
    });
    Require(report.success, "ordered hooks must resolve");
    Require(report.plan.size() == 2 && report.plan[0].packageId == "alpha", "hooks must inherit deterministic package order");
    Require(report.plan[0].classification == SoulMod::ResolutionClass::OrderedHook, "hooks must be classified as ordered");
}

void Test_soft_properties_are_mergeable_when_keys_differ() {
    const auto report = Resolve({
        MakePackage("fonts", { MakeOperation({ "fonts.main", "font.redirect", "font:main", "virtual-main", {} }) }),
        MakePackage("files", { MakeOperation({ "files.data", "resource.redirect", "file:data.win", "assets/data.win", {} }) }),
    });
    Require(report.success, "independent soft properties must resolve");
    Require(report.plan[0].classification == SoulMod::ResolutionClass::SoftProperty, "font redirect must be a soft property");
    Require(report.plan[1].classification == SoulMod::ResolutionClass::SoftProperty, "file redirect must be a soft property");
}

void Test_conflicting_preconditions_fail_closed() {
    const auto report = Resolve({
        MakePackage("first", { MakeOperation({ "first.text", "string.replace", "string:greeting", "one", "old-one" }) }),
        MakePackage("second", { MakeOperation({ "second.text", "string.replace", "string:greeting", "two", "old-two" }) }),
    });
    Require(!report.success && report.outcome == SoulMod::ResolutionOutcome::Conflict, "precondition mismatch must fail resolution");
    Require(report.issues.size() == 1 && report.issues[0].classification == SoulMod::ResolutionClass::PreconditionConflict, "precondition conflict must be actionable");
}

void Test_exclusive_and_hard_replacements_fail_closed() {
    const auto exclusive = Resolve({
        MakePackage("first", { MakeOperation({ "first.replace", "hook.replace", "hook:draw", "payload.first", {} }) }),
        MakePackage("second", { MakeOperation({ "second.replace", "hook.replace", "hook:draw", "payload.second", {} }) }),
    });
    Require(!exclusive.success && exclusive.issues[0].classification == SoulMod::ResolutionClass::HardReplacement, "same exclusive hook target must conflict");

    const auto hard = Resolve({
        MakePackage("first", { MakeOperation({ "first.resource", "resource.replace", "file:data.win", "one", {} }) }),
        MakePackage("second", { MakeOperation({ "second.resource", "resource.replace", "file:data.win", "two", {} }) }),
    });
    Require(!hard.success && hard.issues[0].classification == SoulMod::ResolutionClass::HardReplacement, "hard replacements must never choose a winner");
}

void Test_unsupported_and_duplicate_operations_are_rejected() {
    SoulMod::ModOperation malformedCode = MakeOperation({ "code.replace", "code.replace", "code:draw", "new", {} });
    const auto unsupported = Resolve({ MakePackage("code", { malformedCode }) });
    Require(!unsupported.success && unsupported.outcome == SoulMod::ResolutionOutcome::InvalidOperation,
        "malformed code replacement must fail closed at the typed operation boundary");

    const auto duplicate = Resolve({
        MakePackage("first", { MakeOperation({ "shared.id", "string.replace", "string:first", "new", "old" }) }),
        MakePackage("second", { MakeOperation({ "shared.id", "string.replace", "string:second", "new", "old" }) }),
    });
    Require(!duplicate.success && duplicate.outcome == SoulMod::ResolutionOutcome::DuplicateOperationId, "duplicate operation ids must be rejected");
}

void Test_code_replace_rejection_is_typed_noop_and_success_rolls_back() {
    TransactionFixture fixture;
    TransactionFixture::ResetManagers();
    const SoulMod::LoadedModPackage package = MakePackage("code", { MakeCodeOperation() });
    codeHost.candidates = { { { "gml_Script_demo",
        "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc", 2 }, reinterpret_cast<void*>(2) } };
    const fs::path logPath = fixture.Root() / "code-replace.log";
    SoulMod::Logger::Instance().Initialize(logPath.string());

    const SoulMod::ResolutionReport mismatch = SoulMod::OperationsResolver::Instance().ApplyModPackages({ package });
    SoulMod::Logger::Instance().Shutdown();

    Require(mismatch.success && mismatch.outcome == SoulMod::ResolutionOutcome::ManualReviewRequired && mismatch.issues.size() == 1 &&
        mismatch.issues[0].outcome == SoulMod::ResolutionOutcome::ManualReviewRequired,
        "code fingerprint mismatch commits a typed manual-review no-op");
    Require(codeHost.installed.empty(), "code fingerprint mismatch preserves original runtime path");
    std::ifstream log(logPath, std::ios::binary);
    const std::string logged(std::istreambuf_iterator<char>(log), {});
    Require(logged.find("[CODE_REPLACE_MANUAL_REVIEW_REQUIRED]") != std::string::npos,
        "manual-review code rejection is written to the runtime log");

    TransactionFixture::ResetManagers();
    codeHost.candidates = { { { "gml_Script_demo",
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", 2 }, reinterpret_cast<void*>(2) } };
    const SoulMod::ResolutionReport unsupported = SoulMod::OperationsResolver::Instance().ApplyModPackages({ package });
    Require(unsupported.success && unsupported.issues.size() == 1 &&
        unsupported.issues[0].outcome == SoulMod::ResolutionOutcome::ManualReviewRequired && codeHost.installed.empty(),
        "missing runtime replacement payload is a typed no-op that preserves the original path");

    TransactionFixture::ResetManagers();
    codeHost.candidates = { { { "gml_Script_demo",
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", 2 }, reinterpret_cast<void*>(2) } };
    codeHost.replacementHash = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
    codeHost.replacementInstructionCount = 3;
    SoulMod::OperationsResolver::Instance().SetCommitFailureAfterForTesting(1);
    const SoulMod::ResolutionReport rolledBack = SoulMod::OperationsResolver::Instance().ApplyModPackages({ package });
    Require(!rolledBack.success && codeHost.installed.empty() &&
        SoulMod::CodeReplaceExecutor::Instance().ActiveReplacementCount() == 0,
        "transaction rollback removes a matching code replacement and restores the original path");
}

SoulMod::ModOperation MakeHookReplaceForCodeTarget() {
    return MakeOperation({ "hook.demo", "hook.replace", "hook:gml_Script_demo", "payload.demo", {} });
}

size_t JournalIndex(const std::vector<std::string>& journal, const std::string& prefix) {
    for (size_t index = 0; index < journal.size(); ++index) {
        if (journal[index].starts_with(prefix)) return index;
    }
    return journal.size();
}

void Test_hook_replace_is_attempted_before_code_replace_for_same_code_target() {
    TransactionFixture::ResetManagers();
    SoulMod::LoadedModPackage package = MakePackage("codemix", { MakeCodeOperation(), MakeHookReplaceForCodeTarget() });
    codeHost.candidates = { { { "gml_Script_demo",
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", 2 }, reinterpret_cast<void*>(2) } };
    codeHost.replacementHash = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
    codeHost.replacementInstructionCount = 3;

    const SoulMod::ResolutionReport report = SoulMod::OperationsResolver::Instance().ApplyModPackages({ package });

    Require(report.success, "hook-covered code target must still succeed");
    Require(report.plan.size() == 2 && report.plan[0].operation.operationType == "hook.replace",
        "resolved plan must order hook.replace before code.replace for the same CODE target");
    Require(hookHost.installed.size() == 1, "hook.replace wrapper must install before code.replace is considered");
    Require(codeHost.installed.empty() && SoulMod::CodeReplaceExecutor::Instance().ActiveReplacementCount() == 0,
        "code.replace fallback must be skipped once hook.replace covers the CODE target");
    Require(report.issues.empty(), "covered fallback must not record a manual-review issue");
    const size_t hookCommit = JournalIndex(report.journal, "COMMIT codemix/hook.demo");
    const size_t codeSkip = JournalIndex(report.journal, "SKIP codemix/code.demo");
    Require(hookCommit < report.journal.size() && codeSkip < report.journal.size() && hookCommit < codeSkip,
        "hook wrapper commit must precede the code fallback skip in the journal");
    Require(JournalIndex(report.journal, "COMMIT codemix/code.demo") == report.journal.size(),
        "skipped code fallback must never commit");
}

void Test_code_replace_falls_back_when_no_hook_covers_target() {
    TransactionFixture::ResetManagers();
    codeHost.candidates = { { { "gml_Script_demo",
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", 2 }, reinterpret_cast<void*>(2) } };
    codeHost.replacementHash = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
    codeHost.replacementInstructionCount = 3;
    const SoulMod::LoadedModPackage package = MakePackage("codeonly", { MakeCodeOperation() });

    const SoulMod::ResolutionReport report = SoulMod::OperationsResolver::Instance().ApplyModPackages({ package });

    Require(report.success && report.issues.empty(), "code.replace must apply when no hook covers the target");
    Require(codeHost.installed.size() == 1 &&
        SoulMod::CodeReplaceExecutor::Instance().ActiveReplacementCount() == 1,
        "code fallback must install exactly one reversible replacement when the hook is absent");
}

void Test_missing_code_payload_is_typed_manual_review_without_partial_apply() {
    TransactionFixture::ResetManagers();
    SoulMod::LoadedModPackage package = MakePackage("payloardless", {
        MakeOperation({ "payloardless.text", "string.add", "string:rx", "new", {} }),
        MakeCodeOperation(),
    });

    const SoulMod::ResolutionReport missingTarget = SoulMod::OperationsResolver::Instance().ApplyModPackages({ package });
    Require(missingTarget.success && missingTarget.outcome == SoulMod::ResolutionOutcome::ManualReviewRequired,
        "empty ResolveCode must stay a typed manual-review success");
    Require(missingTarget.issues.size() == 1 &&
        missingTarget.issues[0].outcome == SoulMod::ResolutionOutcome::ManualReviewRequired,
        "missing code target must record exactly one manual-review issue");
    Require(SoulMod::StringManager::Instance().GetReplacementCount() == 1,
        "manual-review code path must leave the committed string intact");
    Require(codeHost.installed.empty(), "missing code target must install nothing");

    TransactionFixture::ResetManagers();
    codeHost.candidates = { { { "gml_Script_demo",
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", 2 }, reinterpret_cast<void*>(2) } };
    const SoulMod::ResolutionReport missingPayload = SoulMod::OperationsResolver::Instance().ApplyModPackages({ package });
    Require(missingPayload.success && missingPayload.outcome == SoulMod::ResolutionOutcome::ManualReviewRequired &&
        missingPayload.issues.size() == 1 && codeHost.installed.empty() &&
        SoulMod::StringManager::Instance().GetReplacementCount() == 1,
        "false ResolveReplacement must stay a typed manual-review success without partial code apply");

    TransactionFixture::ResetManagers();
    codeHost.candidates = { { { "gml_Script_demo",
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", 2 }, reinterpret_cast<void*>(2) } };
    codeHost.replacementHash = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
    codeHost.replacementInstructionCount = 3;
    SoulMod::OperationsResolver::Instance().SetCommitFailureAfterForTesting(1);
    const SoulMod::ResolutionReport rolledBack = SoulMod::OperationsResolver::Instance().ApplyModPackages({ package });
    Require(!rolledBack.success && rolledBack.outcome == SoulMod::ResolutionOutcome::ApplyFailed,
        "injected failure must fail the mixed string/code package");
    Require(SoulMod::StringManager::Instance().GetReplacementCount() == 0 && codeHost.installed.empty() &&
        SoulMod::CodeReplaceExecutor::Instance().ActiveReplacementCount() == 0,
        "rollback must remove the committed string and leave no code replacement behind");
}

void Test_read_write_overlap_and_invalid_preconditions_are_rejected() {
    SoulMod::ModOperation reader = MakeOperation({ "reader.text", "string.replace", "string:reader", "new", "old" });
    reader.reads = { "string:writer" };
    const auto overlap = Resolve({
        MakePackage("alpha", { MakeOperation({ "writer.text", "string.replace", "string:writer", "new", "old" }) }),
        MakePackage("beta", { reader }),
    });
    Require(!overlap.success && overlap.issues[0].classification == SoulMod::ResolutionClass::ReadWriteConflict, "read/write overlap must fail closed");

    const auto missing = Resolve({ MakePackage("broken", { MakeOperation({ "broken.text", "string.replace", "string:broken", "new", {} }) }) });
    Require(!missing.success && missing.outcome == SoulMod::ResolutionOutcome::InvalidOperation, "missing typed string precondition must be rejected");
}

void Test_same_package_read_after_write_is_an_internal_pipeline() {
    SoulMod::ModOperation redirect = MakeOperation({ "chapter.redirect", "font.redirect", "font:slot", "chapter.virtual", {} });
    redirect.reads = { "font:slot", "font:chapter.virtual" };
    redirect.writes = { "font:slot" };
    const auto pipeline = Resolve({
        MakePackage("chapter", {
            MakeOperation({ "chapter.register", "font.register", "font:chapter.virtual", {}, {} }),
            redirect,
        }),
    });
    Require(pipeline.success, "same-package register-then-redirect pipeline must resolve");
    Require(pipeline.plan.size() == 2, "both pipeline operations must be planned");
    Require(pipeline.plan[0].operation.id == "chapter.register" && pipeline.plan[1].operation.id == "chapter.redirect",
        "pipeline must keep deterministic file order");

    const auto duplicate = Resolve({
        MakePackage("chapter", {
            MakeOperation({ "chapter.first", "font.redirect", "font:slot", "one", {} }),
            MakeOperation({ "chapter.second", "font.redirect", "font:slot", "two", {} }),
        }),
    });
    Require(!duplicate.success, "same-package duplicate write claims must stay fail-closed");
}

void Test_resolve_and_disabled_apply_have_no_side_effects() {
    TransactionFixture fixture;
    TransactionFixture::ResetManagers();
    const SoulMod::ResolutionReport resolved = Resolve({ fixture.Package() });
    Require(resolved.success && resolved.plan.size() == 6, "transaction fixture must resolve without applying it");
    Require(SoulMod::StringManager::Instance().GetReplacementCount() == 0, "resolve must not register strings");
    Require(SoulMod::FontManager::Instance().GetFontCount() == 0, "resolve must not register fonts");
    Require(SoulMod::HookManager::Instance().GetActiveHookCount() == 0, "resolve must not register hooks");
    Require(SoulMod::GameHookEngine::Instance().GetGlobalJsonLoadCount() == 0, "resolve must not register JSON epochs");
    Require(SoulMod::YYToolkitAdapter::Instance().GetFileRedirectCount() == 0, "resolve must not register file redirects");

    const SoulMod::ResolutionReport disabled = SoulMod::OperationsResolver::Instance().ApplyModPackages({});
    Require(disabled.success && disabled.plan.empty(), "disabled profile must apply as an empty plan");
    Require(SoulMod::StringManager::Instance().GetReplacementCount() == 0 &&
        SoulMod::FontManager::Instance().GetFontCount() == 0 &&
        SoulMod::HookManager::Instance().GetActiveHookCount() == 0 &&
        SoulMod::GameHookEngine::Instance().GetGlobalJsonLoadCount() == 0 &&
        SoulMod::YYToolkitAdapter::Instance().GetFileRedirectCount() == 0,
        "disabled profile must leave every operation manager untouched");
}

void Test_valid_apply_commits_every_side_effect_and_journals_lifecycle() {
    TransactionFixture fixture;
    TransactionFixture::ResetManagers();
    const fs::path logPath = fixture.Root() / "apply.log";
    SoulMod::Logger::Instance().Initialize(logPath.string());

    const SoulMod::ResolutionReport report = SoulMod::OperationsResolver::Instance().ApplyModPackages({ fixture.Package() });
    SoulMod::Logger::Instance().Shutdown();

    Require(report.success, "valid transaction fixture must commit");
    Require(report.stringsRegistered == 1 && report.fontsRegistered == 2, "successful report must count committed registrations");
    Require(SoulMod::StringManager::Instance().GetReplacementCount() == 1, "string operation must commit");
    Require(SoulMod::FontManager::Instance().GetFontCount() == 2, "virtual font and redirect must commit");
    Require(SoulMod::HookManager::Instance().GetActiveHookCount() == 1, "hook registration must commit");
    Require(SoulMod::GameHookEngine::Instance().GetGlobalJsonLoadCount() == 1, "JSON epoch must commit");
    Require(!SoulMod::GameHookEngine::Instance().IsPackageApplicable("transaction"),
        "conditional package must remain non-applicable until its JSON epoch applies");
    Require(SoulMod::YYToolkitAdapter::Instance().GetFileRedirectCount() == 1, "file redirect must commit");
    for (const char* phase : { "PREPARE", "ALLOCATE", "COMMIT" }) {
        Require(std::count_if(report.journal.begin(), report.journal.end(), [phase](const std::string& line) {
            return line.starts_with(phase);
        }) == 6, std::string("successful journal must contain one ") + phase + " record per operation");
    }
    std::ifstream log(logPath, std::ios::binary);
    const std::string logged(std::istreambuf_iterator<char>(log), {});
    Require(logged.find("PREPARE transaction/transaction.string") != std::string::npos &&
        logged.find("COMMIT transaction/transaction.file") != std::string::npos,
        "runtime log must contain deterministic operation lifecycle records");
}

void Test_failure_after_n_operations_restores_all_manager_state() {
    TransactionFixture fixture;
    TransactionFixture::ResetManagers();
    SoulMod::StringManager::Instance().RegisterStringReplacement("baseline", "original", "baseline");
    SoulMod::FontManager::Instance().RegisterFontRedirect("baseline", "original", "baseline");
    int callbackCalls = 0;
    SoulMod::HookManager::Instance().RegisterBeforeHook("baseline", "baseline", 1, [&callbackCalls](void*) { ++callbackCalls; });
    SoulMod::ModOperation baselineGlobal = MakeOperation({ "baseline.global", "global.json.load", "global:baseline", {}, {} });
    SoulMod::GameHookEngine::Instance().RegisterGlobalJsonLoad(baselineGlobal, fixture.Root().string());
    SoulMod::YYToolkitAdapter::Instance().RegisterFileRedirect("baseline.bin", fixture.Root() / "baseline.bin");

    const SoulMod::StringManager::State stringsBefore = SoulMod::StringManager::Instance().CaptureState();
    const SoulMod::FontManager::State fontsBefore = SoulMod::FontManager::Instance().CaptureState();
    const SoulMod::HookManager::State hooksBefore = SoulMod::HookManager::Instance().CaptureState();
    const SoulMod::GameHookEngine::GlobalJsonLoadState epochsBefore = SoulMod::GameHookEngine::Instance().CaptureGlobalJsonLoadState();
    const SoulMod::YYToolkitAdapter::FileRedirectState filesBefore = SoulMod::YYToolkitAdapter::Instance().CaptureFileRedirectState();
    SoulMod::OperationsResolver::Instance().SetCommitFailureAfterForTesting(6);

    const SoulMod::ResolutionReport report = SoulMod::OperationsResolver::Instance().ApplyModPackages({ fixture.Package() });

    Require(!report.success && report.outcome == SoulMod::ResolutionOutcome::ApplyFailed, "injected commit failure must fail the package");
    Require(SoulMod::StringManager::Instance().CaptureState().entries == stringsBefore.entries &&
        SoulMod::StringManager::Instance().GetReplacement("baseline") == std::optional<std::string>("original"),
        "rollback must restore prior string state");
    const SoulMod::FontManager::State fontsAfter = SoulMod::FontManager::Instance().CaptureState();
    Require(fontsAfter.fontRedirects == fontsBefore.fontRedirects &&
        fontsAfter.resolvedFontRedirects == fontsBefore.resolvedFontRedirects &&
        fontsAfter.virtualFonts == fontsBefore.virtualFonts &&
        fontsAfter.nextVirtualFontId == fontsBefore.nextVirtualFontId,
        "rollback must restore prior virtual-font and redirect state");
    const SoulMod::HookManager::State hooksAfter = SoulMod::HookManager::Instance().CaptureState();
    Require(hooksAfter.beforeHooks.size() == hooksBefore.beforeHooks.size() &&
        hooksAfter.afterHooks.size() == hooksBefore.afterHooks.size() &&
        hooksAfter.replaceHooks.size() == hooksBefore.replaceHooks.size() &&
        hooksAfter.beforeHooks[0].functionName == hooksBefore.beforeHooks[0].functionName &&
        hooksAfter.beforeHooks[0].modId == hooksBefore.beforeHooks[0].modId,
        "rollback must restore prior hook state");
    hooksAfter.beforeHooks[0].callback(nullptr);
    Require(callbackCalls == 1, "rollback must restore the prior callable hook callback");
    const SoulMod::GameHookEngine::GlobalJsonLoadState epochsAfter = SoulMod::GameHookEngine::Instance().CaptureGlobalJsonLoadState();
    Require(epochsAfter.size() == epochsBefore.size() &&
        epochsAfter[0].operation.id == epochsBefore[0].operation.id &&
        epochsAfter[0].packagePath == epochsBefore[0].packagePath &&
        epochsAfter[0].epochState == epochsBefore[0].epochState,
        "rollback must restore prior JSON epoch state");
    Require(SoulMod::YYToolkitAdapter::Instance().CaptureFileRedirectState().redirects == filesBefore.redirects &&
        SoulMod::YYToolkitAdapter::Instance().FindFileRedirect(L"folder/baseline.bin") == fixture.Root() / "baseline.bin",
        "rollback must restore prior file redirect state");
    Require(report.stringsRegistered == 0 && report.fontsRegistered == 0, "rolled-back report must not claim committed registrations");
    Require(std::count_if(report.journal.begin(), report.journal.end(), [](const std::string& line) {
        return line.starts_with("ROLLBACK");
    }) == 6, "failure journal must contain one reverse rollback record per prepared operation");
    Require(report.journal.back().find("transaction.string") != std::string::npos, "rollback order must be the reverse of operation order");
}

void Test_each_hook_class_rolls_back_to_original_callbacks() {
    TransactionFixture fixture;
    TransactionFixture::ResetManagers();
    int beforeCalls = 0;
    int afterCalls = 0;
    int replaceCalls = 0;
    SoulMod::HookManager::Instance().RegisterBeforeHook("baseline.before", "baseline", 1, [&beforeCalls](void*) { ++beforeCalls; });
    SoulMod::HookManager::Instance().RegisterAfterHook("baseline.after", "baseline", 1, [&afterCalls](void*) { ++afterCalls; });
    SoulMod::HookManager::Instance().RegisterReplaceHook("baseline.replace", "baseline", 1, [&replaceCalls](void*) { ++replaceCalls; });
    SoulMod::OperationsResolver::Instance().SetCommitFailureAfterForTesting(3);

    const SoulMod::ResolutionReport report = SoulMod::OperationsResolver::Instance().ApplyModPackages({ fixture.HookPackage() });
    const SoulMod::HookManager::State restored = SoulMod::HookManager::Instance().CaptureState();

    Require(!report.success && restored.beforeHooks.size() == 1 && restored.afterHooks.size() == 1 && restored.replaceHooks.size() == 1,
        "before, after, and replace hook registrations must all roll back");
    restored.beforeHooks[0].callback(nullptr);
    restored.afterHooks[0].callback(nullptr);
    restored.replaceHooks[0].callback(nullptr);
    Require(beforeCalls == 1 && afterCalls == 1 && replaceCalls == 1, "rollback must restore every original hook callback");
}

void Test_corrupted_mid_package_asset_aborts_before_commit_and_next_launch_is_clean() {
    TransactionFixture fixture;
    TransactionFixture::ResetManagers();
    SoulMod::LoadedModPackage package = fixture.Package();
    package.operations[4].assetSha256 = std::string(64, '0');

    const SoulMod::ResolutionReport corrupted = SoulMod::OperationsResolver::Instance().ApplyModPackages({ package });
    Require(!corrupted.success && corrupted.outcome == SoulMod::ResolutionOutcome::ApplyFailed, "corrupted mid-package asset must fail allocation");
    Require(std::none_of(corrupted.journal.begin(), corrupted.journal.end(), [](const std::string& line) {
        return line.starts_with("COMMIT");
    }), "allocation failure must occur before any commit");
    Require(std::none_of(corrupted.journal.begin(), corrupted.journal.end(), [](const std::string& line) {
        return line.starts_with("ROLLBACK");
    }), "pre-commit allocation failure must not claim rollback of untouched operations");
    Require(SoulMod::StringManager::Instance().GetReplacementCount() == 0 &&
        SoulMod::FontManager::Instance().GetFontCount() == 0 &&
        SoulMod::HookManager::Instance().GetActiveHookCount() == 0 &&
        SoulMod::GameHookEngine::Instance().GetGlobalJsonLoadCount() == 0 &&
        SoulMod::YYToolkitAdapter::Instance().GetFileRedirectCount() == 0,
        "corrupted package must leave no first-launch side effects");

    const SoulMod::ResolutionReport secondLaunch = SoulMod::OperationsResolver::Instance().ApplyModPackages({});
    Require(secondLaunch.success && secondLaunch.plan.empty(), "second launch without the corrupted package must remain clean");
}
}

int main() {
    Test_mergeable_strings_build_a_plan();
    Test_ordered_hooks_are_planned_in_package_order();
    Test_soft_properties_are_mergeable_when_keys_differ();
    Test_conflicting_preconditions_fail_closed();
    Test_exclusive_and_hard_replacements_fail_closed();
    Test_unsupported_and_duplicate_operations_are_rejected();
    Test_code_replace_rejection_is_typed_noop_and_success_rolls_back();
    Test_hook_replace_is_attempted_before_code_replace_for_same_code_target();
    Test_code_replace_falls_back_when_no_hook_covers_target();
    Test_missing_code_payload_is_typed_manual_review_without_partial_apply();
    Test_read_write_overlap_and_invalid_preconditions_are_rejected();
    Test_same_package_read_after_write_is_an_internal_pipeline();
    Test_resolve_and_disabled_apply_have_no_side_effects();
    Test_valid_apply_commits_every_side_effect_and_journals_lifecycle();
    Test_failure_after_n_operations_restores_all_manager_state();
    Test_each_hook_class_rolls_back_to_original_callbacks();
    Test_corrupted_mid_package_asset_aborts_before_commit_and_next_launch_is_clean();
    SoulMod::RuntimeHookExecutor::Instance().UninstallAll();
    SoulMod::RuntimeHookExecutor::Instance().Detach();
    SoulMod::CodeReplaceExecutor::Instance().UninstallAll();
    SoulMod::CodeReplaceExecutor::Instance().Detach();
    if (failures != 0) return 1;
    std::cout << "RESULT: PASS (Operations resolver plan contract)\n";
    return 0;
}
