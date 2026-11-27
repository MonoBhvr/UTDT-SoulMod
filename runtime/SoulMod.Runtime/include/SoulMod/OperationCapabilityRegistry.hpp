#pragma once

#include <span>
#include <string_view>

namespace SoulMod {

enum class OperationCapabilityStatus {
    Executable,
    RequiresRuntimeSupport,
};

struct OperationCapability {
    std::string_view operationType;
    OperationCapabilityStatus status;
    bool requiresAsset;
};

class OperationCapabilityRegistry {
public:
    static std::span<const OperationCapability> Entries();
    static const OperationCapability* Find(std::string_view operationType);
};

}
