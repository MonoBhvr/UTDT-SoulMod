#pragma once

#include <cstddef>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace SoulMod {

// Function-unit code replacement contract.
//
// Every GameMaker object/room/script code body (for example `scr_*` scripts
// and `gml_Object_*` / `gml_Room_*` event code) is one named CODE entry.
// Line-level GML edits are therefore always packaged as whole-function
// `CODE[name]` candidates carrying the canonical Task 15 fingerprint
// (name + lowercase bytecode SHA-256 + instruction count) plus the base
// graph SHA-256 precondition. There is intentionally no separate line-level
// runtime unit: the executor validates the whole-function fingerprint and
// either installs one reversible host detour or returns a typed
// `ManualReviewRequired` result with the exact reason. It never creates
// executable VM code from bytes, patches raw memory, or guesses routine
// addresses.

struct RuntimeCodeFingerprint {
    std::string name;
    std::string bytecodeSha256;
    int instructionCount;
};

struct RuntimeCodeCandidate {
    RuntimeCodeFingerprint fingerprint;
    void* routine;
};

struct RuntimeCodeBinding {
    std::string identifier;
    void* target;
    void* replacement;
};

class CodeReplaceHost {
public:
    virtual ~CodeReplaceHost() = default;
    virtual std::vector<RuntimeCodeCandidate> ResolveCode(std::string_view name) = 0;
    virtual bool ResolveReplacement(std::string_view bytecodeSha256, int instructionCount, void*& routine) = 0;
    virtual bool InstallCodeReplacement(const RuntimeCodeBinding& binding, void*& original) = 0;
    virtual bool RemoveCodeReplacement(std::string_view identifier) = 0;
};

struct CodeReplaceRequest {
    std::string targetName;
    std::string expectedGraphSha256;
    std::string replacementBytecodeSha256;
    int replacementInstructionCount;
};

enum class CodeReplaceOutcome {
    Applied,
    ManualReviewRequired,
};

struct CodeReplaceResult {
    CodeReplaceOutcome outcome = CodeReplaceOutcome::Applied;
    std::string reason;
    bool success() const { return outcome == CodeReplaceOutcome::Applied; }
};

class CodeReplaceExecutor {
public:
    using State = std::vector<RuntimeCodeBinding>;

    static CodeReplaceExecutor& Instance();

    void Attach(CodeReplaceHost& host);
    void Detach();
    CodeReplaceResult Apply(const CodeReplaceRequest& request);
    State CaptureState() const;
    bool RestoreState(State state, std::string& error);
    void UninstallAll();
    size_t ActiveReplacementCount() const;

private:
    CodeReplaceExecutor() = default;

    mutable std::recursive_mutex mutex_;
    CodeReplaceHost* host_ = nullptr;
    State active_;
};

}
