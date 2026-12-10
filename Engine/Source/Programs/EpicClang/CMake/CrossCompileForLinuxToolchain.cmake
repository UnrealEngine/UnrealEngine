# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

set(CMAKE_CROSSCOMPILING TRUE)
set(CMAKE_SYSTEM_NAME Linux)

# Recover the inputs from the environment when they arrive empty.
#
# compiler-rt's libFuzzer configures a private libc++ as a nested
# ExternalProject (add_custom_libcxx in AddCompilerRT.cmake). That child cmake
# inherits CMAKE_TOOLCHAIN_FILE but none of the -D definitions this file needs,
# so CMAKE_C_COMPILER resolves to the literal "/bin/clang.exe". It does inherit
# the environment, which build.go populates alongside the -D arguments.
foreach(epic_var CAREFULLY_REDIST_DIR BOOTSTRAP_INSTALL_DIR EPIC_CLANG_ARCH
                 EPIC_CLANG_PROJECT_ROOT EPIC_CLANG_SDK_ROOT)
	if("${${epic_var}}" STREQUAL "")
		set(${epic_var} "$ENV{EPIC_TOOLCHAIN_${epic_var}}")
	endif()
endforeach()

# try_compile(), which CMake runs during ABI detection, configures a scratch
# project in a fresh process that re-includes this file without the outer -D
# arguments. This list is the documented way to forward what it needs. The
# forwarding has to be explicit because the check below is fatal, and would
# reject the scratch project before it reached the inherited compiler.
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES
	CAREFULLY_REDIST_DIR
	BOOTSTRAP_INSTALL_DIR
	EPIC_CLANG_ARCH
	EPIC_CLANG_PROJECT_ROOT
	EPIC_CLANG_SDK_ROOT)

# Fail loudly rather than composing a nonsense compiler path. A toolchain that
# silently builds for the wrong target, or against no sysroot, is worse than one
# that refuses to configure.
foreach(epic_var CAREFULLY_REDIST_DIR BOOTSTRAP_INSTALL_DIR EPIC_CLANG_ARCH)
	if("${${epic_var}}" STREQUAL "")
		message(FATAL_ERROR
			"${epic_var} is empty. Pass -D${epic_var}=... or set the environment "
			"variable EPIC_TOOLCHAIN_${epic_var}. If this fired inside a nested "
			"ExternalProject, build.go is not exporting the fallback environment.")
	endif()
endforeach()

# CAREFULLY_REDIST_DIR receives a sysroot directory rather than a published
# toolchain bundle. The name is kept for the callers that already pass it.
file(TO_CMAKE_PATH "${CAREFULLY_REDIST_DIR}" CAREFULLY_REDIST_DIR)
file(TO_CMAKE_PATH "${BOOTSTRAP_INSTALL_DIR}" BOOTSTRAP_INSTALL_DIR)

set(SYSROOT ${CAREFULLY_REDIST_DIR}/${EPIC_CLANG_ARCH} CACHE STRING "" FORCE)

set(CMAKE_C_COMPILER ${BOOTSTRAP_INSTALL_DIR}/bin/clang.exe CACHE STRING "" FORCE)
set(CMAKE_CXX_COMPILER ${BOOTSTRAP_INSTALL_DIR}/bin/clang++.exe CACHE STRING "" FORCE)
set(CMAKE_LINKER ${BOOTSTRAP_INSTALL_DIR}/bin/lld.exe CACHE STRING "" FORCE)
set(CMAKE_AR ${BOOTSTRAP_INSTALL_DIR}/bin/llvm-ar.exe CACHE STRING "" FORCE)
set(CMAKE_NM ${BOOTSTRAP_INSTALL_DIR}/bin/llvm-nm.exe CACHE STRING "" FORCE)
set(CMAKE_RANLIB ${BOOTSTRAP_INSTALL_DIR}/bin/llvm-ranlib.exe CACHE STRING "" FORCE)
set(CMAKE_RC_COMPILER ${BOOTSTRAP_INSTALL_DIR}/bin/llvm-rc.exe CACHE STRING "" FORCE)

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# specify the cross compiler
set(CMAKE_C_COMPILER_TARGET ${EPIC_CLANG_ARCH} CACHE STRING "" FORCE)
set(CMAKE_CXX_COMPILER_TARGET ${EPIC_CLANG_ARCH} CACHE STRING "" FORCE)
set(CMAKE_ASM_COMPILER_TARGET ${EPIC_CLANG_ARCH} CACHE STRING "" FORCE)

set(EPIC_CLANG_ARCH_FLAGS "-target ${EPIC_CLANG_ARCH} --sysroot=\"${SYSROOT}\" -D__STDC_LIMIT_MACROS=1 -D__STDC_CONSTANT_MACROS=1 -D__STDC_FORMAT_MACROS=1 -DAT_HWCAP2=26 -DHWCAP_CRC32=128")

# Reproducible builds: strip absolute paths from __FILE__ and debug info.
if(DEFINED EPIC_CLANG_PROJECT_ROOT AND NOT "${EPIC_CLANG_PROJECT_ROOT}" STREQUAL "")
  string(APPEND EPIC_CLANG_ARCH_FLAGS " -ffile-prefix-map=${EPIC_CLANG_PROJECT_ROOT}/=")
endif()
if(DEFINED EPIC_CLANG_SDK_ROOT AND NOT "${EPIC_CLANG_SDK_ROOT}" STREQUAL "")
  string(APPEND EPIC_CLANG_ARCH_FLAGS " -ffile-prefix-map=${EPIC_CLANG_SDK_ROOT}/=sdk/")
endif()

# Append to the caller's flags rather than replacing them. The nested libc++
# build passes hermetic-static and exceptions-off settings that keep libFuzzer's
# private STL from colliding with the user's, and FORCE would discard them.
#
# The incoming value is captured once into an INTERNAL cache entry, so that
# re-configuring an existing build tree does not append the flags again.
foreach(epic_lang C CXX ASM)
	if(NOT DEFINED EPIC_TOOLCHAIN_BASE_${epic_lang}_FLAGS)
		set(EPIC_TOOLCHAIN_BASE_${epic_lang}_FLAGS "${CMAKE_${epic_lang}_FLAGS}"
			CACHE INTERNAL "caller-supplied ${epic_lang} flags, captured before ours are added")
	endif()
	set(CMAKE_${epic_lang}_FLAGS "${EPIC_TOOLCHAIN_BASE_${epic_lang}_FLAGS} ${EPIC_CLANG_ARCH_FLAGS}"
		CACHE STRING "" FORCE)
endforeach()
set(CMAKE_EXE_LINKER_FLAGS "-L${CAREFULLY_REDIST_DIR}/${EPIC_CLANG_ARCH}/lib64 ${EPIC_CLANG_ARCH_FLAGS} -fuse-ld=lld -ldl -lrt" CACHE STRING "" FORCE)
set(CMAKE_SHARED_LINKER_FLAGS "-L${CAREFULLY_REDIST_DIR}/${EPIC_CLANG_ARCH}/lib64 ${EPIC_CLANG_ARCH_FLAGS} -fuse-ld=lld -ldl -lrt" CACHE STRING "" FORCE)
set(CMAKE_MODULE_LINKER_FLAGS "-fuse-ld=lld" CACHE STRING "" FORCE)
