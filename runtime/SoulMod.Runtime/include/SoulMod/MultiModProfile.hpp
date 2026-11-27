#pragma once

#include "SoulMod/OperationsResolver.hpp"

#include <string>
#include <vector>

namespace SoulMod {

struct ProfilePackage {
    std::string packageId;
    std::string version;
    std::string archiveSha256;
    size_t resolvedOrder = 0;
};

struct ProfileResolution {
    std::string packageId;
    std::string operationId;
    std::string targetKey;
    ResolutionClass classification = ResolutionClass::InvalidOperation;
};

struct ProfileConflict {
    ResolutionOutcome outcome = ResolutionOutcome::Resolved;
    ResolutionClass classification = ResolutionClass::InvalidOperation;
    std::string packageId;
    std::string operationId;
    std::string otherPackageId;
    std::string otherOperationId;
    std::string targetKey;
    std::string reason;
};

struct MultiModProfile {
    std::vector<ProfilePackage> enabledPackages;
    std::vector<ProfileResolution> resolutions;
    std::vector<ProfileConflict> conflicts;
    std::string serialization;
    std::string sha256;
};

struct ProfileBuildResult {
    bool success = false;
    MultiModProfile profile;
};

struct ProfileApplyResult {
    MultiModProfile profile;
    ResolutionReport report;
};

class MultiModProfileRuntime {
public:
    static ProfileBuildResult Build(const ResolutionReport& report);
    static ProfileApplyResult Apply(const std::vector<LoadedModPackage>& packages);
};

}
