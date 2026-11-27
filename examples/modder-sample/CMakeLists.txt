set(SOULMOD_MOD_API_INCLUDE_DIR "${CMAKE_CURRENT_LIST_DIR}/../../runtime/SoulMod.Runtime/include")

add_library(SoulModModApiCSample OBJECT c_mod.c)
target_include_directories(SoulModModApiCSample PRIVATE "${SOULMOD_MOD_API_INCLUDE_DIR}")

add_library(SoulModModApiCppSample OBJECT cpp_mod.cpp)
target_include_directories(SoulModModApiCppSample PRIVATE "${SOULMOD_MOD_API_INCLUDE_DIR}")

try_compile(
    SOULMOD_MOD_API_INCOMPATIBLE_ABI_REJECTED
    "${CMAKE_CURRENT_BINARY_DIR}/abi-version-guard"
    SOURCES "${CMAKE_CURRENT_LIST_DIR}/c_mod.c"
    CMAKE_FLAGS "-DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY"
    COMPILE_DEFINITIONS "-I${SOULMOD_MOD_API_INCLUDE_DIR}"
                        "SOULMOD_SAMPLE_REQUIRED_ABI_VERSION=2"
    OUTPUT_VARIABLE SOULMOD_MOD_API_INCOMPATIBLE_ABI_OUTPUT
)
if(SOULMOD_MOD_API_INCOMPATIBLE_ABI_REJECTED)
    message(FATAL_ERROR "SoulMod mod API ABI mismatch sample compiled unexpectedly.")
endif()
