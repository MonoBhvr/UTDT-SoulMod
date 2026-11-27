#include "SoulMod/DependencyGraph.hpp"
#include "SoulMod/ModLoader.hpp"

#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int failures = 0;

void Require(const bool condition, const std::string& message) {
    if (!condition) { std::cerr << "FAIL: " << message << '\n'; ++failures; }
}

SoulMod::LoadedModPackage MakePackage(const std::string& id, const std::string& version = "1.0.0") {
    SoulMod::LoadedModPackage package;
    package.manifest.id = id;
    package.manifest.name = id;
    package.manifest.version = version;
    package.manifest.targetFile = "data.win";
    return package;
}

std::vector<std::string> Ids(const std::vector<SoulMod::LoadedModPackage>& packages) {
    std::vector<std::string> ids;
    for (const SoulMod::LoadedModPackage& package : packages) ids.push_back(package.manifest.id);
    return ids;
}

bool LoadFixture(const std::string& name, SoulMod::LoadedModPackage& package, SoulMod::PackageLoadIssue& issue) {
    return SoulMod::ModLoader::Instance().LoadSinglePackageFromDir(
        (fs::path(SOULMOD_LOAD_GRAPH_FIXTURES) / name).string(), package, issue);
}

bool LoadFixture(const std::string& name, SoulMod::LoadedModPackage& package) {
    SoulMod::PackageLoadIssue issue;
    return LoadFixture(name, package, issue);
}

void RequireIssue(const SoulMod::DependencyResolution& resolution, SoulMod::DependencyResolutionOutcome outcome,
    const std::string& packageId, const std::string& relatedPackageId, const std::string& field) {
    Require(!resolution.success && resolution.outcome == outcome, "failure must have expected outcome");
    Require(resolution.issues.size() == 1 && resolution.issues[0].packageId == packageId &&
        resolution.issues[0].relatedPackageId == relatedPackageId && resolution.issues[0].field == field,
        "failure must name offending package, related package, and field");
}

void RequireLoadIssue(const std::string& fixture, SoulMod::PackageLoadOutcome outcome,
    const std::string& packageId, const std::string& field) {
    SoulMod::LoadedModPackage package;
    SoulMod::PackageLoadIssue issue;
    Require(!LoadFixture(fixture, package, issue), fixture + " fixture must fail");
    Require(issue.outcome == outcome && issue.packageId == packageId && issue.field == field,
        fixture + " failure must name offending package and field");
}

void Test_malformed_manifests_are_rejected() {
    RequireLoadIssue("missing-version", SoulMod::PackageLoadOutcome::MissingManifestField,
        "fixture.missing-version", "version");
    RequireLoadIssue("invalid-version-constraint", SoulMod::PackageLoadOutcome::InvalidManifestField,
        "fixture.invalid-constraint", "dependencies");
    RequireLoadIssue("invalid-priority", SoulMod::PackageLoadOutcome::InvalidManifestField,
        "fixture.invalid-priority", "priority");
}

void Test_fixture_graph_failures_are_typed() {
    SoulMod::LoadedModPackage package;
    Require(LoadFixture("self-dependency", package), "self-dependency fixture must parse");
    RequireIssue(SoulMod::DependencyGraph::BuildPlan({ package }), SoulMod::DependencyResolutionOutcome::SelfEdge,
        "fixture.self-dependency", "fixture.self-dependency", "dependencies");
    Require(LoadFixture("self-order", package), "self-order fixture must parse");
    RequireIssue(SoulMod::DependencyGraph::BuildPlan({ package }), SoulMod::DependencyResolutionOutcome::SelfEdge,
        "fixture.self-order", "fixture.self-order", "loadAfter");
    Require(LoadFixture("missing-dependency", package), "missing-dependency fixture must parse");
    RequireIssue(SoulMod::DependencyGraph::BuildPlan({ package }), SoulMod::DependencyResolutionOutcome::MissingDependency,
        "fixture.missing-dependency", "fixture.absent", "dependencies");

    SoulMod::LoadedModPackage contradictory;
    Require(LoadFixture("contradictory-order", contradictory), "contradictory fixture must parse");
    std::vector<SoulMod::LoadedModPackage> packages = { contradictory, MakePackage("fixture.peer") };
    const std::vector<std::string> before = Ids(packages);
    std::string sortError;
    Require(!SoulMod::DependencyGraph::SortModPackages(packages, sortError), "contradictory fixture must fail sorting");
    Require(Ids(packages) == before, "failed sorting must not reorder or drop packages");
    RequireIssue(SoulMod::DependencyGraph::BuildPlan(packages), SoulMod::DependencyResolutionOutcome::ContradictoryOrder,
        "fixture.contradictory-order", "fixture.peer", "loadBefore/loadAfter");

    SoulMod::LoadedModPackage duplicateA;
    SoulMod::LoadedModPackage duplicateB;
    Require(LoadFixture("duplicate-id-a", duplicateA) && LoadFixture("duplicate-id-b", duplicateB),
        "duplicate fixtures must parse");
    RequireIssue(SoulMod::DependencyGraph::BuildPlan({ duplicateA, duplicateB }),
        SoulMod::DependencyResolutionOutcome::DuplicatePackageId, "fixture.duplicate", "fixture.duplicate", "id");
}

void Test_deterministic_mixed_graph() {
    SoulMod::LoadedModPackage core = MakePackage("core");
    SoulMod::LoadedModPackage addon = MakePackage("addon");
    addon.manifest.dependencies.push_back("core");
    SoulMod::LoadedModPackage bridge = MakePackage("bridge");
    bridge.manifest.loadAfter.push_back("core");
    bridge.manifest.loadBefore.push_back("addon");
    const std::vector<SoulMod::LoadedModPackage> input = { addon, bridge, core };
    const SoulMod::DependencyResolution first = SoulMod::DependencyGraph::BuildPlan(input);
    const SoulMod::DependencyResolution second = SoulMod::DependencyGraph::BuildPlan(input);
    Require(first.success && second.success, "valid mixed graph must resolve twice");
    Require(Ids(first.packages) == std::vector<std::string>{ "core", "bridge", "addon" }, "mixed graph must preserve all packages");
    Require(Ids(first.packages) == Ids(second.packages), "mixed graph must sort identically across runs");
}

void Test_lexical_tie_break() {
    const SoulMod::DependencyResolution resolution = SoulMod::DependencyGraph::BuildPlan(
        { MakePackage("zeta"), MakePackage("middle"), MakePackage("alpha") });
    Require(resolution.success && Ids(resolution.packages) == std::vector<std::string>{ "alpha", "middle", "zeta" },
        "ready packages must use lexical package-id tie-break");
}

void Test_cycle_failure_names_a_package_and_field() {
    SoulMod::LoadedModPackage alpha = MakePackage("alpha");
    SoulMod::LoadedModPackage beta = MakePackage("beta");
    alpha.manifest.dependencies.push_back("beta");
    beta.manifest.dependencies.push_back("alpha");
    const SoulMod::DependencyResolution resolution = SoulMod::DependencyGraph::BuildPlan({ beta, alpha });
    Require(!resolution.success && resolution.outcome == SoulMod::DependencyResolutionOutcome::Cycle,
        "multi-package cycle must fail with typed cycle outcome");
    Require(resolution.issues.size() == 1 && resolution.issues[0].packageId == "alpha" &&
        resolution.issues[0].field == "loadOrder", "cycle failure must deterministically name a package and field");
}

}

int main() {
    Test_malformed_manifests_are_rejected();
    Test_fixture_graph_failures_are_typed();
    Test_deterministic_mixed_graph();
    Test_lexical_tie_break();
    Test_cycle_failure_names_a_package_and_field();
    if (failures != 0) return 1;
    std::cout << "RESULT: PASS (load graph input completeness)\n";
    return 0;
}
