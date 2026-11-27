#include <SoulMod/ModApi.hpp>

#ifndef SOULMOD_SAMPLE_REQUIRED_ABI_VERSION
#define SOULMOD_SAMPLE_REQUIRED_ABI_VERSION SOULMOD_MOD_API_ABI_VERSION
#endif

#if SOULMOD_SAMPLE_REQUIRED_ABI_VERSION != SOULMOD_MOD_API_ABI_VERSION
#error "SoulMod mod API ABI version mismatch"
#endif

static void SOULMOD_MOD_API_CALL OnTargetCall(SoulMod_HookContext* context, void* user_data) {
    (void)context;
    (void)user_data;
}

SOULMOD_MOD_API_EXPORT SoulMod_Result SOULMOD_MOD_API_CALL SoulMod_ModInitialize(
    const SoulMod_ModApi* api,
    SoulMod_ModHandle* mod) {
    SoulMod_StringReplacement replacement = {
        sizeof(SoulMod_StringReplacement),
        "Hello",
        "Annyeong",
    };
    SoulMod_HookRegistration hook = {
        sizeof(SoulMod_HookRegistration),
        "scr_example",
        0,
        OnTargetCall,
        0,
    };
    SoulMod_FontRegistration font = {
        sizeof(SoulMod_FontRegistration),
        "sample_font",
        "fonts/sample.ttf",
        16,
        0,
        0,
        32,
        55203,
    };
    SoulMod_FontRedirect redirect = {
        sizeof(SoulMod_FontRedirect),
        "fnt_default",
        "sample_font",
    };
    SoulMod_Version runtime_version;
    SoulMod_Version engine_version;

    if (api == 0 || api->abi_version != SOULMOD_MOD_API_ABI_VERSION || api->struct_size < SOULMOD_MOD_API_V1_SIZE) {
        return SOULMOD_RESULT_ABI_INCOMPATIBLE;
    }
    if (api->register_string_replacement(mod, &replacement) != SOULMOD_RESULT_OK) return SOULMOD_RESULT_CONFLICT;
    if (api->register_before_hook(mod, &hook) != SOULMOD_RESULT_OK) return SOULMOD_RESULT_CAPABILITY_UNAVAILABLE;
    if (api->register_after_hook(mod, &hook) != SOULMOD_RESULT_OK) return SOULMOD_RESULT_CAPABILITY_UNAVAILABLE;
    if (api->register_replace_hook(mod, &hook) != SOULMOD_RESULT_OK) return SOULMOD_RESULT_CONFLICT;
    if (api->register_font(mod, &font) != SOULMOD_RESULT_OK) return SOULMOD_RESULT_CAPABILITY_UNAVAILABLE;
    if (api->register_font_redirect(mod, &redirect) != SOULMOD_RESULT_OK) return SOULMOD_RESULT_CAPABILITY_UNAVAILABLE;
    if (api->get_runtime_version(&runtime_version) != SOULMOD_RESULT_OK) return SOULMOD_RESULT_CAPABILITY_UNAVAILABLE;
    return api->get_engine_version(&engine_version);
}
