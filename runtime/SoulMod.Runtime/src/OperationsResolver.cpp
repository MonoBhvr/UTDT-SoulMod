#include "SoulMod/OperationsResolver.hpp"

#include "SoulMod/DependencyGraph.hpp"
#include "SoulMod/CodeReplaceExecutor.hpp"
#include "SoulMod/FontManager.hpp"
#include "SoulMod/GameHookEngine.hpp"
#include "SoulMod/HookManager.hpp"
#include "SoulMod/JsonValidator.hpp"
#include "SoulMod/Logger.hpp"
#include "SoulMod/OperationCapabilityRegistry.hpp"
#include "SoulMod/PackageValidation.hpp"
#include "SoulMod/RuntimeHookExecutor.hpp"
#include "SoulMod/StringManager.hpp"
#include "SoulMod/SpriteManager.hpp"
#include "SoulMod/YYToolkitAdapter.hpp"

#include <algorithm>
#include <exception>
#include <filesystem>
#include <functional>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <utility>

namespace SoulMod {
namespace {

ResolutionClass Classify(const std::string& operationType) {
    if (operationType == "string.replace" || operationType == "string.add") return ResolutionClass::MergeableString;
    if (operationType == "hook.before" || operationType == "hook.after") return ResolutionClass::OrderedHook;
    if (operationType == "font.redirect" || operationType == "font.register" || operationType == "resource.redirect" || operationType == "global.json.load") return ResolutionClass::SoftProperty;
    if (operationType == "hook.replace" || operationType == "code.replace" || operationType == "resource.replace" || operationType == "sprite.replace" || operationType == "sprite.frame.replace" || operationType == "texture.replace" || operationType == "audio.replace" || operationType == "call.argument.replace") return ResolutionClass::HardReplacement;
    return ResolutionClass::UnsupportedMerge;
}

std::string TargetKey(const ModOperation& operation) {
    return operation.target.type + ":" + operation.target.name;
}

std::string ExpectedValue(const ModOperation& operation) {
    return operation.precondition && operation.precondition->expectedValue ? *operation.precondition->expectedValue : operation.expectedValue;
}

bool IsValid(const ModOperation& operation) {
    if (operation.id.empty() || operation.modId.empty() || operation.target.type.empty() || operation.target.name.empty() || operation.reads.empty() || operation.writes.empty()) return false;
    if (operation.operationType == "string.replace" && (!operation.precondition || !operation.precondition->expectedValue)) return false;
    if (operation.operationType == "code.replace" && (operation.target.type != "code" || !operation.precondition ||
        !operation.precondition->sha256 || operation.codeBytecodeSha256 != operation.value || operation.codeInstructionCount < 0)) return false;
    if (operation.operationType.starts_with("hook.") && (operation.target.type != "hook" || operation.value.empty())) return false;
    return true;
}

void AddIssue(ResolutionReport& report, ResolutionOutcome outcome, ResolutionClass classification,
    const ResolvedOperation& current, const ResolvedOperation& first, const std::string& targetKey, const std::string& reason) {
    ++report.directConflicts;
    report.issues.push_back({ outcome, classification, current.packageId, current.operation.id, first.packageId, first.operation.id, targetKey, reason });
}

struct PreparedOperation {
    const ResolvedOperation* planned;
    std::filesystem::path assetPath;
    std::function<void()> rollback;
};

std::string JournalRecord(const char* phase, const ResolvedOperation& planned) {
    return std::string(phase) + " " + planned.packageId + "/" + planned.operation.id + " type=" + planned.operation.operationType;
}

void Record(ResolutionReport& report, const char* phase, const ResolvedOperation& planned) {
    const std::string record = JournalRecord(phase, planned);
    report.journal.push_back(record);
    Logger::Instance().Info(record);
}

bool HasAsset(const ModOperation& operation) {
    const OperationCapability* capability = OperationCapabilityRegistry::Find(operation.operationType);
    return capability != nullptr && capability->requiresAsset;
}

bool AllocateOperation(const PreparedOperation& prepared, std::string& error) {
    if (!HasAsset(prepared.planned->operation)) return true;
    return VerifySha256File(prepared.assetPath, prepared.planned->operation.assetSha256, error);
}

bool ReadJsonStringKeys(
    const std::filesystem::path& path,
    std::vector<std::string>& keys,
    std::string& error) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        error = "cannot open global language JSON asset";
        return false;
    }
    std::ostringstream contents;
    contents << input.rdbuf();
    JsonValue document;
    if (!ParseJson(contents.str(), document, error)) return false;
    if (document.type != JsonType::Object) {
        error = "global language JSON must be an object";
        return false;
    }
    keys.reserve(document.objectValues.size());
    for (const auto& [key, value] : document.objectValues) {
        if (value.type != JsonType::String) {
            error = "global language JSON entry must be a string: " + key;
            return false;
        }
        keys.push_back(key);
    }
    std::sort(keys.begin(), keys.end());
    return true;
}

bool ResolveStringWrites(ResolutionReport& report) {
    std::map<std::string, ResolvedOperation> writers;
    for (const ResolvedOperation& planned : report.plan) {
        std::vector<std::string> keys;
        if (planned.operation.operationType == "string.replace" || planned.operation.operationType == "string.add") {
            keys.push_back(planned.operation.target.name);
        } else if (planned.operation.operationType == "global.json.load") {
            std::string error;
            const std::filesystem::path assetPath = std::filesystem::path(planned.packagePath) / planned.operation.assetPath;
            if (!ReadJsonStringKeys(assetPath, keys, error)) {
                report.success = false;
                report.outcome = ResolutionOutcome::InvalidOperation;
                report.issues.push_back({ report.outcome, ResolutionClass::InvalidOperation, planned.packageId,
                    planned.operation.id, {}, {}, TargetKey(planned.operation), std::move(error) });
                return false;
            }
        } else {
            continue;
        }

        for (const std::string& key : keys) {
            const auto [existing, inserted] = writers.emplace(key, planned);
            if (inserted) continue;
            report.success = false;
            report.outcome = ResolutionOutcome::Conflict;
            AddIssue(report, report.outcome, ResolutionClass::DuplicateStringKey, planned,
                existing->second, "string:" + key, "duplicate string key across enabled packages");
            return false;
        }
    }
    return true;
}

bool CommitOperation(PreparedOperation& prepared, ResolutionReport& report) {
    const ResolvedOperation& planned = *prepared.planned;
    const ModOperation& operation = planned.operation;
    if (operation.operationType == "string.replace" || operation.operationType == "string.add") {
        StringManager::State state = StringManager::Instance().CaptureState();
        prepared.rollback = [state = std::move(state)]() mutable { StringManager::Instance().RestoreState(std::move(state)); };
        if (StringManager::Instance().RegisterStringReplacement(operation.target.name, operation.value, operation.modId)) return false;
        ++report.stringsRegistered;
    } else if (operation.operationType == "font.redirect") {
        FontManager::State state = FontManager::Instance().CaptureState();
        prepared.rollback = [state = std::move(state)]() mutable { FontManager::Instance().RestoreState(std::move(state)); };
        FontManager::Instance().RegisterFontRedirect(operation.target.name, operation.value, operation.modId);
        ++report.fontsRegistered;
    } else if (operation.operationType == "code.replace") {
        CodeReplaceExecutor::State state = CodeReplaceExecutor::Instance().CaptureState();
        const CodeReplaceResult result = CodeReplaceExecutor::Instance().Apply({ operation.target.name,
            *operation.precondition->sha256, operation.codeBytecodeSha256, operation.codeInstructionCount });
        if (result.success()) {
            prepared.rollback = [state = std::move(state)]() mutable {
                std::string error;
                if (!CodeReplaceExecutor::Instance().RestoreState(std::move(state), error)) {
                    Logger::Instance().Error("Code replacement rollback failed: " + error);
                }
            };
        } else {
            report.issues.push_back({ ResolutionOutcome::ManualReviewRequired, planned.classification, planned.packageId,
                operation.id, {}, {}, TargetKey(operation), result.reason });
            report.outcome = ResolutionOutcome::ManualReviewRequired;
            Logger::Instance().Warn("[CODE_REPLACE_MANUAL_REVIEW_REQUIRED] package=" + planned.packageId +
                " operation=" + operation.id + " target=" + operation.target.name + " reason=" + result.reason);
        }
    } else if (operation.operationType == "resource.redirect" || operation.operationType == "audio.replace") {
        YYToolkitAdapter::FileRedirectState state = YYToolkitAdapter::Instance().CaptureFileRedirectState();
        prepared.rollback = [state = std::move(state)]() mutable { YYToolkitAdapter::Instance().RestoreFileRedirectState(std::move(state)); };
        YYToolkitAdapter::Instance().RegisterFileRedirect(operation.target.name, prepared.assetPath);
    } else if (operation.operationType == "font.register") {
        FontManager::State state = FontManager::Instance().CaptureState();
        prepared.rollback = [state = std::move(state)]() mutable { FontManager::Instance().RestoreState(std::move(state)); };
        const FontMetricError metricError = FontManager::Instance().RegisterVirtualFont({ operation.target.name,
            prepared.assetPath.string(), -1, operation.modId, operation.fontSize, operation.fontBold,
            operation.fontItalic, operation.fontFirst, operation.fontLast, operation.fontMetrics });
        if (metricError != FontMetricError::None) {
            report.issues.push_back({ ResolutionOutcome::InvalidOperation, planned.classification, planned.packageId,
                operation.id, {}, {}, TargetKey(operation), "font metric out of range" });
            report.success = false;
            report.outcome = ResolutionOutcome::InvalidOperation;
            return false;
        }
        ++report.fontsRegistered;
    } else if (operation.operationType == "sprite.replace" || operation.operationType == "sprite.frame.replace") {
        SpriteManager::State state = SpriteManager::Instance().CaptureState();
        prepared.rollback = [state = std::move(state)]() mutable { SpriteManager::Instance().RestoreState(std::move(state)); };
        std::string error;
        if (!GameHookEngine::Instance().RegisterSpriteReplacement(operation, planned.packagePath, error)) {
            report.issues.push_back({ ResolutionOutcome::CapabilityUnavailable, planned.classification, planned.packageId,
                operation.id, {}, {}, TargetKey(operation), std::move(error) });
            report.success = false;
            report.outcome = ResolutionOutcome::CapabilityUnavailable;
            return false;
        }
    } else if (operation.operationType == "hook.before" || operation.operationType == "hook.after" || operation.operationType == "hook.replace") {
        HookManager::State state = HookManager::Instance().CaptureState();
        prepared.rollback = [state = std::move(state)]() mutable {
            std::string error;
            if (!RuntimeHookExecutor::Instance().RestoreState(std::move(state), error)) Logger::Instance().Error("Hook rollback failed: " + error);
        };
        const HookRegistrationResult result = RuntimeHookExecutor::Instance().Register(
            operation.operationType, operation.target.name, operation.value, operation.modId, operation.priority);
        if (!result.success()) {
            report.issues.push_back({ ResolutionOutcome::CapabilityUnavailable, planned.classification, planned.packageId,
                operation.id, {}, {}, TargetKey(operation), result.reason });
            Logger::Instance().Error("[HOOK_CAPABILITY_UNAVAILABLE] " + result.reason);
            if (planned.conflictPolicy == "stop") {
                report.success = false;
                report.outcome = ResolutionOutcome::CapabilityUnavailable;
                return false;
            }
            prepared.rollback = {};
        }
    } else if (operation.operationType == "global.json.load") {
        GameHookEngine::GlobalJsonLoadState state = GameHookEngine::Instance().CaptureGlobalJsonLoadState();
        prepared.rollback = [state = std::move(state)]() mutable { GameHookEngine::Instance().RestoreGlobalJsonLoadState(std::move(state)); };
        if (!GameHookEngine::Instance().RegisterGlobalJsonLoad(operation, planned.packagePath)) return false;
    } else {
        return false;
    }
    return true;
}

void Rollback(std::vector<PreparedOperation>& prepared, ResolutionReport& report) {
    for (auto operation = prepared.rbegin(); operation != prepared.rend(); ++operation) {
        if (!operation->rollback) continue;
        operation->rollback();
        Record(report, "ROLLBACK", *operation->planned);
    }
    report.stringsRegistered = 0;
    report.fontsRegistered = 0;
}

void FailApply(ResolutionReport& report, const ResolvedOperation& planned, std::string reason) {
    report.success = false;
    report.outcome = ResolutionOutcome::ApplyFailed;
    report.issues.push_back({ report.outcome, planned.classification, planned.packageId, planned.operation.id,
        {}, {}, TargetKey(planned.operation), std::move(reason) });
    Logger::Instance().Error("Apply failed for " + planned.packageId + "/" + planned.operation.id + ": " + report.issues.back().reason);
}

bool IsHookCoveredCodeTarget(const ModOperation& operation, const std::set<std::string>& hookReplacedNames) {
    return operation.operationType == "code.replace" && hookReplacedNames.contains(operation.target.name);
}
}

OperationsResolver& OperationsResolver::Instance() {
    static OperationsResolver instance;
    return instance;
}

int OperationsResolver::ApplyOrderRank(const std::string& operationType) {
    if (operationType == "code.replace") return 1;
    return 0;
}

void OperationsResolver::SortPlanForApply(std::vector<ResolvedOperation>& plan) {
    std::stable_sort(plan.begin(), plan.end(), [](const ResolvedOperation& left, const ResolvedOperation& right) {
        return ApplyOrderRank(left.operation.operationType) < ApplyOrderRank(right.operation.operationType);
    });
}

ResolutionReport OperationsResolver::ResolvePackages(const std::vector<LoadedModPackage>& packages) {
    ResolutionReport report;
    const DependencyResolution dependencies = DependencyGraph::BuildPlan(packages);
    if (!dependencies.success) {
        const DependencyIssue& issue = dependencies.issues.front();
        report.success = false;
        report.outcome = issue.outcome == DependencyResolutionOutcome::MissingDependency ? ResolutionOutcome::MissingDependency :
            issue.outcome == DependencyResolutionOutcome::Cycle ? ResolutionOutcome::Cycle : ResolutionOutcome::DuplicatePackageId;
        report.issues.push_back({ report.outcome, ResolutionClass::DependencyProblem, issue.packageId, {}, issue.relatedPackageId, {}, {}, issue.reason });
        return report;
    }

    report.orderedPackages = dependencies.packages;
    report.totalModsLoaded = report.orderedPackages.size();
    std::set<std::string> operationIds;
    std::map<std::string, ResolvedOperation> firstWriters;

    for (const LoadedModPackage& package : report.orderedPackages) {
        for (const ModOperation& operation : package.operations) {
            ++report.totalOperations;
            const ResolvedOperation current { package.manifest.id, package.manifest.packagePath, package.manifest.conflictPolicy, operation, Classify(operation.operationType) };
            const OperationCapability* capability = OperationCapabilityRegistry::Find(operation.operationType);
            if (capability == nullptr || capability->status == OperationCapabilityStatus::RequiresRuntimeSupport) {
                report.success = false;
                report.outcome = ResolutionOutcome::CapabilityUnavailable;
                report.issues.push_back({ report.outcome, current.classification, current.packageId, current.operation.id,
                    {}, {}, TargetKey(operation), "requires-runtime-support" });
                continue;
            }
            if (!IsValid(operation)) {
                report.success = false;
                report.outcome = ResolutionOutcome::InvalidOperation;
                report.issues.push_back({ report.outcome, ResolutionClass::InvalidOperation, current.packageId, current.operation.id, {}, {}, TargetKey(operation), "missing required typed operation metadata" });
                continue;
            }
            if (!operationIds.insert(operation.id).second) {
                report.success = false;
                report.outcome = ResolutionOutcome::DuplicateOperationId;
                report.issues.push_back({ report.outcome, ResolutionClass::InvalidOperation, current.packageId, current.operation.id, {}, {}, TargetKey(operation), "duplicate enabled operation id" });
                continue;
            }

            bool duplicate = false;
            for (const auto& [key, first] : firstWriters) {
                if (std::find(operation.writes.begin(), operation.writes.end(), key) != operation.writes.end()) {
                    if (current.classification == ResolutionClass::OrderedHook && first.classification == ResolutionClass::OrderedHook) continue;
                    if (current.classification == ResolutionClass::MergeableString && first.classification == ResolutionClass::MergeableString) {
                        if (ExpectedValue(first.operation) != ExpectedValue(operation)) {
                            report.success = false; report.outcome = ResolutionOutcome::Conflict;
                            AddIssue(report, report.outcome, ResolutionClass::PreconditionConflict, current, first, key, "conflicting string preconditions");
                        } else {
                            report.success = false; report.outcome = ResolutionOutcome::Conflict;
                            AddIssue(report, report.outcome, ResolutionClass::DuplicateStringKey, current, first, key, "duplicate string key across enabled packages");
                        }
                    } else {
                        report.success = false; report.outcome = ResolutionOutcome::Conflict;
                        AddIssue(report, report.outcome, ResolutionClass::HardReplacement, current, first, key, "exclusive write target already claimed");
                    }
                } else if (std::find(operation.reads.begin(), operation.reads.end(), key) != operation.reads.end()) {
                    // Same-package read-after-write is an internal producer->consumer pipeline
                    // applied in deterministic plan order; only cross-package reads stay fail-closed.
                    if (first.packageId == current.packageId) continue;
                    report.success = false; report.outcome = ResolutionOutcome::Conflict;
                    AddIssue(report, report.outcome, ResolutionClass::ReadWriteConflict, current, first, key, "operation reads a key written by another enabled operation");
                }
            }
            if (!report.success) continue;
            if (duplicate) {
                ++report.duplicatesResolved;
                continue;
            }
            report.plan.push_back(current);
            for (const std::string& key : operation.writes) firstWriters.emplace(key, current);
        }
    }

    if (report.success) ResolveStringWrites(report);
    if (report.success) SortPlanForApply(report.plan);
    if (!report.success) report.plan.clear();
    return report;
}

ResolutionReport OperationsResolver::ApplyModPackages(const std::vector<LoadedModPackage>& packages) {
    std::lock_guard<std::mutex> transactionLock(transactionMutex_);
    const std::optional<size_t> failureAfter = std::exchange(commitFailureAfterForTesting_, std::nullopt);
    ResolutionReport report = ResolvePackages(packages);
    if (!report.success) {
        for (const ResolutionIssue& issue : report.issues) Logger::Instance().Error("Resolution failed for " + issue.packageId + "/" + issue.operationId + ": " + issue.reason);
        return report;
    }

    std::vector<PreparedOperation> prepared;
    prepared.reserve(report.plan.size());
    for (const ResolvedOperation& planned : report.plan) {
        prepared.push_back({ &planned, std::filesystem::path(planned.packagePath) / planned.operation.assetPath, {} });
        Record(report, "PREPARE", planned);
    }

    for (PreparedOperation& operation : prepared) {
        std::string error;
        if (!AllocateOperation(operation, error)) {
            Record(report, "ALLOCATE_FAILED", *operation.planned);
            FailApply(report, *operation.planned, "allocation failed: " + error);
            Rollback(prepared, report);
            return report;
        }
        Record(report, "ALLOCATE", *operation.planned);
    }

    size_t committed = 0;
    if (failureAfter && *failureAfter == 0 && !prepared.empty()) {
        FailApply(report, *prepared.front().planned, "injected failure after 0 committed operations");
        Rollback(prepared, report);
        return report;
    }

    const ResolvedOperation* currentOperation = nullptr;
    std::set<std::string> hookReplacedNames;
    try {
        for (PreparedOperation& operation : prepared) {
            currentOperation = operation.planned;
            if (IsHookCoveredCodeTarget(operation.planned->operation, hookReplacedNames)) {
                Logger::Instance().Info("[HOOK_FIRST_COVERED] package=" + operation.planned->packageId +
                    " operation=" + operation.planned->operation.id + " target=" + operation.planned->operation.target.name +
                    " reason=hook.replace already covers CODE target; code.replace skipped as fallback");
                Record(report, "SKIP", *operation.planned);
                continue;
            }
            if (!CommitOperation(operation, report)) {
                if (report.success) FailApply(report, *operation.planned, "operation commit rejected");
                Rollback(prepared, report);
                return report;
            }
            if (operation.planned->operation.operationType == "hook.replace" && static_cast<bool>(operation.rollback)) {
                hookReplacedNames.insert(operation.planned->operation.target.name);
            }
            Record(report, "COMMIT", *operation.planned);
            ++committed;
            if (failureAfter && committed == *failureAfter) {
                FailApply(report, *operation.planned, "injected failure after " + std::to_string(committed) + " committed operations");
                Rollback(prepared, report);
                return report;
            }
        }
    } catch (const std::exception& exception) {
        const ResolvedOperation& failed = *currentOperation;
        FailApply(report, failed, "operation commit threw: " + std::string(exception.what()));
        Rollback(prepared, report);
        return report;
    }

    Logger::Instance().Info("Apply complete: " + std::to_string(report.totalModsLoaded) + " packages, " + std::to_string(report.plan.size()) + " committed operations.");
    return report;
}

void OperationsResolver::SetCommitFailureAfterForTesting(const std::optional<size_t> committedOperations) {
    std::lock_guard<std::mutex> transactionLock(transactionMutex_);
    commitFailureAfterForTesting_ = committedOperations;
}
}
