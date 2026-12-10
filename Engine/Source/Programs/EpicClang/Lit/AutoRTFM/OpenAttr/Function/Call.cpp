// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

// CHECK-LABEL: void @_Z8FunctionRc(
// CHECK:       ret

// The trampoline runs Function(), called or inlined, unrecorded, then maybe_throw().
// CHECK-LABEL: void @__RTFM._Z8FunctionRc(
// CHECK-NOT:   autortfm_record_write
// CHECK:       {{call void @_Z8FunctionRc|store i8 42}}
// CHECK-NEXT:  call void @autortfm_maybe_throw()
// CHECK-NEXT:  ret
AUTORTFM_OPEN void Function(char& X)
{
	X = 42;
}

extern "C" void CallFunction(char& X)
{
	Function(X);
}
