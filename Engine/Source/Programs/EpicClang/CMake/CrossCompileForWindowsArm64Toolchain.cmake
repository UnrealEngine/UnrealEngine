# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# Toolchain file for cross-building the Windows arm64 host compiler from the
# Windows x64 bootstrap. It sets only the cross-compilation machinery: the
# system name and processor, the aarch64-pc-windows-msvc compiler target, and
# the find-root modes. The reproducibility, runtime-library and arm64
# import-library flags are supplied by build.go through CMAKE_*_FLAGS and the
# linker flags so they stay shared with the native x64 build.

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR ARM64)
set(CMAKE_CROSSCOMPILING TRUE)

# The compiler and linker are the x64 bootstrap clang-cl / lld-link, set by
# build.go via -DCMAKE_C_COMPILER etc. They emit arm64 code by targeting the
# aarch64-pc-windows-msvc triple.
set(CMAKE_C_COMPILER_TARGET aarch64-pc-windows-msvc CACHE STRING "" FORCE)
set(CMAKE_CXX_COMPILER_TARGET aarch64-pc-windows-msvc CACHE STRING "" FORCE)
set(CMAKE_ASM_COMPILER_TARGET aarch64-pc-windows-msvc CACHE STRING "" FORCE)

# NOTE: do not set CMAKE_TRY_COMPILE_TARGET_TYPE to STATIC_LIBRARY here. LLVM's
# configure probes for optional runtime symbols (__chkstk, __divdi3, __main, ...
# in check_symbol_exists) and only references them from DynamicLibrary.cpp when
# the probe reports them present. A compile-only probe never links, so every
# symbol is falsely reported as available and the arm64 clang/lld link then fails
# with "undefined symbol: __divdi3" etc. The arm64 import libraries are supplied
# on the link line (see build.go), so the probes can and must actually link.

# Host build tools (tblgen, etc.) run on the x64 build machine, so they are
# found on the host; libraries, headers and packages come from the arm64
# import libraries and system includes supplied on the command line.
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
