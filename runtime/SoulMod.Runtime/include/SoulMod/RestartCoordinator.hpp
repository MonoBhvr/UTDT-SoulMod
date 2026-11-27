#pragma once

#include "SoulMod/GlobalJsonEpoch.hpp"

#include <atomic>
#include <span>

namespace YYTK { struct YYTKInterface; }

namespace SoulMod {

bool AreSelectedGlobalJsonEpochsApplied(std::span<const JsonEpochState> states);

class RestartCoordinator {
public:
    static RestartCoordinator& Instance();

    void MarkFontReady();
    bool TryClaimRestart(bool globalJsonReadyNow);
    bool RequestRestartIfReady(std::span<const JsonEpochState> states, YYTK::YYTKInterface& toolkit);

private:
    RestartCoordinator() = default;

    std::atomic<bool> fontReady_{false};
    std::atomic<bool> claimed_{false};
};

}
