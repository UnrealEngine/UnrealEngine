// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options -check-prefixes="CHECK,PREFIX"
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options -check-prefixes="CHECK,PREFIX,SHAPE"
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options -check-prefixes="CHECK,PREFIX"
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options -check-prefixes="CHECK,PREFIX"
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -Xclang -mllvm -Xclang -autortfm-no-magic-prefix -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options -check-prefixes="CHECK,NPX64"
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -Xclang -mllvm -Xclang -autortfm-no-magic-prefix -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options -check-prefixes="CHECK,NPAARCH64"

// In magic-prefix mode (PREFIX) no ICF-defeat asm is needed: the prefix
// references the closed counterpart, so the linker can only fold opens whose
// closed variants also fold. See Linkage/ICFFoldSafety.cpp for the link-time
// proof. With -autortfm-no-magic-prefix (NPX64/NPAARCH64) that tie is gone,
// so functions with a closed mapping keep the defeat asm. Functions with no
// closed mapping never need it (folding them is harmless).

#include "AutoRTFM.h"

// Has a closed clone: no defeat asm in prefix mode, defeat asm in
// no-magic-prefix mode.
// CHECK: define dso_local void @A
// PREFIX-NOT: call void asm sideeffect
// NPX64: call void asm sideeffect "mov $0, %eax", "i,~{rax},~{dirflag},~{fpsr},~{flags}"
// NPAARCH64: call void asm sideeffect "movz x9, $0"
// NPAARCH64: call void asm sideeffect "movk x9, $0, lsl 16"
extern "C" void A(char& X)
{
	X = 42;
}

// No closed mapping: never gets the defeat asm. (The NOT regions are bounded
// by the @DoA anchor below.)
// CHECK: define dso_local void @D
// CHECK-NOT: define dso_local void @__RTFM.D
// PREFIX-NOT: call void asm sideeffect
// NPX64-NOT: call void asm sideeffect
// NPAARCH64-NOT: call void asm sideeffect
extern "C" AUTORTFM_DISABLE void D(char& X)
{
	X = 43;
}

// Helpers for the IsClosed pattern below.
// CHECK: define dso_local void @DoA
extern "C" __attribute__((noinline)) void DoA(int& X) { X = 1; }
// CHECK: define dso_local void @DoB
extern "C" __attribute__((noinline)) void DoB(int& X) { X = 2; }

// The hazard shape: IsClosed() folds away in the open compilation, so
// FooProbe/BarProbe have identical open bodies but different closed clones.
// The SHAPE checks pin that shape down; the beater rules are the same as for
// any mapped function.
// CHECK: define dso_local{{.*}}i32 @FooProbe
// PREFIX-NOT: call void asm sideeffect
// NPX64: call void asm sideeffect "mov $0, %eax", "i,~{rax},~{dirflag},~{fpsr},~{flags}"
// NPAARCH64: call void asm sideeffect "movz x9, $0"
// SHAPE-NOT: call
// SHAPE: ret i32 0
// SHAPE: define{{.*}}i32 @__RTFM.FooProbe
// SHAPE: call{{.*}}@__RTFM.DoA
extern "C" int FooProbe(int& X)
{
	if (AutoRTFM::IsClosed()) { DoA(X); return 1; }
	return 0;
}

// CHECK: define dso_local{{.*}}i32 @BarProbe
// PREFIX-NOT: call void asm sideeffect
// NPX64: call void asm sideeffect "mov $0, %eax", "i,~{rax},~{dirflag},~{fpsr},~{flags}"
// NPAARCH64: call void asm sideeffect "movz x9, $0"
// SHAPE-NOT: call
// SHAPE: ret i32 0
// SHAPE: define{{.*}}i32 @__RTFM.BarProbe
// SHAPE: call{{.*}}@__RTFM.DoB
extern "C" int BarProbe(int& X)
{
	if (AutoRTFM::IsClosed()) { DoB(X); return 1; }
	return 0;
}
