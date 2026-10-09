// Copyright Epic Games, Inc. All Rights Reserved.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -O3 -S -emit-llvm -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -O3 -S -emit-llvm -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -O3 -c -o %t.x64.o %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -O3 -c -o %t.arm64.o %s

// Both variants retain minsize and noinline without adding optsize.

extern "C" __attribute__((noinline, minsize)) int Tiny(int* Value)
{
    return ++*Value;
}

// CHECK-DAG: define {{[^@]*}}@Tiny(ptr {{[^)]*}}) {{[^#]*}}#[[SIZE:[0-9]+]]
// CHECK-DAG: define {{[^@]*}}@__RTFM.Tiny(ptr {{[^)]*}}) {{[^#]*}}#[[SIZE]]
// CHECK: attributes #[[SIZE]] = {
// CHECK-NOT: optsize
// CHECK-SAME: minsize
// CHECK-NOT: optsize
// CHECK-SAME: noinline
// CHECK-NOT: optsize
// CHECK-SAME: }{{$}}
