# Copyright Epic Games, Inc. All Rights Reserved.
#
# NNELiteRTCxx -- static library wrapping LiteRT v2.1.5's consumer-link helpers.
# Driven by BuildForUE/{Windows,Android}/BuildFor*.bat via the engine's BuildCMakeLib
# UAT command; produces NNELiteRTCxx.lib / libNNELiteRTCxx.a for NNERuntimeLiteRT to
# static-link via PublicAdditionalLibraries.
#
# Layout: this file lives at <ModuleDir>/<version>/; the .cc source tree stays at
# <ModuleDir>/litert/ (one level up, shared across versions), referenced as `../litert/...`.
#
# The 12 sources below are the v2.1.5 litert_cc_sdk_srcs.txt manifest (all C-side plus
# litert_toml_parser.cc). Upstream made the litert::* C++ wrappers header-only in v2.1.5,
# so the old litert/cc/**/*.cc subtree and its source patches are gone.
#
# Sibling include paths come in as absolute -D flags (relative paths break under
# BuildCMakeLib's subst MAX_PATH workaround):
#   -DABSL_INCLUDE_DIR=<NNELiteRTAbseil/<absl-version>/include>
#   -DNNELITERT_INCLUDE_DIR=<NNERuntimeLiteRT/Source/ThirdParty/NNELiteRT/Internal>

cmake_minimum_required(VERSION 3.20)
project(NNELiteRTCxx CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Match the consumer's CRT (UE editor targets default to /MD = MultiThreadedDLL).
# Mismatch here surfaces as LNK4098 + std-container ABI breakage at consumer link.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")

if(NOT DEFINED ABSL_INCLUDE_DIR)
    message(FATAL_ERROR "ABSL_INCLUDE_DIR must be passed via -DABSL_INCLUDE_DIR=<path>")
endif()
if(NOT DEFINED NNELITERT_INCLUDE_DIR)
    message(FATAL_ERROR "NNELITERT_INCLUDE_DIR must be passed via -DNNELITERT_INCLUDE_DIR=<path>")
endif()

set(NNELITERTCXX_SOURCES
    # Layout / logging consumer-link helpers (referenced by header-only wrappers).
    ../litert/c/litert_layout.cc
    ../litert/c/internal/litert_logging.cc

    # Per-backend C-API option setters (consumed by inline litert::*Options accessors).
    ../litert/c/options/litert_compiler_options.cc
    ../litert/c/options/litert_cpu_options.cc
    ../litert/c/options/litert_google_tensor_options.cc
    ../litert/c/options/litert_gpu_options.cc
    ../litert/c/options/litert_intel_openvino_options.cc
    ../litert/c/options/litert_mediatek_options.cc
    ../litert/c/options/litert_qualcomm_options.cc
    ../litert/c/options/litert_runtime_options.cc
    ../litert/c/options/litert_samsung_options.cc

    # Core TOML parser used by opaque options.
    ../litert/core/litert_toml_parser.cc
)

add_library(NNELiteRTCxx STATIC ${NNELITERTCXX_SOURCES})

target_include_directories(NNELiteRTCxx PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/..         # module root -- litert/c/, litert/cc/ headers reference each other from here
    ${ABSL_INCLUDE_DIR}                    # absl/, with the lts_litert_2_1_4 inline namespace tag
    ${NNELITERT_INCLUDE_DIR}               # litert/c/internal/litert_runtime_c_api.h (the dispatch struct header)
)

if(WIN32)
    # windows.h hygiene -- gated on WIN32 (the platform), not MSVC, so it also covers
    # clang-cl: NOMINMAX keeps its max-macro from clobbering std::max in
    # litert_tensor_buffer_requirements.h; WIN32_LEAN_AND_MEAN trims the windows.h include.
    target_compile_definitions(NNELiteRTCxx PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

# Vendored upstream sources trip compiler warnings at default levels.
# Silence the known-noisy ones rather than fork the upstream code.
if(MSVC)
    target_compile_options(NNELiteRTCxx PRIVATE
        /W3
        /wd4068        # unknown pragma (upstream #pragma clang diagnostic)
        /wd4099        # class/struct tag mismatch on opaque *T handles (C fwd-decl vs C++ def)
        /wd4127        # conditional expression is constant
        /wd4244        # conversion, possible loss of data
        /wd4267        # size_t to smaller int
        /wd4702        # unreachable code (absl::raw_hash_set, absl::container_memory)
        /wd4715        # not all control paths return a value (litert_macros)
        /wd4996        # deprecated overloads in litert::Error / absl
    )
else()
    # Clang/GCC (e.g. Android NDK): the non-MSVC analogue of /wd4996 -- upstream
    # litert/cc headers call their own deprecated litert::Error overload.
    target_compile_options(NNELiteRTCxx PRIVATE -Wno-deprecated-declarations)
endif()
