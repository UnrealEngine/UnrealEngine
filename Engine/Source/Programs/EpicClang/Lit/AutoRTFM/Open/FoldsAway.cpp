// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

// CHECK-LABEL: define dso_local void @OpenFoldsAway
// CHECK:       store i8 42
// CHECK-NEXT:  ret void

// CHECK-LABEL: define dso_local void @__RTFM.OpenFoldsAway
// The closed variant of autortfm_open is looked up, through the lookup wrapper or
// through its cache where the wrapper has been inlined.
// CHECK:       {{call preserve_mostcc ptr @"__RTFM.\$lookup.autortfm_open"\(\)|load ptr, ptr @"__RTFM.\$cached_var.autortfm_open"}}
extern "C" void OpenFoldsAway(char& X)
{
	AutoRTFM::Open([&]
	{
		X = 42;
	});
}
