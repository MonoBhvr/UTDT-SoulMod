# Modder C API

`SoulMod/ModApi.hpp` is the public C ABI for native mod DLLs. It is usable from C
and C++ and deliberately does not expose runtime manager classes, GameMaker
values, fixed addresses, or implementation-specific hooks.

This API describes the supported native mod registration boundary. It does not
make the launcher a deployment mechanism: the current launcher can prepare an
execution copy, but fails closed with `RuntimeDeploymentUnavailable` until a
safe Aurie managed-copy deployment adapter exists. See the [package capability
status](mod-format.md#runtime-capability-registry) for supported and deferred
operation kinds.

## Compatibility

The current ABI is `SOULMOD_MOD_API_ABI_VERSION == 1`. A mod exports one entry
point with the `SoulMod_ModInitializeFn` signature. A compatible host invokes it
with an opaque `SoulMod_ModHandle` and a `SoulMod_ModApi` function table.

At the start of initialization, require both:

```c
api->abi_version == SOULMOD_MOD_API_ABI_VERSION
api->struct_size >= SOULMOD_MOD_API_V1_SIZE
```

Return `SOULMOD_RESULT_ABI_INCOMPATIBLE` when either condition fails. Every
request structure starts with `struct_size`; set it to `sizeof(the_structure)`.
Future ABI versions can append fields while preserving the v1 prefix.

`SoulMod_Version` carries four unsigned numeric components. `get_runtime_version`
returns the SoulMod runtime version. `get_engine_version` returns the detected
GameMaker engine version when available, otherwise
`SOULMOD_RESULT_CAPABILITY_UNAVAILABLE`.

## Registration Operations

All text and paths passed to the API are NUL-terminated UTF-8 strings. The
host copies registration data during the call; callers retain ownership of their
string storage and `user_data`.

| Function | Request | Effect |
| --- | --- | --- |
| `register_string_replacement` | `SoulMod_StringReplacement` | Maps an original string to its replacement. Conflicting ownership returns `SOULMOD_RESULT_CONFLICT`. |
| `register_before_hook` | `SoulMod_HookRegistration` | Runs the callback before a named GML/builtin target. |
| `register_after_hook` | `SoulMod_HookRegistration` | Runs the callback after a named GML/builtin target. |
| `register_replace_hook` | `SoulMod_HookRegistration` | Replaces a named target; only one replace hook may own a target. |
| `register_font` | `SoulMod_FontRegistration` | Registers a virtual font by name, asset path, and rendering range. |
| `register_font_redirect` | `SoulMod_FontRedirect` | Redirects a named game font to a registered font name. |

Hook callbacks receive only opaque `SoulMod_HookContext`. They must not assume a
GameMaker layout or retain the context after the callback returns. Before/after
hooks are ordered by ascending `priority`; a replace hook short-circuits the
original target.

Registrations are owned by the supplied mod handle. They apply for the current
runtime process and are removed when the host unloads that mod. This API does not
promise hot reload or hot swap support: update a mod by restarting the game.

## Minimal Mod

The checked-in compile-only example is
[`examples/modder-sample/c_mod.c`](../examples/modder-sample/c_mod.c). Build it
as a 64-bit DLL/object with the runtime include directory on the include path:

```c
#include <SoulMod/ModApi.hpp>

static void SOULMOD_MOD_API_CALL OnTargetCall(SoulMod_HookContext* context, void* user_data) {
    (void)context;
    (void)user_data;
}

SOULMOD_MOD_API_EXPORT SoulMod_Result SOULMOD_MOD_API_CALL SoulMod_ModInitialize(
    const SoulMod_ModApi* api,
    SoulMod_ModHandle* mod) {
    SoulMod_HookRegistration hook = {
        sizeof(SoulMod_HookRegistration), "scr_example", 0, OnTargetCall, 0,
    };

    if (api == 0 || api->abi_version != SOULMOD_MOD_API_ABI_VERSION || api->struct_size < SOULMOD_MOD_API_V1_SIZE) {
        return SOULMOD_RESULT_ABI_INCOMPATIBLE;
    }
    return api->register_before_hook(mod, &hook);
}
```

The runtime CMake configuration builds `c_mod.c` and `cpp_mod.cpp` as x64
compile-only object targets. It also tries the C example with an intentionally
incorrect ABI version and requires its preprocessor guard to fail.
