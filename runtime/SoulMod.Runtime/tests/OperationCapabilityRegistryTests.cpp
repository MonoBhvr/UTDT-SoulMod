#include "SoulMod/OperationCapabilityRegistry.hpp"
#include "SoulMod/OperationsResolver.hpp"
#include "SoulMod/YYToolkitAdapter.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;

int failures = 0;
constexpr char AssetHash[] = "d59386e0ae435e292fbe0ebcdb954b75ed5fb3922091277cb19f798fc5d50718";

void Require(const bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

class AudioFixture final {
public:
    AudioFixture()
        : root_(fs::temp_directory_path() / ("soulmod-audio-capability-" +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) {
        fs::create_directories(root_ / "assets");
        std::ofstream output(root_ / "assets" / "replacement.ogg", std::ios::binary);
        output << "asset";
    }

    ~AudioFixture() {
        SoulMod::YYToolkitAdapter::Instance().ClearFileRedirects();
        std::error_code error;
        fs::remove_all(root_, error);
    }

    SoulMod::LoadedModPackage Package(std::string operationType = "audio.replace") const {
        SoulMod::ModOperation operation;
        operation.id = "audio.replace";
        operation.modId = "audio.fixture";
        operation.operationType = std::move(operationType);
        operation.target = { "audio", "music/intro.ogg" };
        operation.assetPath = "assets/replacement.ogg";
        operation.assetSha256 = AssetHash;
        operation.reads = { "audio:music/intro.ogg" };
        operation.writes = { "audio:music/intro.ogg" };

        SoulMod::LoadedModPackage package;
        package.manifest.id = "audio.fixture";
        package.manifest.packagePath = root_.string();
        package.operations = { std::move(operation) };
        return package;
    }

    fs::path AssetPath() const { return root_ / "assets" / "replacement.ogg"; }

private:
    fs::path root_;
};

void Test_registry_covers_every_schema_kind_exactly_once() {
    const std::vector<std::string> schemaKinds = {
        "string.replace", "string.add", "code.replace", "resource.redirect", "resource.replace", "resource.add",
        "sprite.replace", "sprite.frame.replace", "font.register", "font.redirect", "texture.replace", "audio.replace",
        "hook.before", "hook.after", "hook.replace", "call.argument.replace", "global.json.load",
    };
    const std::vector<std::string> deferredKinds = {
        "resource.replace", "resource.add", "texture.replace", "call.argument.replace",
    };

    const std::span<const SoulMod::OperationCapability> entries = SoulMod::OperationCapabilityRegistry::Entries();
    std::set<std::string> registeredKinds;
    for (const SoulMod::OperationCapability& entry : entries) {
        registeredKinds.emplace(entry.operationType);
        Require(SoulMod::OperationCapabilityRegistry::Find(entry.operationType) == &entry,
            "registry lookup must return the enumerated operation capability");
        const bool deferred = std::find(deferredKinds.begin(), deferredKinds.end(), entry.operationType) != deferredKinds.end();
        Require((entry.status == SoulMod::OperationCapabilityStatus::RequiresRuntimeSupport) == deferred,
            "registry capability status must deterministically distinguish executable and deferred kinds");
    }

    Require(entries.size() == schemaKinds.size(), "registry must enumerate all seventeen schema operation kinds exactly once");
    Require(registeredKinds.size() == schemaKinds.size(), "registry must not duplicate an operation kind");
    for (const std::string& kind : schemaKinds) {
        Require(registeredKinds.contains(kind), "registry must contain every schema operation kind");
    }
}

void Test_audio_replace_redirects_through_the_file_redirect_seam() {
    AudioFixture fixture;

    const SoulMod::ResolutionReport report = SoulMod::OperationsResolver::Instance().ApplyModPackages({ fixture.Package() });

    Require(report.success, "audio replacement with a verified fixture must apply");
    Require(SoulMod::YYToolkitAdapter::Instance().FindFileRedirect(L"runner/audio/music/intro.ogg") == fixture.AssetPath(),
        "audio replacement must be observable through the existing CreateFileW redirect lookup seam");
}

void Test_audio_replace_rolls_back_file_redirect_state() {
    AudioFixture fixture;
    SoulMod::YYToolkitAdapter::Instance().RegisterFileRedirect("baseline.ogg", fixture.AssetPath());
    SoulMod::OperationsResolver::Instance().SetCommitFailureAfterForTesting(1);

    const SoulMod::ResolutionReport report = SoulMod::OperationsResolver::Instance().ApplyModPackages({ fixture.Package() });

    Require(!report.success && report.outcome == SoulMod::ResolutionOutcome::ApplyFailed,
        "injected post-commit failure must fail audio replacement transaction");
    Require(SoulMod::YYToolkitAdapter::Instance().FindFileRedirect(L"runner/baseline.ogg") == fixture.AssetPath(),
        "audio rollback must restore the prior file redirect state");
    Require(SoulMod::YYToolkitAdapter::Instance().FindFileRedirect(L"runner/audio/music/intro.ogg").empty(),
        "audio rollback must remove the transaction redirect");
}

void Test_unsupported_kinds_are_rejected_with_a_typed_reason() {
    AudioFixture fixture;
    const std::vector<std::string> unsupportedKinds = {
        "resource.replace", "resource.add", "texture.replace", "call.argument.replace",
    };

    for (const std::string& kind : unsupportedKinds) {
        SoulMod::LoadedModPackage package = fixture.Package(kind);
        package.operations.front().id = "unsupported." + kind;
        package.operations.front().target.type = kind == "call.argument.replace" ? "code" : "texture";
        package.operations.front().reads = { package.operations.front().target.type + ":fixture" };
        package.operations.front().writes = package.operations.front().reads;

        const SoulMod::ResolutionReport report = SoulMod::OperationsResolver::ResolvePackages({ package });

        Require(!report.success && report.outcome == SoulMod::ResolutionOutcome::CapabilityUnavailable,
            "unsupported schema kind must fail closed with CapabilityUnavailable");
        Require(report.issues.size() == 1 && report.issues.front().reason == "requires-runtime-support",
            "unsupported schema kind must provide the stable typed deferred reason");
        Require(report.plan.empty(), "unsupported schema kind must never remain in an accepted execution plan");
    }
}

}

int main() {
    Test_registry_covers_every_schema_kind_exactly_once();
    Test_audio_replace_redirects_through_the_file_redirect_seam();
    Test_audio_replace_rolls_back_file_redirect_state();
    Test_unsupported_kinds_are_rejected_with_a_typed_reason();
    if (failures != 0) {
        std::cerr << "RESULT: FAIL (" << failures << " assertion(s) failed)\n";
        return 1;
    }
    std::cout << "RESULT: PASS (operation capability registry and audio redirect)\n";
    return 0;
}
