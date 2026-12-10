// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

// CHECK:     @_ZL23InternalLinkageFunctionv
// CHECK-NOT: @__RTFM._ZL23InternalLinkageFunctionv
static void InternalLinkageFunction()
{
}

extern "C" void Caller()
{
	AutoRTFM::Open(InternalLinkageFunction);
}
