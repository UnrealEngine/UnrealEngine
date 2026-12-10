// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fexceptions -g -O0 %linux_x64_options -Xclang -disable-llvm-passes -S -emit-llvm -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fexceptions -g -O0 %linux_x64_options -Xclang -disable-llvm-passes -c -o %t.o %s
// RUN: clang++ -fautortfm -fexceptions -g -O2 %linux_x64_options -c -o %t.optimized.o %s

// A noexcept caller with an internal-mode invoke retains valid debug metadata
// on the unwind handler and emits an object with exceptions enabled.

#include "AutoRTFM.h"

[[clang::autortfm(autortfm_mode_internal)]] void MayThrow();

// CHECK-LABEL: define {{.*}} @NoexceptDebugInfo(
// CHECK-SAME: !dbg ![[SP:[0-9]+]]
// CHECK: invoke void @{{.*}}MayThrow
// CHECK: landingpad { ptr, i32 }
// CHECK: call void @autortfm_end_mode(
// CHECK: call void @__clang_call_terminate(
// CHECK: !llvm.dbg.cu = !{![[CU:[0-9]+]]}
// CHECK-NOT: !DICompileUnit(
// CHECK: ![[CU]] = distinct !DICompileUnit(
// CHECK-NOT: !DICompileUnit(
// CHECK: ![[SP]] = distinct !DISubprogram(name: "NoexceptDebugInfo", {{.*}}unit: ![[CU]])
// CHECK-NOT: !DICompileUnit(
extern "C" void NoexceptDebugInfo() noexcept {
    MayThrow();
}
