#include "SoulMod/GlobalJsonEpoch.hpp"
#include "SoulMod/OperationsResolver.hpp"
#include "SoulMod/StringManager.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {
namespace fs = std::filesystem;

int failures = 0;

void Require(const bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

SoulMod::ModOperation MakeStringOperation(
    std::string id,
    std::string type,
    std::string key,
    std::string value,
    std::optional<std::string> expected = std::nullopt) {
    SoulMod::ModOperation operation;
    operation.id = std::move(id);
    operation.operationType = std::move(type);
    operation.target = { "string", std::move(key) };
    operation.value = std::move(value);
    operation.reads = { "string:" + operation.target.name };
    operation.writes = operation.reads;
    if (expected) operation.precondition = SoulMod::OperationPrecondition{ std::move(expected), std::nullopt };
    return operation;
}

SoulMod::ModOperation MakeGlobalOperation(std::string id, std::string target, std::string assetPath) {
    SoulMod::ModOperation operation;
    operation.id = std::move(id);
    operation.operationType = "global.json.load";
    operation.target = { "global", std::move(target) };
    operation.assetPath = std::move(assetPath);
    operation.reads = { "asset:" + operation.assetPath };
    operation.writes = { "global:" + operation.target.name };
    return operation;
}

SoulMod::LoadedModPackage MakePackage(
    std::string id,
    std::vector<SoulMod::ModOperation> operations,
    std::string packagePath = {}) {
    SoulMod::LoadedModPackage package;
    package.manifest.id = std::move(id);
    package.manifest.packagePath = std::move(packagePath);
    for (SoulMod::ModOperation& operation : operations) operation.modId = package.manifest.id;
    package.operations = std::move(operations);
    return package;
}

class JsonFixture final {
public:
    JsonFixture()
        : root_(fs::temp_directory_path() / ("soulmod-string-manager-" +
              std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) {
        fs::create_directories(root_);
    }

    ~JsonFixture() {
        std::error_code error;
        fs::remove_all(root_, error);
    }

    void Write(const std::string& name, const std::string& json) const {
        std::ofstream output(root_ / name, std::ios::binary);
        output << json;
    }

    const fs::path& Root() const { return root_; }

private:
    fs::path root_;
};

class EpochHost final : public SoulMod::JsonGlobalHost {
public:
    SoulMod::JsonReadiness readiness = SoulMod::JsonReadiness::NotReady;
    std::string json = R"({"epoch.first":"first","epoch.second":"second"})";
    std::map<std::string, std::string> values;
    std::map<std::string, std::string> snapshots;

    SoulMod::JsonReadiness IsReady(std::string_view, std::string&) override { return readiness; }
    bool ReadVerifiedJson(std::string& output, std::string&) override { output = json; return true; }
    bool DecodeJson(std::string_view, std::string&) override { return true; }
    bool Snapshot(std::string_view name, std::string&) override {
        snapshots[std::string(name)] = values[std::string(name)];
        return true;
    }
    bool WriteDecoded(std::string_view name, std::string&) override {
        values[std::string(name)] = "decoded";
        return true;
    }
    bool Restore(std::string_view name, std::string&) override {
        values[std::string(name)] = snapshots[std::string(name)];
        return true;
    }
    void ClearTransaction() override { snapshots.clear(); }
};

void Test_operations_populate_one_table_in_resolved_order() {
    SoulMod::StringManager::Instance().Clear();
    const SoulMod::ResolutionReport report = SoulMod::OperationsResolver::Instance().ApplyModPackages({
        MakePackage("beta", { MakeStringOperation("beta.add", "string.add", "beta", "B") }),
        MakePackage("alpha", {
            MakeStringOperation("alpha.replace", "string.replace", "alpha", "A", "old-A"),
            MakeStringOperation("alpha.add", "string.add", "alpha.second", "A2"),
        }),
    });

    Require(report.success && report.plan.size() == 3, "three string operations must apply");
    Require(report.plan[0].operation.id == "alpha.replace" &&
        report.plan[1].operation.id == "alpha.add" &&
        report.plan[2].operation.id == "beta.add",
        "resolved lexical package order and in-package operation order must be retained");
    Require(SoulMod::StringManager::Instance().GetReplacement("alpha") == std::optional<std::string>("A") &&
        SoulMod::StringManager::Instance().GetReplacement("alpha.second") == std::optional<std::string>("A2") &&
        SoulMod::StringManager::Instance().GetReplacement("beta") == std::optional<std::string>("B"),
        "string.replace and string.add must feed the shared lookup table");
    std::cout << "PROBE happy key=alpha value=" << *SoulMod::StringManager::Instance().GetReplacement("alpha")
              << " plan=alpha.replace,alpha.add,beta.add\n";
}

void Test_duplicate_package_key_is_a_typed_resolve_conflict() {
    JsonFixture fixture;
    fixture.Write("alpha.json", R"({"shared":"first"})");
    fixture.Write("beta.json", R"({"shared":"second"})");
    const SoulMod::ResolutionReport report = SoulMod::OperationsResolver::ResolvePackages({
        MakePackage("beta", { MakeGlobalOperation("beta.json", "beta_map", "beta.json") }, fixture.Root().string()),
        MakePackage("alpha", { MakeGlobalOperation("alpha.json", "alpha_map", "alpha.json") }, fixture.Root().string()),
    });

    Require(!report.success && report.outcome == SoulMod::ResolutionOutcome::Conflict,
        "duplicate JSON keys across packages must fail resolution");
    Require(report.issues.size() == 1 &&
        report.issues[0].classification == SoulMod::ResolutionClass::DuplicateStringKey &&
        report.issues[0].packageId == "beta" && report.issues[0].otherPackageId == "alpha" &&
        report.issues[0].targetKey == "string:shared",
        "typed duplicate-key conflict must identify the key and both mod IDs");
    std::cout << "PROBE conflict key=shared existing=" << report.issues[0].otherPackageId
              << " incoming=" << report.issues[0].packageId << " outcome=Conflict\n";
}

void Test_identical_package_writes_are_still_conflicts() {
    const SoulMod::ResolutionReport report = SoulMod::OperationsResolver::ResolvePackages({
        MakePackage("beta", { MakeStringOperation("beta.add", "string.add", "shared", "same") }),
        MakePackage("alpha", { MakeStringOperation("alpha.add", "string.add", "shared", "same") }),
    });

    Require(!report.success && report.outcome == SoulMod::ResolutionOutcome::Conflict &&
        report.issues.size() == 1 &&
        report.issues[0].classification == SoulMod::ResolutionClass::DuplicateStringKey &&
        report.issues[0].packageId == "beta" &&
        report.issues[0].otherPackageId == "alpha",
        "duplicate package ownership must conflict even when values match");
}

void Test_manager_rejects_duplicate_without_overwriting() {
    SoulMod::StringManager::Instance().Clear();
    Require(!SoulMod::StringManager::Instance().RegisterStringReplacement("shared", "first", "alpha"),
        "first registration must succeed");
    const std::optional<SoulMod::StringConflict> conflict =
        SoulMod::StringManager::Instance().RegisterStringReplacement("shared", "second", "beta");
    Require(conflict && conflict->key == "shared" &&
        conflict->existingModId == "alpha" && conflict->incomingModId == "beta",
        "manager conflict must expose the key and both mod IDs");
    Require(SoulMod::StringManager::Instance().GetReplacement("shared") == std::optional<std::string>("first"),
        "duplicate registration must preserve the first value");
}

void Test_duplicate_keys_inside_one_package_are_rejected() {
    JsonFixture fixture;
    fixture.Write("package.json", R"({"shared":"json"})");
    const SoulMod::ResolutionReport report = SoulMod::OperationsResolver::ResolvePackages({
        MakePackage("single", {
            MakeStringOperation("single.add", "string.add", "shared", "operation"),
            MakeGlobalOperation("single.json", "lang_map", "package.json"),
        }, fixture.Root().string()),
    });

    Require(!report.success && report.issues.size() == 1 &&
        report.issues[0].classification == SoulMod::ResolutionClass::DuplicateStringKey &&
        report.issues[0].packageId == "single" && report.issues[0].otherPackageId == "single",
        "duplicate writes from operation and JSON in one package must fail before apply");
}

void Test_epoch_entries_publish_only_after_applied() {
    SoulMod::StringManager::Instance().Clear();
    EpochHost host;
    host.values["lang_map"] = "before";
    SoulMod::JsonEpoch epoch;
    const SoulMod::JsonGlobalLoad load { "lang_map", {}, {}, {}, "epoch.mod" };
    std::string error;

    Require(epoch.Apply(load, host, error) == SoulMod::JsonApplyResult::NotReady,
        "not-ready epoch must remain pending");
    Require(!SoulMod::StringManager::Instance().GetReplacement("epoch.first"),
        "pending epoch entries must not be visible");
    host.readiness = SoulMod::JsonReadiness::Ready;
    Require(epoch.Apply(load, host, error) == SoulMod::JsonApplyResult::Applied,
        "ready epoch must apply");
    Require(epoch.State() == SoulMod::JsonEpochState::Applied &&
        SoulMod::StringManager::Instance().GetReplacement("epoch.first") == std::optional<std::string>("first") &&
        SoulMod::StringManager::Instance().GetReplacement("epoch.second") == std::optional<std::string>("second"),
        "epoch entries must become visible at the Applied transition");
}

void Test_epoch_conflict_rolls_back_global_and_table() {
    SoulMod::StringManager::Instance().Clear();
    SoulMod::StringManager::Instance().RegisterStringReplacement("shared", "first", "alpha");
    EpochHost host;
    host.readiness = SoulMod::JsonReadiness::Ready;
    host.json = R"({"shared":"second","new":"value"})";
    host.values["lang_map"] = "before";
    SoulMod::JsonEpoch epoch;
    const SoulMod::JsonGlobalLoad load { "lang_map", {}, {}, {}, "beta" };
    std::string error;

    Require(epoch.Apply(load, host, error) == SoulMod::JsonApplyResult::Failed,
        "epoch table conflict must fail the epoch");
    Require(epoch.State() == SoulMod::JsonEpochState::Failed && host.values["lang_map"] == "before",
        "failed table publication must restore the global snapshot");
    Require(SoulMod::StringManager::Instance().GetReplacement("shared") == std::optional<std::string>("first") &&
        !SoulMod::StringManager::Instance().GetReplacement("new"),
        "failed epoch publication must leave the shared table unchanged");
    Require(error.find("alpha") != std::string::npos && error.find("beta") != std::string::npos,
        "epoch conflict error must name both mod IDs");
}

void Test_deactivated_epoch_unpublishes_owned_entries() {
    SoulMod::StringManager::Instance().Clear();
    EpochHost host;
    host.readiness = SoulMod::JsonReadiness::Ready;
    host.values["lang_map"] = "before";
    SoulMod::JsonEpoch epoch;
    const SoulMod::JsonGlobalLoad load { "lang_map", {}, {}, {}, "epoch.mod" };
    std::string error;

    Require(epoch.Apply(load, host, error) == SoulMod::JsonApplyResult::Applied &&
        SoulMod::StringManager::Instance().GetReplacement("epoch.first").has_value(),
        "applied epoch must publish its entries");
    Require(epoch.Deactivate(), "applied epoch must deactivate");
    Require(epoch.State() == SoulMod::JsonEpochState::Inactive &&
        !SoulMod::StringManager::Instance().GetReplacement("epoch.first") &&
        !SoulMod::StringManager::Instance().GetReplacement("epoch.second"),
        "inactive epoch must not leave owned entries visible");
}

}

int main() {
    Test_operations_populate_one_table_in_resolved_order();
    Test_duplicate_package_key_is_a_typed_resolve_conflict();
    Test_identical_package_writes_are_still_conflicts();
    Test_manager_rejects_duplicate_without_overwriting();
    Test_duplicate_keys_inside_one_package_are_rejected();
    Test_epoch_entries_publish_only_after_applied();
    Test_epoch_conflict_rolls_back_global_and_table();
    Test_deactivated_epoch_unpublishes_owned_entries();
    SoulMod::StringManager::Instance().Clear();
    if (failures != 0) return 1;
    std::cout << "RESULT: PASS (StringManager single-source contract)\n";
    return 0;
}
