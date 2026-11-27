#include "SoulMod/OperationCapabilityRegistry.hpp"

#include <array>

namespace SoulMod {
namespace {

constexpr std::array Capabilities {
    OperationCapability{ "string.replace", OperationCapabilityStatus::Executable, false },
    OperationCapability{ "string.add", OperationCapabilityStatus::Executable, false },
    OperationCapability{ "code.replace", OperationCapabilityStatus::Executable, false },
    OperationCapability{ "resource.redirect", OperationCapabilityStatus::Executable, true },
    OperationCapability{ "resource.replace", OperationCapabilityStatus::RequiresRuntimeSupport, true },
    OperationCapability{ "resource.add", OperationCapabilityStatus::RequiresRuntimeSupport, true },
    OperationCapability{ "sprite.replace", OperationCapabilityStatus::Executable, true },
    OperationCapability{ "sprite.frame.replace", OperationCapabilityStatus::Executable, true },
    OperationCapability{ "font.register", OperationCapabilityStatus::Executable, true },
    OperationCapability{ "font.redirect", OperationCapabilityStatus::Executable, false },
    OperationCapability{ "texture.replace", OperationCapabilityStatus::RequiresRuntimeSupport, false },
    OperationCapability{ "audio.replace", OperationCapabilityStatus::Executable, true },
    OperationCapability{ "hook.before", OperationCapabilityStatus::Executable, false },
    OperationCapability{ "hook.after", OperationCapabilityStatus::Executable, false },
    OperationCapability{ "hook.replace", OperationCapabilityStatus::Executable, false },
    OperationCapability{ "call.argument.replace", OperationCapabilityStatus::RequiresRuntimeSupport, false },
    OperationCapability{ "global.json.load", OperationCapabilityStatus::Executable, true },
};

}

std::span<const OperationCapability> OperationCapabilityRegistry::Entries() {
    return Capabilities;
}

const OperationCapability* OperationCapabilityRegistry::Find(const std::string_view operationType) {
    for (const OperationCapability& capability : Capabilities) {
        if (capability.operationType == operationType) return &capability;
    }
    return nullptr;
}

}
