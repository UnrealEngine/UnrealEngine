// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -g -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -g -o - %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM/Defines.h"

// CHECK: CompileErrorOpenVariadic.cpp:[[# @LINE + 2]]: AUTORTFM_OPEN cannot be used with with variadic functions
AUTORTFM_OPEN int TestA(int a, ...)
{
	return 0;
}

// AUTORTFM_OPEN_NO_SANITIZE expands to AUTORTFM_OPEN + autortfm_no_sanitize,
// so the diagnostic refers to AUTORTFM_OPEN (the mode portion of the macro).
// CHECK: CompileErrorOpenVariadic.cpp:[[# @LINE + 2]]: AUTORTFM_OPEN cannot be used with with variadic functions
AUTORTFM_OPEN_NO_SANITIZE int TestB(int a, ...)
{
	return 0;
}
