#include "SoulMod/CodeReplaceExecutor.hpp"

#include <iostream>
#include <map>
#include <string>
#include <vector>

namespace {

int failures = 0;

void Require(const bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

struct Entry {
    SoulMod::RuntimeCodeFingerprint fingerprint;
    void* routine;
};

class Host final : public SoulMod::CodeReplaceHost {
public:
    std::map<std::string, std::vector<Entry>> entries;
    std::map<std::string, void*> replacements;
    std::map<std::string, void*> installed;
    bool mutationSupported = true;
    bool returnOriginal = true;

    std::vector<SoulMod::RuntimeCodeCandidate> ResolveCode(std::string_view name) override {
        std::vector<SoulMod::RuntimeCodeCandidate> candidates;
        for (const Entry& entry : entries[std::string(name)]) {
            candidates.push_back({ entry.fingerprint, entry.routine });
        }
        return candidates;
    }

    bool ResolveReplacement(
        std::string_view bytecodeSha256,
        const int instructionCount,
        void*& routine) override {
        const auto found = replacements.find(std::string(bytecodeSha256) + ":" + std::to_string(instructionCount));
        if (found == replacements.end()) return false;
        routine = found->second;
        return true;
    }

    bool InstallCodeReplacement(const SoulMod::RuntimeCodeBinding& binding, void*& original) override {
        if (!mutationSupported) return false;
        original = returnOriginal ? reinterpret_cast<void*>(1) : nullptr;
        installed[binding.identifier] = binding.replacement;
        return true;
    }

    bool RemoveCodeReplacement(std::string_view identifier) override {
        installed.erase(std::string(identifier));
        return true;
    }
};

constexpr char BaseBytecode[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr char BaseGraph[] = "55fb2ee8a3391f18b089ce819151ea4adc49bac88c6abfc3115ac26b2a9e0888";
constexpr char PatchedBytecode[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

SoulMod::CodeReplaceRequest Request() {
    return { "gml_Script_demo", BaseGraph, PatchedBytecode, 3 };
}

void Reset(Host& host) {
    SoulMod::CodeReplaceExecutor::Instance().UninstallAll();
    SoulMod::CodeReplaceExecutor::Instance().Detach();
    host.entries.clear();
    host.replacements.clear();
    host.installed.clear();
    host.mutationSupported = true;
    host.returnOriginal = true;
    SoulMod::CodeReplaceExecutor::Instance().Attach(host);
}

void Test_missing_host_is_manual_review() {
    Host host;
    Reset(host);
    SoulMod::CodeReplaceExecutor::Instance().UninstallAll();
    SoulMod::CodeReplaceExecutor::Instance().Detach();

    const SoulMod::CodeReplaceResult result = SoulMod::CodeReplaceExecutor::Instance().Apply(Request());

    Require(result.outcome == SoulMod::CodeReplaceOutcome::ManualReviewRequired,
        "missing host is a typed manual-review result");
    Require(result.reason == "YYToolkit code replacement host is unavailable",
        "missing host reports the exact unavailable-host reason");
}

void Test_malformed_shape_is_manual_review() {
    Host host;
    Reset(host);
    host.entries["gml_Script_demo"] = { { { "gml_Script_demo", BaseBytecode, 2 }, reinterpret_cast<void*>(2) } };
    host.replacements[std::string(PatchedBytecode) + ":3"] = reinterpret_cast<void*>(3);

    SoulMod::CodeReplaceRequest emptyName = Request();
    emptyName.targetName.clear();
    const SoulMod::CodeReplaceResult emptyNameResult = SoulMod::CodeReplaceExecutor::Instance().Apply(emptyName);
    Require(emptyNameResult.outcome == SoulMod::CodeReplaceOutcome::ManualReviewRequired &&
        emptyNameResult.reason == "code.replace shape is not a Task 15 fingerprint candidate",
        "empty target name reports the exact malformed-shape reason");

    SoulMod::CodeReplaceRequest badGraph = Request();
    badGraph.expectedGraphSha256 = "not-a-sha256";
    const SoulMod::CodeReplaceResult badGraphResult = SoulMod::CodeReplaceExecutor::Instance().Apply(badGraph);
    Require(badGraphResult.outcome == SoulMod::CodeReplaceOutcome::ManualReviewRequired &&
        badGraphResult.reason == "code.replace shape is not a Task 15 fingerprint candidate",
        "malformed graph sha reports the exact malformed-shape reason");

    SoulMod::CodeReplaceRequest badPayload = Request();
    badPayload.replacementBytecodeSha256 = "short";
    const SoulMod::CodeReplaceResult badPayloadResult = SoulMod::CodeReplaceExecutor::Instance().Apply(badPayload);
    Require(badPayloadResult.outcome == SoulMod::CodeReplaceOutcome::ManualReviewRequired &&
        badPayloadResult.reason == "code.replace shape is not a Task 15 fingerprint candidate",
        "malformed replacement sha reports the exact malformed-shape reason");

    SoulMod::CodeReplaceRequest negativeCount = Request();
    negativeCount.replacementInstructionCount = -1;
    const SoulMod::CodeReplaceResult negativeResult = SoulMod::CodeReplaceExecutor::Instance().Apply(negativeCount);
    Require(negativeResult.outcome == SoulMod::CodeReplaceOutcome::ManualReviewRequired &&
        negativeResult.reason == "code.replace shape is not a Task 15 fingerprint candidate",
        "negative instruction count reports the exact malformed-shape reason");
    Require(host.installed.empty(), "malformed shapes install nothing");
}

void Test_zero_candidates_is_manual_review() {
    Host host;
    Reset(host);

    const SoulMod::CodeReplaceResult result = SoulMod::CodeReplaceExecutor::Instance().Apply(Request());

    Require(result.outcome == SoulMod::CodeReplaceOutcome::ManualReviewRequired,
        "zero named candidates is a typed manual-review result");
    Require(result.reason == "named code target or canonical fingerprint is unavailable: gml_Script_demo",
        "zero candidates report the exact unavailable-target reason");
    Require(host.installed.empty(), "zero candidates install nothing");
}

void Test_multiple_candidates_report_exact_reason() {
    Host host;
    Reset(host);
    host.entries["gml_Script_demo"] = {
        { { "gml_Script_demo", BaseBytecode, 2 }, reinterpret_cast<void*>(2) },
        { { "gml_Script_demo", BaseBytecode, 2 }, reinterpret_cast<void*>(4) },
    };
    host.replacements[std::string(PatchedBytecode) + ":3"] = reinterpret_cast<void*>(3);

    const SoulMod::CodeReplaceResult result = SoulMod::CodeReplaceExecutor::Instance().Apply(Request());

    Require(result.outcome == SoulMod::CodeReplaceOutcome::ManualReviewRequired,
        "multiple named candidates is a typed manual-review result");
    Require(result.reason == "named code target is ambiguous: gml_Script_demo",
        "multiple candidates report the exact ambiguity reason");
    Require(host.installed.empty(), "ambiguous target installs nothing");
}

void Test_fingerprint_mismatch_reports_exact_reason() {
    Host host;
    Reset(host);
    host.entries["gml_Script_demo"] = { { { "gml_Script_demo", PatchedBytecode, 2 }, reinterpret_cast<void*>(2) } };
    host.replacements[std::string(PatchedBytecode) + ":3"] = reinterpret_cast<void*>(3);

    const SoulMod::CodeReplaceResult result = SoulMod::CodeReplaceExecutor::Instance().Apply(Request());

    Require(result.outcome == SoulMod::CodeReplaceOutcome::ManualReviewRequired,
        "fingerprint mismatch is a typed manual-review result");
    Require(result.reason == "runtime code fingerprint mismatch for target: gml_Script_demo",
        "fingerprint mismatch reports the exact mismatch reason");
    Require(host.installed.empty(), "fingerprint mismatch installs nothing");
}

void Test_missing_payload_reports_exact_reason() {
    Host host;
    Reset(host);
    host.entries["gml_Script_demo"] = { { { "gml_Script_demo", BaseBytecode, 2 }, reinterpret_cast<void*>(2) } };

    const SoulMod::CodeReplaceResult result = SoulMod::CodeReplaceExecutor::Instance().Apply(Request());

    Require(result.outcome == SoulMod::CodeReplaceOutcome::ManualReviewRequired,
        "missing replacement payload is a typed manual-review result");
    Require(result.reason == std::string("replacement payload is unavailable for fingerprint: ") + PatchedBytecode,
        "missing payload reports the exact fingerprint reason");
    Require(host.installed.empty(), "missing payload installs nothing");
}

void Test_install_failure_reports_exact_reason() {
    Host host;
    Reset(host);
    host.entries["gml_Script_demo"] = { { { "gml_Script_demo", BaseBytecode, 2 }, reinterpret_cast<void*>(2) } };
    host.replacements[std::string(PatchedBytecode) + ":3"] = reinterpret_cast<void*>(3);
    host.mutationSupported = false;

    const SoulMod::CodeReplaceResult result = SoulMod::CodeReplaceExecutor::Instance().Apply(Request());

    Require(result.outcome == SoulMod::CodeReplaceOutcome::ManualReviewRequired,
        "install failure is a typed manual-review result");
    Require(result.reason == "YYToolkit VM does not permit named code mutation for target: gml_Script_demo",
        "install failure reports the exact VM-guard reason");
    Require(host.installed.empty(), "install failure installs nothing");
}

class FailClosedHost final : public SoulMod::CodeReplaceHost {
public:
    std::vector<SoulMod::RuntimeCodeCandidate> ResolveCode(std::string_view) override { return {}; }
    bool ResolveReplacement(std::string_view, int, void*& routine) override { routine = nullptr; return false; }
    bool InstallCodeReplacement(const SoulMod::RuntimeCodeBinding&, void*& original) override { original = nullptr; return false; }
    bool RemoveCodeReplacement(std::string_view) override { return true; }
};

void Test_fail_closed_host_never_mutates() {
    FailClosedHost host;
    SoulMod::CodeReplaceExecutor::Instance().UninstallAll();
    SoulMod::CodeReplaceExecutor::Instance().Detach();
    SoulMod::CodeReplaceExecutor::Instance().Attach(host);

    const SoulMod::CodeReplaceResult result = SoulMod::CodeReplaceExecutor::Instance().Apply(Request());

    Require(result.outcome == SoulMod::CodeReplaceOutcome::ManualReviewRequired,
        "empty ResolveCode plus false ResolveReplacement fail closed");
    Require(!result.reason.empty(), "fail-closed host reports a reason");
    Require(SoulMod::CodeReplaceExecutor::Instance().ActiveReplacementCount() == 0,
        "fail-closed host leaves no active replacement");
    SoulMod::CodeReplaceExecutor::Instance().UninstallAll();
    SoulMod::CodeReplaceExecutor::Instance().Detach();
}

void Test_duplicate_active_identifier_is_rejected() {
    Host host;
    Reset(host);
    host.entries["gml_Script_demo"] = { { { "gml_Script_demo", BaseBytecode, 2 }, reinterpret_cast<void*>(2) } };
    host.replacements[std::string(PatchedBytecode) + ":3"] = reinterpret_cast<void*>(3);

    const SoulMod::CodeReplaceResult first = SoulMod::CodeReplaceExecutor::Instance().Apply(Request());
    Require(first.success(), "first whole-function replacement applies");

    const SoulMod::CodeReplaceResult second = SoulMod::CodeReplaceExecutor::Instance().Apply(Request());
    Require(second.outcome == SoulMod::CodeReplaceOutcome::ManualReviewRequired,
        "duplicate active identifier is a typed manual-review result");
    Require(second.reason == "named code target already has an active replacement: gml_Script_demo",
        "duplicate reports the exact active-replacement reason");
    Require(host.installed.size() == 1 && SoulMod::CodeReplaceExecutor::Instance().ActiveReplacementCount() == 1,
        "duplicate keeps exactly one reversible detour");
    SoulMod::CodeReplaceExecutor::Instance().UninstallAll();
}

void Test_incomplete_hook_install_is_removed() {
    Host host;
    Reset(host);
    host.entries["gml_Script_demo"] = { { { "gml_Script_demo", BaseBytecode, 2 }, reinterpret_cast<void*>(2) } };
    host.replacements[std::string(PatchedBytecode) + ":3"] = reinterpret_cast<void*>(3);
    host.returnOriginal = false;

    const SoulMod::CodeReplaceResult result = SoulMod::CodeReplaceExecutor::Instance().Apply(Request());

    Require(result.outcome == SoulMod::CodeReplaceOutcome::ManualReviewRequired,
        "hook installation without an original path is manual review");
    Require(host.installed.empty(), "incomplete hook installation is removed before returning");
}

void Test_matching_fingerprint_installs_named_replacement() {
    Host host;
    Reset(host);
    host.entries["gml_Script_demo"] = { { { "gml_Script_demo", BaseBytecode, 2 }, reinterpret_cast<void*>(2) } };
    host.replacements[std::string(PatchedBytecode) + ":3"] = reinterpret_cast<void*>(3);

    const SoulMod::CodeReplaceResult result = SoulMod::CodeReplaceExecutor::Instance().Apply(Request());

    Require(result.outcome == SoulMod::CodeReplaceOutcome::Applied, "matching named fingerprint applies");
    Require(host.installed.size() == 1 && SoulMod::CodeReplaceExecutor::Instance().ActiveReplacementCount() == 1,
        "matching replacement installs exactly one reversible detour");
    SoulMod::CodeReplaceExecutor::Instance().UninstallAll();
}

void Test_mismatch_and_ambiguity_preserve_original_path() {
    Host host;
    Reset(host);
    host.entries["gml_Script_demo"] = { { { "gml_Script_demo", PatchedBytecode, 2 }, reinterpret_cast<void*>(2) } };

    const SoulMod::CodeReplaceResult mismatch = SoulMod::CodeReplaceExecutor::Instance().Apply(Request());

    Require(mismatch.outcome == SoulMod::CodeReplaceOutcome::ManualReviewRequired && !mismatch.reason.empty(),
        "fingerprint mismatch is a typed manual-review result");
    Require(host.installed.empty(), "fingerprint mismatch leaves original code path installed");

    host.entries["gml_Script_demo"].push_back({ { "gml_Script_demo", BaseBytecode, 2 }, reinterpret_cast<void*>(4) });
    const SoulMod::CodeReplaceResult ambiguous = SoulMod::CodeReplaceExecutor::Instance().Apply(Request());
    Require(ambiguous.outcome == SoulMod::CodeReplaceOutcome::ManualReviewRequired,
        "multiple named candidates are a typed manual-review result");
    Require(host.installed.empty(), "ambiguous target leaves original code path installed");
}

void Test_unsupported_mutation_preserves_original_path() {
    Host host;
    Reset(host);
    host.entries["gml_Script_demo"] = { { { "gml_Script_demo", BaseBytecode, 2 }, reinterpret_cast<void*>(2) } };
    host.replacements[std::string(PatchedBytecode) + ":3"] = reinterpret_cast<void*>(3);
    host.mutationSupported = false;

    const SoulMod::CodeReplaceResult result = SoulMod::CodeReplaceExecutor::Instance().Apply(Request());

    Require(result.outcome == SoulMod::CodeReplaceOutcome::ManualReviewRequired,
        "unsupported VM mutation is a typed manual-review result");
    Require(host.installed.empty(), "unsupported VM mutation leaves original code path installed");
}

void Test_missing_replacement_payload_preserves_original_path() {
    Host host;
    Reset(host);
    host.entries["gml_Script_demo"] = { { { "gml_Script_demo", BaseBytecode, 2 }, reinterpret_cast<void*>(2) } };

    const SoulMod::CodeReplaceResult result = SoulMod::CodeReplaceExecutor::Instance().Apply(Request());

    Require(result.outcome == SoulMod::CodeReplaceOutcome::ManualReviewRequired,
        "missing Task 15 replacement payload is a typed manual-review result");
    Require(host.installed.empty(), "missing replacement payload leaves original code path installed");
}

void Test_rollback_restores_original_path() {
    Host host;
    Reset(host);
    host.entries["gml_Script_demo"] = { { { "gml_Script_demo", BaseBytecode, 2 }, reinterpret_cast<void*>(2) } };
    host.replacements[std::string(PatchedBytecode) + ":3"] = reinterpret_cast<void*>(3);
    const SoulMod::CodeReplaceExecutor::State original = SoulMod::CodeReplaceExecutor::Instance().CaptureState();
    Require(SoulMod::CodeReplaceExecutor::Instance().Apply(Request()).success(), "replacement applies before rollback");
    std::string error;

    Require(SoulMod::CodeReplaceExecutor::Instance().RestoreState(original, error), "rollback state restores cleanly");
    Require(host.installed.empty() && SoulMod::CodeReplaceExecutor::Instance().ActiveReplacementCount() == 0,
        "rollback removes replacement and restores original path");
}

}

int main() {
    Test_missing_host_is_manual_review();
    Test_malformed_shape_is_manual_review();
    Test_zero_candidates_is_manual_review();
    Test_multiple_candidates_report_exact_reason();
    Test_fingerprint_mismatch_reports_exact_reason();
    Test_missing_payload_reports_exact_reason();
    Test_install_failure_reports_exact_reason();
    Test_fail_closed_host_never_mutates();
    Test_duplicate_active_identifier_is_rejected();
    Test_matching_fingerprint_installs_named_replacement();
    Test_mismatch_and_ambiguity_preserve_original_path();
    Test_unsupported_mutation_preserves_original_path();
    Test_missing_replacement_payload_preserves_original_path();
    Test_incomplete_hook_install_is_removed();
    Test_rollback_restores_original_path();
    SoulMod::CodeReplaceExecutor::Instance().UninstallAll();
    SoulMod::CodeReplaceExecutor::Instance().Detach();
    if (failures != 0) return 1;
    std::cout << "RESULT: PASS (fingerprinted named code replacement)\n";
    return 0;
}
