#include "SoulMod/RestartCoordinator.hpp"

#include <array>
#include <iostream>

namespace {

int failures = 0;

void Require(const bool condition, const char* message) {
    std::cout << (condition ? "PASS: " : "FAIL: ") << message << '\n';
    if (!condition) ++failures;
}

void Test_selected_epoch_readiness() {
    const std::array allInactive{ SoulMod::JsonEpochState::Inactive, SoulMod::JsonEpochState::Inactive };
    const std::array oneApplied{ SoulMod::JsonEpochState::Applied };
    const std::array appliedAndInactive{ SoulMod::JsonEpochState::Applied, SoulMod::JsonEpochState::Inactive };
    const std::array appliedAndPending{ SoulMod::JsonEpochState::Applied, SoulMod::JsonEpochState::Pending };
    const std::array appliedAndApplying{ SoulMod::JsonEpochState::Applied, SoulMod::JsonEpochState::Applying };
    const std::array appliedAndFailed{ SoulMod::JsonEpochState::Applied, SoulMod::JsonEpochState::Failed };

    Require(!SoulMod::AreSelectedGlobalJsonEpochsApplied(allInactive), "all inactive epochs do not select a restart epoch");
    Require(SoulMod::AreSelectedGlobalJsonEpochsApplied(oneApplied), "an applied selected epoch is restart-ready");
    Require(SoulMod::AreSelectedGlobalJsonEpochsApplied(appliedAndInactive), "inactive optional epochs do not block an applied epoch");
    Require(!SoulMod::AreSelectedGlobalJsonEpochsApplied(appliedAndPending), "pending selected epochs block restart readiness");
    Require(!SoulMod::AreSelectedGlobalJsonEpochsApplied(appliedAndApplying), "applying selected epochs block restart readiness");
    Require(!SoulMod::AreSelectedGlobalJsonEpochsApplied(appliedAndFailed), "failed selected epochs block restart readiness");
}

void Test_process_lifetime_claim() {
    SoulMod::RestartCoordinator& coordinator = SoulMod::RestartCoordinator::Instance();

    const bool beforeFontReady = coordinator.TryClaimRestart(true);
    std::cout << "CLAIM transition=before-font-ready result=" << (beforeFontReady ? "granted" : "blocked") << '\n';
    Require(!beforeFontReady, "JSON readiness does not latch before font readiness");

    coordinator.MarkFontReady();
    const bool jsonNotReady = coordinator.TryClaimRestart(false);
    std::cout << "CLAIM transition=font-ready-json-blocked result=" << (jsonNotReady ? "granted" : "blocked") << '\n';
    Require(!jsonNotReady, "font readiness alone does not permit restart");

    const bool firstClaim = coordinator.TryClaimRestart(true);
    std::cout << "CLAIM transition=ready-first-attempt result=" << (firstClaim ? "granted" : "blocked") << '\n';
    Require(firstClaim, "current JSON and font readiness grant the process claim");

    const bool secondClaim = coordinator.TryClaimRestart(true);
    std::cout << "CLAIM transition=ready-second-attempt result=" << (secondClaim ? "granted" : "blocked") << '\n';
    Require(!secondClaim, "a second process-lifetime claim is denied");
}

}

int main() {
    Test_selected_epoch_readiness();
    Test_process_lifetime_claim();
    if (failures != 0) {
        std::cerr << "RESULT: FAIL (" << failures << " assertion(s) failed)\n";
        return 1;
    }
    std::cout << "RESULT: PASS (guarded process-lifetime restart claim)\n";
    return 0;
}
