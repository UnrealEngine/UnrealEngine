// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O1 /Fo%t_winO1.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO1.ll
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO2.ll

// Test that AUTORTFM_OPEN decorated functions do not produce memory attributes
// that can cause callers to elide writes. See: SOL-8428.

#include "AutoRTFM.h"

// We're explicitly checking here that the Pointer parameter is not annotated
// with 'writeonly' or 'initializes((0, 4))' attributes that can affect the code
// generation of the closed caller function.
// CHECK-LABEL: define dso_local void @Callee(
// CHECK:           ptr noundef %[[Pointer:[0-9a-zA-Z_.]+]], i32 noundef %[[Value:[0-9a-zA-Z_.]+]])
extern "C" AUTORTFM_OPEN void Callee(int* Pointer, int Value)
{
    *Pointer = Value;
}

// Callee is inlined and constant-folded; the closed clone returns 24
// (proving Callee's write to Pointer took effect and I was updated).
// CHECK-LABEL: @__RTFM.Caller()
// CHECK:       call void @autortfm_maybe_throw()
// CHECK:       ret i32 24
extern "C" int Caller()
{
    int I = 42;
    Callee(&I, 24);
    return I;
}
