// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options --check-prefixes "CHECK,AUTORTFM_ENABLED_CHECK"
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options --check-prefixes "CHECK,AUTORTFM_ENABLED_CHECK"
// RUN: clang++ %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options --check-prefixes "CHECK"
// RUN: clang++ %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options --check-prefixes "CHECK"

#include "AutoRTFM.h"

// CHECK: define dso_local void @FoldsAway
// CHECK: store i8 13
// CHECK-NEXT: ret void
// AUTORTFM_ENABLED_CHECK: define dso_local void @__RTFM.FoldsAway
// AUTORTFM_ENABLED_CHECK: void @autortfm_record_write
// AUTORTFM_ENABLED_CHECK-NEXT: store i8 42
// AUTORTFM_ENABLED_CHECK-NEXT: ret void
extern "C" void FoldsAway(char& X)
{
	if (AutoRTFM::IsClosed())
	{
		X = 42;
	}
	else
	{
		X = 13;
	}
}
