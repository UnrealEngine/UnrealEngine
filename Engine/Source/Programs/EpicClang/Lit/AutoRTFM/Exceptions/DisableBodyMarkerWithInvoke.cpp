// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that disable-mode functions with existing InvokeInsts (from
// Clang's EH for throw expressions or try/catch) have balanced mode
// stacks. The body marker begin_mode(1) must have end_mode(1) on both
// normal and exception paths so that ConvertModeMarkers can process
// them without errors.

// RUN: clang-cl %windows_options /EHsc -fautortfm /c -Xclang -emit-llvm /O1 /Fo%t_win.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_win.ll

// RUN: clang++ -fautortfm %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

void MayThrow();
void NoThrow() noexcept;

// Disable-mode function with a try/catch. Clang generates invokes for
// the potentially-throwing call inside the try block.
// The function should compile without mode stack errors.
// CHECK-LABEL: define {{.*}}DisabledWithTryCatch
// CHECK: ret void
AUTORTFM_DISABLE void DisabledWithTryCatch()
{
	try
	{
		MayThrow();
	}
	catch (...) {}
	NoThrow();
}

// Same test with an open function call inside the try block.
// CHECK-LABEL: define {{.*}}DisabledCallingOpenInTryCatch
// CHECK: ret void
AUTORTFM_OPEN [[clang::noinline]] void OpenMayThrow()
{
	MayThrow();
}

AUTORTFM_DISABLE void DisabledCallingOpenInTryCatch()
{
	try
	{
		OpenMayThrow();
	}
	catch (...) {}
	NoThrow();
}
