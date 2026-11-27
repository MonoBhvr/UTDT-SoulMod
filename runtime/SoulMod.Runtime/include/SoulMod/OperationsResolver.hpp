#pragma once

#include "SoulMod/ModPackage.hpp"
#include <vector>
#include <string>
#include <optional>
#include <mutex>

namespace SoulMod {

enum class ResolutionOutcome {
    Resolved,
    MissingDependency,
    Cycle,
    DuplicatePackageId,
    DuplicateOperationId,
    InvalidOperation,
    Conflict,
    UnsupportedMerge,
    ApplyFailed,
    CapabilityUnavailable,
    ManualReviewRequired,
};

enum class ResolutionClass {
    DependencyProblem,
    InvalidOperation,
    MergeableString,
    OrderedHook,
    SoftProperty,
    HardReplacement,
    PreconditionConflict,
    ReadWriteConflict,
    DuplicateStringKey,
    UnsupportedMerge,
};

struct ResolvedOperation {
    std::string packageId;
    std::string packagePath;
    std::string conflictPolicy;
    ModOperation operation;
    ResolutionClass classification;
};

struct ResolutionIssue {
    ResolutionOutcome outcome;
    ResolutionClass classification;
    std::string packageId;
    std::string operationId;
    std::string otherPackageId;
    std::string otherOperationId;
    std::string targetKey;
    std::string reason;
};

struct ResolutionReport {
    size_t totalModsLoaded = 0;
    size_t totalOperations = 0;
    size_t duplicatesResolved = 0;
    size_t directConflicts = 0;
    size_t stringsRegistered = 0;
    size_t fontsRegistered = 0;
    bool success = true;
    ResolutionOutcome outcome = ResolutionOutcome::Resolved;
    std::vector<LoadedModPackage> orderedPackages;
    std::vector<ResolvedOperation> plan;
    std::vector<ResolutionIssue> issues;
    std::vector<std::string> journal;
};

class OperationsResolver {
public:
    static OperationsResolver& Instance();

    static ResolutionReport ResolvePackages(const std::vector<LoadedModPackage>& packages);
    ResolutionReport ApplyModPackages(const std::vector<LoadedModPackage>& packages);
    void SetCommitFailureAfterForTesting(std::optional<size_t> committedOperations);

    // Deterministic runtime apply priority: hook wrappers (hook.before,
    // hook.after, hook.replace) sort before code.replace full-function
    // replacement; every other operation kind keeps its resolved relative
    // order (stable). A code.replace whose CODE target name was already
    // covered by a committed hook.replace in the same transaction is skipped
    // as a fallback, never applied on top of the hook.
    static int ApplyOrderRank(const std::string& operationType);
    static void SortPlanForApply(std::vector<ResolvedOperation>& plan);

private:
    OperationsResolver() = default;
    ~OperationsResolver() = default;
    std::optional<size_t> commitFailureAfterForTesting_;
    std::mutex transactionMutex_;
};

} // namespace SoulMod
