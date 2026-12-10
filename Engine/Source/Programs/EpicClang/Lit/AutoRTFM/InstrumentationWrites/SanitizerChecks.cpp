// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=signed-integer-overflow,null %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options -fautortfm -fsanitize=signed-integer-overflow,null /c -Xclang -emit-llvm /O2 /Fo%t_win.ll %s && FileCheck %s %filecheck_options --input-file=%t_win.ll

// A sanitizer check consists of compares, branches and handler calls that
// clang tags as instrumentation, with no stores of its own. The program's
// write that the check guards is not tagged, and a closed variant still
// records it.

#include "AutoRTFM.h"

int Global;

// CHECK-LABEL: define {{.*}}@__RTFM.AddChecked(
// CHECK: __ubsan_handle_add_overflow
// CHECK: @autortfm_record_write_4(ptr {{.*}}Global
// CHECK: ret void
extern "C" void AddChecked(int A, int B)
{
	Global = A + B;
}

// CHECK-LABEL: define {{.*}}@__RTFM.StoreChecked(
// CHECK: __ubsan_handle_type_mismatch
// CHECK: @autortfm_record_write_4(
// CHECK: ret void
extern "C" void StoreChecked(int* P)
{
	*P = 7;
}
