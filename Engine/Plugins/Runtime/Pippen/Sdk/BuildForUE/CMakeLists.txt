# Copyright Epic Games, Inc. All Rights Reserved.
#
# BuildForUE build of the Pippen SDK. Driven by the BuildCMakeLib UAT command
# via the platform scripts in the subdirectories next to this file, e.g.:
#
#     BuildForUE/Windows/BuildForWindows.bat
#     BuildForUE/Android/BuildForAndroid.bat
#     BuildForUE/Unix/BuildForUnix.bat
#     BuildForUE/Mac/BuildForMac.command
#     BuildForUE/IOS/BuildForIOS.command
#
# Unlike the standalone dev build (../CMakeLists.txt), this builds ONLY the
# ship-side pippen_apply STATIC library:
#
#   - pippen_generate needs the CDC patcher C sources (hash_delta.c, ...)
#     which are not part of this source drop.
#   - The CLI / test harness targets need vendor libraries (rad_tm, static
#     OpenSSL) that do not exist in the UE tree.
#
# Because pippen_apply is a static library there is no link step here: all
# dependencies are consumed as HEADERS ONLY, which is what makes this build
# fully platform-generic. The consumer (Pippen.Build.cs) supplies libcrypto
# and Oodle at final link time via the engine's OpenSSL/OodleDataCompression
# modules.
#
# Telemetry (rad_tm) is compiled as the no-op stub on every platform: the UE
# tree carries no rad_tm library drop, and a static library must not depend
# on one at final link. See ../external/tm_stub/rad_tm.h.

cmake_minimum_required(VERSION 3.15)
project(Pippen LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# No C++20 modules anywhere in the SDK. Newer CMake + Ninja otherwise runs a
# clang-scan-deps dependency scan that console toolchains don't ship.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

# Match the engine's CRT choice on MSVC (release dynamic CRT) for every
# configuration, and build position-independent code everywhere so the
# archive can be linked into shared objects on POSIX platforms.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

set(PIPPEN_ROOT "${CMAKE_CURRENT_LIST_DIR}/..")
get_filename_component(PIPPEN_ROOT "${PIPPEN_ROOT}" ABSOLUTE)

# This file lives at <UE>/Engine/Plugins/Runtime/Pippen/Sdk/BuildForUE, so the
# engine directory is derivable from our own location -- no configuration
# required and no absolute paths.
get_filename_component(PIPPEN_UE_ENGINE_DIR "${CMAKE_CURRENT_LIST_DIR}/../../../../.." ABSOLUTE)

# -----------------------------------------------------------------------------
# OpenSSL headers (platform-specific opensslconf.h flavors)
#
# Console builds (NDA platform extensions) pre-set PIPPEN_OPENSSL_INCLUDE in
# their wrapper CMakeLists under Engine/Platforms/<Platform>/Plugins/Runtime/
# Pippen/Sdk/BuildForUE before including this file, pointing at the platform
# extension's own OpenSSL drop; the selection below only runs when nothing
# was pre-set.
# -----------------------------------------------------------------------------
set(PIPPEN_OPENSSL_VERSION "1.1.1t" CACHE STRING
	"OpenSSL version folder under Engine/Source/ThirdParty/OpenSSL")
set(PIPPEN_OPENSSL_INCLUDE_ROOT
	"${PIPPEN_UE_ENGINE_DIR}/Source/ThirdParty/OpenSSL/${PIPPEN_OPENSSL_VERSION}/include")

if(DEFINED PIPPEN_OPENSSL_INCLUDE)
	# Pre-selected by a platform wrapper -- use as-is.
elseif(ANDROID)
	set(PIPPEN_OPENSSL_INCLUDE "${PIPPEN_OPENSSL_INCLUDE_ROOT}/Android")
elseif(APPLE)
	# The UE tree has no dedicated iOS flavor; the Mac set is the correct
	# arm64-Darwin configuration for both Mac and iOS.
	set(PIPPEN_OPENSSL_INCLUDE "${PIPPEN_OPENSSL_INCLUDE_ROOT}/Mac")
elseif(WIN32)
	if(CMAKE_GENERATOR_PLATFORM STREQUAL "ARM64")
		set(PIPPEN_OPENSSL_INCLUDE "${PIPPEN_OPENSSL_INCLUDE_ROOT}/WinArm64")
	else()
		# The Win64 flavor has an extra toolchain level (matches OpenSSL.Build.cs).
		set(PIPPEN_OPENSSL_INCLUDE "${PIPPEN_OPENSSL_INCLUDE_ROOT}/Win64/VS2015")
	endif()
else()
	set(PIPPEN_OPENSSL_INCLUDE "${PIPPEN_OPENSSL_INCLUDE_ROOT}/Unix")
endif()

if(NOT EXISTS "${PIPPEN_OPENSSL_INCLUDE}/openssl/evp.h")
	message(FATAL_ERROR "OpenSSL headers not found at ${PIPPEN_OPENSSL_INCLUDE}")
endif()

# -----------------------------------------------------------------------------
# Oodle headers -- version parsed from UE's OodleDataCompression.Build.cs so
# this build always tracks the exact SDK the engine ships.
# -----------------------------------------------------------------------------
set(_PIPPEN_OODLE_BUILD_CS
	"${PIPPEN_UE_ENGINE_DIR}/Source/Runtime/OodleDataCompression/OodleDataCompression.Build.cs")
set(_PIPPEN_OODLE_PARSED "")
if(EXISTS "${_PIPPEN_OODLE_BUILD_CS}")
	file(READ "${_PIPPEN_OODLE_BUILD_CS}" _PIPPEN_OODLE_BUILD_CS_TEXT)
	string(REGEX MATCH "OodleVersion[^\"]*\"([0-9]+\\.[0-9]+\\.[0-9]+)\""
		_PIPPEN_OODLE_UNUSED "${_PIPPEN_OODLE_BUILD_CS_TEXT}")
	if(CMAKE_MATCH_1)
		set(_PIPPEN_OODLE_PARSED "${CMAKE_MATCH_1}")
	endif()
endif()
if(NOT _PIPPEN_OODLE_PARSED)
	set(_PIPPEN_OODLE_PARSED "2.9.16")
endif()
set(PIPPEN_OODLE_SDK_VERSION "${_PIPPEN_OODLE_PARSED}" CACHE STRING
	"Oodle SDK version under Engine/Source/Runtime/OodleDataCompression/Sdks")

set(PIPPEN_OODLE_INCLUDE
	"${PIPPEN_UE_ENGINE_DIR}/Source/Runtime/OodleDataCompression/Sdks/${PIPPEN_OODLE_SDK_VERSION}/include")
if(NOT EXISTS "${PIPPEN_OODLE_INCLUDE}/oodle2.h")
	message(FATAL_ERROR "Oodle headers not found at ${PIPPEN_OODLE_INCLUDE}")
endif()
message(STATUS "Pippen: using UE Oodle ${PIPPEN_OODLE_SDK_VERSION}")

# -----------------------------------------------------------------------------
# Single-header dependencies. tm_stub ships with the source drop (external/);
# stb_sprintf and xxhash come from the engine ThirdParty tree, not vendored.
# -----------------------------------------------------------------------------
set(PIPPEN_TM_STUB_DIR "${PIPPEN_ROOT}/external/tm_stub")
set(PIPPEN_STB_DIR     "${PIPPEN_UE_ENGINE_DIR}/Source/ThirdParty/stb_sprintf")
set(PIPPEN_XXHASH_DIR  "${PIPPEN_UE_ENGINE_DIR}/Source/ThirdParty/xxhash")

if(CMAKE_BUILD_TYPE STREQUAL "Debug")
	add_definitions(-D_DEBUG=1)
else()
	add_definitions(-DNDEBUG=1)
endif()

# -----------------------------------------------------------------------------
# pippen_apply (the only target of the UE build)
# -----------------------------------------------------------------------------
add_library(pippen_apply STATIC
	"${PIPPEN_ROOT}/src/PippenApply.cpp"
)

target_include_directories(pippen_apply PRIVATE
	"${PIPPEN_ROOT}/include"
	"${PIPPEN_ROOT}/src"
	"${PIPPEN_OPENSSL_INCLUDE}"
	"${PIPPEN_OODLE_INCLUDE}"
	"${PIPPEN_TM_STUB_DIR}"
	"${PIPPEN_STB_DIR}"
	"${PIPPEN_XXHASH_DIR}"
)

# pippen_apply uses no C++ exceptions and no RTTI; stripping them removes the
# unwind machinery clang otherwise emits. MSVC manages these via its own
# defaults and does not emit the symbols this removes.
target_compile_options(pippen_apply PRIVATE
	$<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-fno-exceptions;-fno-rtti>)

# MSVC: generate debug info even in Release so a pippen_apply.pdb ships next
# to the archive (CMake only adds /Zi for Debug/RelWithDebInfo by default).
target_compile_options(pippen_apply PRIVATE
	$<$<CXX_COMPILER_ID:MSVC>:/Zi>)

# Pin the on-disk name regardless of toolchain:
#   pippen_apply.lib on Windows and the MSVC-based Xbox toolchains (whose
#   CMAKE_SYSTEM_NAME is XSX/XB1, so WIN32 alone is not enough),
#   libpippen_apply.a elsewhere.
if(WIN32 OR MSVC)
	set_target_properties(pippen_apply PROPERTIES
		OUTPUT_NAME "pippen_apply"
		PREFIX      ""
		SUFFIX      ".lib"
	)
else()
	set_target_properties(pippen_apply PROPERTIES
		OUTPUT_NAME "pippen_apply"
		PREFIX      "lib"
		SUFFIX      ".a"
	)
endif()

# MSVC: place the compiler PDB next to the archive so it is captured alongside
# the .lib (multi-config generators append the per-config subdirectory, same
# as they do for the archive itself).
if(MSVC)
	set_target_properties(pippen_apply PROPERTIES
		COMPILE_PDB_NAME             "pippen_apply"
		COMPILE_PDB_OUTPUT_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
	)
endif()
