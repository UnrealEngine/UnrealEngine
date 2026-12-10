// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -O3 -S -emit-llvm -o - %s | FileCheck %s %filecheck_options --check-prefixes=CHECK,%instrumentation_mode
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -O3 -S -emit-llvm -o - %s | FileCheck %s %filecheck_options --check-prefixes=CHECK,%instrumentation_mode
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -O3 -c -o %t.x64.o %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -O3 -c -o %t.arm64.o %s

// Both variants retain minsize and noinline without adding optsize. In the early
// instrumentation mode the optimizer infers different attributes for the two, so
// each has an attribute group of its own.

extern "C" __attribute__((noinline, minsize)) int Tiny(int* Value)
{
    return ++*Value;
}

// CHECK-DAG: define {{[^@]*}}@Tiny(ptr {{[^)]*}}) {{[^#]*}}#[[SIZE:[0-9]+]]
// FULL-DAG: define {{[^@]*}}@__RTFM.Tiny(ptr {{[^)]*}}) {{[^#]*}}#[[SIZE]]
// EARLY-DAG: define {{[^@]*}}@__RTFM.Tiny(ptr {{[^)]*}}) {{[^#]*}}#[[CLOSED_SIZE:[0-9]+]]
// CHECK: attributes #[[SIZE]] = {
// CHECK-NOT: optsize
// CHECK-SAME: minsize
// CHECK-NOT: optsize
// CHECK-SAME: noinline
// CHECK-NOT: optsize
// CHECK-SAME: }{{$}}
// EARLY: attributes #[[CLOSED_SIZE]] = {
// EARLY-NOT: optsize
// EARLY-SAME: minsize
// EARLY-NOT: optsize
// EARLY-SAME: noinline
// EARLY-NOT: optsize
// EARLY-SAME: }{{$}}
