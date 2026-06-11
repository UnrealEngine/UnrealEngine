# Copyright Epic Games, Inc. All Rights Reserved.

# This CMake script is used to inject additional include directories into the
# LLVM build, to aid our ability to patch in our AutoRTFM passes.

if(NOT DEFINED EPIC_CLANG_PROJECT_ROOT)
	message(FATAL_ERROR "The CMake define 'EPIC_CLANG_PROJECT_ROOT' was not set!")
endif()
if(NOT DEFINED EPIC_CLANG_DIR)
	message(FATAL_ERROR "The CMake define 'EPIC_CLANG_DIR' was not set!")
endif()

include_directories("${EPIC_CLANG_PROJECT_ROOT}/Engine/Source/Runtime/AutoRTFM/Public" "${EPIC_CLANG_DIR}/Source")

# Define LLVM_HAS_AUTORTFM so that shared sources (e.g. CustomMemoryInstrumentation.cpp)
# can conditionally use AutoRTFM attributes that only exist in the EpicClang build.
add_compile_definitions(LLVM_HAS_AUTORTFM)

# EpicTSAN: Reference CustomMemoryInstrumentation from UnrealInstrumentation.
# The path is added to include_directories so the redirect header in the LLVM
# source tree (added by the EpicTSAN patch) can find the real header.
set(EPIC_TSAN_DIR "${EPIC_CLANG_PROJECT_ROOT}/Engine/Programs/UnrealInstrumentation/Compiler"
	CACHE PATH "" FORCE)
include_directories("${EPIC_TSAN_DIR}")

list(APPEND CMAKE_MODULE_PATH "${EPIC_CLANG_DIR}/CMake")
