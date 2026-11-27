#include <SoulMod/ModApi.hpp>

static void SOULMOD_MOD_API_CALL OnTargetCall(SoulMod_HookContext*, void*) {}

SOULMOD_MOD_API_EXPORT SoulMod_Result SOULMOD_MOD_API_CALL SoulMod_ModInitialize(
    const SoulMod_ModApi* api,
    SoulMod_ModHandle* mod) {
    const SoulMod_HookRegistration hook{
        sizeof(SoulMod_HookRegistration), "scr_example", 0, OnTargetCall, nullptr,
    };

    if (api == nullptr || api->abi_version != SOULMOD_MOD_API_ABI_VERSION || api->struct_size < SOULMOD_MOD_API_V1_SIZE) {
        return SOULMOD_RESULT_ABI_INCOMPATIBLE;
    }
    return api->register_before_hook(mod, &hook);
}
