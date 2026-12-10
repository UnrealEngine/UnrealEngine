// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options

// Only enabled functions get a flag. A disabled function has no closed variant
// to run, and an open or internal one runs its unmodified body with the
// transaction suspended, so neither can be covered in the sense measured here.

#include "AutoRTFM.h"

// CHECK: @"__RTFM.$covered.Enabled" =
extern "C" void Enabled(int* P)
{
	*P = 1;
}

// CHECK-NOT: @"__RTFM.$covered.Disabled"
extern "C" AUTORTFM_DISABLE void Disabled(int* P)
{
	*P = 2;
}

// CHECK-NOT: @"__RTFM.$covered.Opened"
extern "C" AUTORTFM_OPEN void Opened(int* P)
{
	*P = 3;
}

// Internal mode has no AUTORTFM_ macro of its own, so spell the attribute
// directly to cover the remaining mode.
// CHECK-NOT: @"__RTFM.$covered.Internal"
extern "C" [[clang::autortfm(autortfm_mode_internal)]] void Internal(int* P)
{
	*P = 4;
}

// Only functions someone wrote get a flag. Compiler-generated ones do not, so no
// flag ever describes a `__RTFM.` name.
// CHECK-NOT: @"__RTFM.$covered.__RTFM.
