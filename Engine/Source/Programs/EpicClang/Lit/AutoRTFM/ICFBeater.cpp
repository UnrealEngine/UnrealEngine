// Copyright Epic Games, Inc. All Rights Reserved.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options -check-prefixes="CHECK,X64"
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options -check-prefixes="CHECK,X64"
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options -check-prefixes="CHECK,AARCH64"
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options -check-prefixes="CHECK,AARCH64"

#include "AutoRTFM.h"

// CHECK: define dso_local void @A
// CHECK-NOT: define dso_local void @__RTFM.A
// X64: call void asm sideeffect "mov $0, %eax", "i,~{rax},~{dirflag},~{fpsr},~{flags}"
// AARCH64: call void asm sideeffect "movz x9, $0"
// AARCH64: call void asm sideeffect "movk x9, $0, lsl 16"
extern "C" [[clang::noautortfm]] void A(char& X)
{
	X = 42;
}
