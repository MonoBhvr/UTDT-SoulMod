#pragma once

#include <stddef.h>
#include <stdint.h>

#if defined(_MSC_VER)
#define SOULMOD_MOD_API_CALL __cdecl
#else
#define SOULMOD_MOD_API_CALL
#endif

#if defined(__cplusplus)
#define SOULMOD_MOD_API_EXTERN extern "C"
#else
#define SOULMOD_MOD_API_EXTERN extern
#endif

#if defined(_WIN32)
#define SOULMOD_MOD_API_EXPORT SOULMOD_MOD_API_EXTERN __declspec(dllexport)
#else
#define SOULMOD_MOD_API_EXPORT SOULMOD_MOD_API_EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define SOULMOD_MOD_API_ABI_VERSION UINT32_C(1)

typedef struct SoulMod_ModHandle SoulMod_ModHandle;
typedef struct SoulMod_HookContext SoulMod_HookContext;

typedef int32_t SoulMod_Result;

#define SOULMOD_RESULT_OK INT32_C(0)
#define SOULMOD_RESULT_INVALID_ARGUMENT INT32_C(1)
#define SOULMOD_RESULT_ABI_INCOMPATIBLE INT32_C(2)
#define SOULMOD_RESULT_CONFLICT INT32_C(3)
#define SOULMOD_RESULT_CAPABILITY_UNAVAILABLE INT32_C(4)

typedef struct SoulMod_Version {
    uint32_t major;
    uint32_t minor;
    uint32_t patch;
    uint32_t revision;
} SoulMod_Version;

typedef struct SoulMod_StringReplacement {
    uint32_t struct_size;
    const char* original_utf8;
    const char* replacement_utf8;
} SoulMod_StringReplacement;

typedef void(SOULMOD_MOD_API_CALL* SoulMod_HookCallback)(
    SoulMod_HookContext* context,
    void* user_data);

typedef struct SoulMod_HookRegistration {
    uint32_t struct_size;
    const char* target_name_utf8;
    int32_t priority;
    SoulMod_HookCallback callback;
    void* user_data;
} SoulMod_HookRegistration;

typedef struct SoulMod_FontRegistration {
    uint32_t struct_size;
    const char* font_name_utf8;
    const char* asset_path_utf8;
    int32_t size;
    uint8_t bold;
    uint8_t italic;
    int32_t first_codepoint;
    int32_t last_codepoint;
} SoulMod_FontRegistration;

typedef struct SoulMod_FontRedirect {
    uint32_t struct_size;
    const char* target_font_name_utf8;
    const char* replacement_font_name_utf8;
} SoulMod_FontRedirect;

typedef SoulMod_Result(SOULMOD_MOD_API_CALL* SoulMod_RegisterStringReplacementFn)(
    SoulMod_ModHandle* mod,
    const SoulMod_StringReplacement* replacement);
typedef SoulMod_Result(SOULMOD_MOD_API_CALL* SoulMod_RegisterBeforeHookFn)(
    SoulMod_ModHandle* mod,
    const SoulMod_HookRegistration* registration);
typedef SoulMod_Result(SOULMOD_MOD_API_CALL* SoulMod_RegisterAfterHookFn)(
    SoulMod_ModHandle* mod,
    const SoulMod_HookRegistration* registration);
typedef SoulMod_Result(SOULMOD_MOD_API_CALL* SoulMod_RegisterReplaceHookFn)(
    SoulMod_ModHandle* mod,
    const SoulMod_HookRegistration* registration);
typedef SoulMod_Result(SOULMOD_MOD_API_CALL* SoulMod_RegisterFontFn)(
    SoulMod_ModHandle* mod,
    const SoulMod_FontRegistration* registration);
typedef SoulMod_Result(SOULMOD_MOD_API_CALL* SoulMod_RegisterFontRedirectFn)(
    SoulMod_ModHandle* mod,
    const SoulMod_FontRedirect* redirect);
typedef SoulMod_Result(SOULMOD_MOD_API_CALL* SoulMod_QueryVersionFn)(
    SoulMod_Version* out_version);

typedef struct SoulMod_ModApi {
    uint32_t abi_version;
    uint32_t struct_size;
    SoulMod_RegisterStringReplacementFn register_string_replacement;
    SoulMod_RegisterBeforeHookFn register_before_hook;
    SoulMod_RegisterAfterHookFn register_after_hook;
    SoulMod_RegisterReplaceHookFn register_replace_hook;
    SoulMod_RegisterFontFn register_font;
    SoulMod_RegisterFontRedirectFn register_font_redirect;
    SoulMod_QueryVersionFn get_runtime_version;
    SoulMod_QueryVersionFn get_engine_version;
} SoulMod_ModApi;

#define SOULMOD_MOD_API_V1_SIZE \
    (offsetof(SoulMod_ModApi, get_engine_version) + sizeof(SoulMod_QueryVersionFn))

typedef SoulMod_Result(SOULMOD_MOD_API_CALL* SoulMod_ModInitializeFn)(
    const SoulMod_ModApi* api,
    SoulMod_ModHandle* mod);

#ifdef __cplusplus
}
#endif
