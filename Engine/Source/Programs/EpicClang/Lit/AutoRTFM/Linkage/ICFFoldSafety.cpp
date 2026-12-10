// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ --driver-mode=g++ -fautortfm -fno-exceptions %linux_x64_options -O2 -ffunction-sections -c -o %t.o %s
// RUN: clang++ %linux_x64_options -fuse-ld=lld -nostdlib -Wl,--icf=all -Wl,--print-icf-sections -Wl,-e,FooProbe -Wl,--unresolved-symbols=ignore-all -o %t.elf %t.o 2>&1 | FileCheck %s %filecheck_options --check-prefix=ICF --allow-empty
// RUN: llvm-nm %t.elf | FileCheck %s %filecheck_options --check-prefix=NM
// RUN: clang++ --driver-mode=g++ -fautortfm -fno-exceptions %linux_x64_options -Xclang -mllvm -Xclang -autortfm-no-magic-prefix -O2 -S -emit-llvm -o %t_np.ll %s
// RUN: FileCheck %s %filecheck_options --check-prefix=NOPREFIX --input-file=%t_np.ll
// RUN: clang++ --driver-mode=g++ -fautortfm -fno-exceptions %linux_x64_options -O2 -S -emit-llvm -o %t_p.ll %s
// RUN: FileCheck %s %filecheck_options --check-prefix=PREFIX --input-file=%t_p.ll

// Checks that linker ICF is safe without the unique-asm defeat when the magic
// prefix ties an open function to its closed variant:
// - FooProbe/BarProbe: identical open bodies (the IsClosed() branch folds
//   away when open) but different closed variants. They must NOT fold.
// - Baz1Probe/Baz2Probe/FooProbe: identical opens AND closed variants. They
//   MUST fold (proves ICF is active).
// With -autortfm-no-magic-prefix the tie is gone, so functions with a closed
// mapping must keep the defeat asm.

// The equivalent-closed set folds into one section; BarProbe never folds.
// ICF: removing identical section {{.*}}.text.{{(Foo|Baz[12])}}Probe
// ICF-NOT: .text.BarProbe

// llvm-nm sorts alphabetically; Baz1/Baz2/Foo must share one address.
// NM: [[BAZ:[0-9a-f]+]] T Baz1Probe
// NM: [[BAZ]] T Baz2Probe
// NM: [[BAZ]] T FooProbe

// No-magic-prefix mode keeps the defeat asm; prefix mode omits it.
// NOPREFIX: define{{.*}}@FooProbe
// NOPREFIX: call void asm sideeffect "mov $0, %eax"
// PREFIX: define{{.*}}@FooProbe
// PREFIX-NOT: call void asm sideeffect "mov $0, %eax"
// PREFIX: define{{.*}}@BarProbe

#include "AutoRTFM.h"

extern "C" int SideA;
extern "C" int SideB;
int SideA = 0;
int SideB = 0;

extern "C" __attribute__((noinline)) void DoA() { SideA = 1; }
extern "C" __attribute__((noinline)) void DoB() { SideB = 1; }

// Open: both bodies fold to `return 0` -> identical. Closed: DoA vs DoB.
extern "C" int FooProbe()
{
	if (AutoRTFM::IsClosed()) { DoA(); return 1; }
	return 0;
}

extern "C" int BarProbe()
{
	if (AutoRTFM::IsClosed()) { DoB(); return 1; }
	return 0;
}

// Control pair: identical opens AND equivalent closeds, so they must fold.
extern "C" int Baz1Probe()
{
	if (AutoRTFM::IsClosed()) { DoA(); return 1; }
	return 0;
}

extern "C" int Baz2Probe()
{
	if (AutoRTFM::IsClosed()) { DoA(); return 1; }
	return 0;
}

// Keep everything address-taken so folding actually matters for lookup.
extern "C" void* ProbePtrs[4] = { (void*)&FooProbe, (void*)&BarProbe, (void*)&Baz1Probe, (void*)&Baz2Probe };
