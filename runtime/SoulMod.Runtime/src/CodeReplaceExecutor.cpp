#include "SoulMod/CodeReplaceExecutor.hpp"

#include "SoulMod/PackageValidation.hpp"

#include <algorithm>
#include <cctype>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include <windows.h>
#include <bcrypt.h>

namespace SoulMod {
namespace {

std::string Lowercase(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](const unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

std::string Sha256(const std::string_view value) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    DWORD objectLength = 0;
    DWORD hashLength = 0;
    DWORD resultLength = 0;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0 ||
        BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objectLength), sizeof(objectLength), &resultLength, 0) < 0 ||
        BCryptGetProperty(algorithm, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hashLength), sizeof(hashLength), &resultLength, 0) < 0) {
        if (algorithm != nullptr) BCryptCloseAlgorithmProvider(algorithm, 0);
        return {};
    }
    std::vector<unsigned char> object(objectLength);
    if (BCryptCreateHash(algorithm, &hash, object.data(), objectLength, nullptr, 0, 0) < 0) {
        BCryptCloseAlgorithmProvider(algorithm, 0);
        return {};
    }
    if (BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<char*>(value.data())), static_cast<ULONG>(value.size()), 0) < 0) {
        BCryptDestroyHash(hash);
        BCryptCloseAlgorithmProvider(algorithm, 0);
        return {};
    }
    std::vector<unsigned char> digest(hashLength);
    const bool finished = BCryptFinishHash(hash, digest.data(), hashLength, 0) >= 0;
    BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (!finished) return {};
    static constexpr char hex[] = "0123456789abcdef";
    std::string result;
    result.reserve(digest.size() * 2);
    for (const unsigned char byte : digest) {
        result.push_back(hex[byte >> 4]);
        result.push_back(hex[byte & 0x0f]);
    }
    return result;
}

std::string GraphSha256(const RuntimeCodeFingerprint& fingerprint) {
    return Sha256(fingerprint.name + "\n" + Lowercase(fingerprint.bytecodeSha256) + "\n" +
        std::to_string(fingerprint.instructionCount));
}

bool CanHashGraph(const RuntimeCodeFingerprint& fingerprint) {
    return fingerprint.name.size() <= std::numeric_limits<ULONG>::max() - fingerprint.bytecodeSha256.size() - 32;
}

CodeReplaceResult ManualReview(std::string reason) {
    return { CodeReplaceOutcome::ManualReviewRequired, std::move(reason) };
}

}

CodeReplaceExecutor& CodeReplaceExecutor::Instance() {
    static CodeReplaceExecutor executor;
    return executor;
}

void CodeReplaceExecutor::Attach(CodeReplaceHost& host) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    host_ = &host;
}

void CodeReplaceExecutor::Detach() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (active_.empty()) host_ = nullptr;
}

CodeReplaceResult CodeReplaceExecutor::Apply(const CodeReplaceRequest& request) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (host_ == nullptr) return ManualReview("YYToolkit code replacement host is unavailable");
    if (request.targetName.empty() || !IsSha256(request.expectedGraphSha256) ||
        !IsSha256(request.replacementBytecodeSha256) || request.replacementInstructionCount < 0) {
        return ManualReview("code.replace shape is not a Task 15 fingerprint candidate");
    }
    const std::vector<RuntimeCodeCandidate> candidates = host_->ResolveCode(request.targetName);
    if (candidates.size() != 1) {
        return ManualReview(candidates.empty() ? "named code target or canonical fingerprint is unavailable: " + request.targetName :
            "named code target is ambiguous: " + request.targetName);
    }
    const RuntimeCodeCandidate& candidate = candidates.front();
    if (candidate.routine == nullptr || candidate.fingerprint.name != request.targetName ||
        !IsSha256(candidate.fingerprint.bytecodeSha256) || candidate.fingerprint.instructionCount < 0) {
        return ManualReview("runtime code fingerprint is unsupported for target: " + request.targetName);
    }
    if (!CanHashGraph(candidate.fingerprint)) return ManualReview("runtime code fingerprint exceeds supported size");
    if (GraphSha256(candidate.fingerprint) != Lowercase(request.expectedGraphSha256)) {
        return ManualReview("runtime code fingerprint mismatch for target: " + request.targetName);
    }
    if (std::any_of(active_.begin(), active_.end(), [&](const RuntimeCodeBinding& entry) {
            return entry.identifier == "soulmod.code." + request.targetName;
        })) {
        return ManualReview("named code target already has an active replacement: " + request.targetName);
    }
    void* replacement = nullptr;
    if (!host_->ResolveReplacement(Lowercase(request.replacementBytecodeSha256),
            request.replacementInstructionCount, replacement) || replacement == nullptr) {
        return ManualReview("replacement payload is unavailable for fingerprint: " + request.replacementBytecodeSha256);
    }
    RuntimeCodeBinding entry{ "soulmod.code." + request.targetName, candidate.routine, replacement };
    void* original = nullptr;
    const bool installed = host_->InstallCodeReplacement(entry, original);
    if (!installed || original == nullptr) {
        if (installed || original != nullptr) host_->RemoveCodeReplacement(entry.identifier);
        return ManualReview("YYToolkit VM does not permit named code mutation for target: " + request.targetName);
    }
    active_.push_back(entry);
    return {};
}

CodeReplaceExecutor::State CodeReplaceExecutor::CaptureState() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return active_;
}

bool CodeReplaceExecutor::RestoreState(State state, std::string& error) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    UninstallAll();
    if (host_ == nullptr && !state.empty()) {
        error = "YYToolkit code replacement host is unavailable during rollback";
        return false;
    }
    for (const RuntimeCodeBinding& entry : state) {
        void* original = nullptr;
        const bool installed = host_->InstallCodeReplacement(entry, original);
        if (!installed || original == nullptr) {
            if (installed || original != nullptr) host_->RemoveCodeReplacement(entry.identifier);
            error = "failed to restore named code replacement: " + entry.identifier;
            UninstallAll();
            return false;
        }
        active_.push_back(entry);
    }
    return true;
}

void CodeReplaceExecutor::UninstallAll() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (host_ != nullptr) {
        for (auto entry = active_.rbegin(); entry != active_.rend(); ++entry) {
            host_->RemoveCodeReplacement(entry->identifier);
        }
    }
    active_.clear();
}

size_t CodeReplaceExecutor::ActiveReplacementCount() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return active_.size();
}

}
