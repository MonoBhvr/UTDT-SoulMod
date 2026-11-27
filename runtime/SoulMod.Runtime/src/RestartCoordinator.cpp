#include "SoulMod/RestartCoordinator.hpp"

#include "SoulMod/Logger.hpp"

#include <YYToolkit/YYTK_Shared.hpp>

namespace SoulMod {

bool AreSelectedGlobalJsonEpochsApplied(const std::span<const JsonEpochState> states) {
    bool hasApplied = false;
    for (const JsonEpochState state : states) {
        if (state == JsonEpochState::Inactive) continue;
        if (state != JsonEpochState::Applied) return false;
        hasApplied = true;
    }
    return hasApplied;
}

RestartCoordinator& RestartCoordinator::Instance() {
    static RestartCoordinator coordinator;
    return coordinator;
}

void RestartCoordinator::MarkFontReady() {
    const bool wasReady = fontReady_.exchange(true, std::memory_order_acq_rel);
    if (!wasReady) Logger::Instance().Info("restart coordinator font-ready transition=false->true");
}

bool RestartCoordinator::TryClaimRestart(const bool globalJsonReadyNow) {
    if (!globalJsonReadyNow) {
        Logger::Instance().Debug("restart coordinator claim=blocked reason=selected-json-not-ready");
        return false;
    }
    if (!fontReady_.load(std::memory_order_acquire)) {
        Logger::Instance().Debug("restart coordinator claim=blocked reason=font-not-ready");
        return false;
    }

    bool expected = false;
    const bool claimed = claimed_.compare_exchange_strong(
        expected, true, std::memory_order_acq_rel, std::memory_order_acquire);
    Logger::Instance().Info(claimed
        ? "restart coordinator claim=granted transition=unclaimed->claimed"
        : "restart coordinator claim=blocked reason=already-claimed");
    return claimed;
}

bool RestartCoordinator::RequestRestartIfReady(
    const std::span<const JsonEpochState> states,
    YYTK::YYTKInterface& toolkit) {
    const bool globalJsonReady = AreSelectedGlobalJsonEpochsApplied(states);
    Logger::Instance().Debug(globalJsonReady
        ? "restart coordinator readiness=ready"
        : "restart coordinator readiness=blocked");
    if (!TryClaimRestart(globalJsonReady)) return false;

    Logger::Instance().Info("restart requested builtin=game_restart reason=global-json-and-font-ready");
    toolkit.CallBuiltin("game_restart", {});
    return true;
}

}
