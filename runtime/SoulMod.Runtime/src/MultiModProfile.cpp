#include "SoulMod/MultiModProfile.hpp"

#include "SoulMod/PackageValidation.hpp"

#include <sstream>

namespace SoulMod {
namespace {

void AppendField(std::ostringstream& output, const std::string_view value) {
    output << value.size() << ':' << value;
}

std::string Serialize(const MultiModProfile& profile) {
    std::ostringstream output;
    output << "soulmod-profile-v1\n";
    for (const ProfilePackage& package : profile.enabledPackages) {
        output << "package ";
        AppendField(output, package.packageId);
        output << ' ';
        AppendField(output, package.version);
        output << ' ';
        AppendField(output, package.archiveSha256);
        output << ' ' << package.resolvedOrder << '\n';
    }
    for (const ProfileResolution& resolution : profile.resolutions) {
        output << "resolution " << static_cast<int>(resolution.classification) << ' ';
        AppendField(output, resolution.packageId);
        output << ' ';
        AppendField(output, resolution.operationId);
        output << ' ';
        AppendField(output, resolution.targetKey);
        output << '\n';
    }
    for (const ProfileConflict& conflict : profile.conflicts) {
        output << "conflict " << static_cast<int>(conflict.outcome) << ' ' << static_cast<int>(conflict.classification) << ' ';
        AppendField(output, conflict.packageId);
        output << ' ';
        AppendField(output, conflict.operationId);
        output << ' ';
        AppendField(output, conflict.otherPackageId);
        output << ' ';
        AppendField(output, conflict.otherOperationId);
        output << ' ';
        AppendField(output, conflict.targetKey);
        output << ' ';
        AppendField(output, conflict.reason);
        output << '\n';
    }
    return output.str();
}

}

ProfileBuildResult MultiModProfileRuntime::Build(const ResolutionReport& report) {
    ProfileBuildResult result;
    result.success = report.success;
    result.profile.enabledPackages.reserve(report.orderedPackages.size());
    for (size_t index = 0; index < report.orderedPackages.size(); ++index) {
        const ModManifest& manifest = report.orderedPackages[index].manifest;
        if (!IsSha256(manifest.packageArchiveSha256)) {
            result.success = false;
            result.profile.conflicts.push_back({ ResolutionOutcome::InvalidOperation, ResolutionClass::InvalidOperation,
                manifest.id, {}, {}, {}, {}, "canonical package archive SHA-256 is required" });
            continue;
        }
        result.profile.enabledPackages.push_back({ manifest.id, manifest.version, manifest.packageArchiveSha256, index });
    }
    result.profile.resolutions.reserve(report.plan.size());
    for (const ResolvedOperation& planned : report.plan) {
        result.profile.resolutions.push_back({ planned.packageId, planned.operation.id,
            planned.operation.target.type + ":" + planned.operation.target.name, planned.classification });
    }
    result.profile.conflicts.reserve(report.issues.size());
    for (const ResolutionIssue& issue : report.issues) {
        result.profile.conflicts.push_back({ issue.outcome, issue.classification, issue.packageId, issue.operationId,
            issue.otherPackageId, issue.otherOperationId, issue.targetKey, issue.reason });
    }
    result.profile.serialization = Serialize(result.profile);
    std::string error;
    result.profile.sha256 = Sha256String(result.profile.serialization, error);
    if (!error.empty()) {
        result.success = false;
        result.profile.conflicts.push_back({ ResolutionOutcome::ApplyFailed, ResolutionClass::InvalidOperation,
            {}, {}, {}, {}, {}, "profile hash failed: " + error });
        result.profile.serialization = Serialize(result.profile);
        result.profile.sha256.clear();
    }
    return result;
}

ProfileApplyResult MultiModProfileRuntime::Apply(const std::vector<LoadedModPackage>& packages) {
    const ResolutionReport resolved = OperationsResolver::ResolvePackages(packages);
    const ProfileBuildResult built = Build(resolved);
    if (!resolved.success || !built.success) {
        ProfileApplyResult result;
        result.report = resolved;
        if (resolved.success && !built.success) {
            result.report.success = false;
            result.report.outcome = ResolutionOutcome::InvalidOperation;
            result.report.issues.push_back({ ResolutionOutcome::InvalidOperation, ResolutionClass::InvalidOperation,
                {}, {}, {}, {}, {}, "canonical package archive SHA-256 is required" });
        }
        result.profile = built.profile;
        return result;
    }

    ProfileApplyResult result;
    result.report = OperationsResolver::Instance().ApplyModPackages(packages);
    result.profile = Build(result.report).profile;
    return result;
}

}
