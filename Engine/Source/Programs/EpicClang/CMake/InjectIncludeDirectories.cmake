# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

list(APPEND CMAKE_MODULE_PATH "${EPIC_CLANG_DIR}/CMake")

# Run llvm-rc directly instead of "cmake -E cmake_llvm_rc", which captures the
# preprocessor's stdout into <OBJECT>.pp. UBA strips the cmd.exe wrapper and
# drops that redirection, leaving .pp empty and the .res without FileVersion.
if(CMAKE_RC_COMPILE_OBJECT MATCHES "cmake_llvm_rc")
	set(CMAKE_RC_COMPILE_OBJECT "<CMAKE_RC_COMPILER> <DEFINES> -I <SOURCE_DIR> <INCLUDES> <FLAGS> /fo<OBJECT> <SOURCE>")
	set(CMAKE_DEPFILE_FLAGS_RC "")
	set(CMAKE_NINJA_DEP_TYPE_RC "")
endif()
