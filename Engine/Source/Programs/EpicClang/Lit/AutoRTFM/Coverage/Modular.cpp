// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_x64_options -O2 -fPIC -c -o %t.a.o %s
// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_x64_options -O2 -fPIC -c -DOTHER -o %t.b.o %s
// RUN: clang++ %linux_x64_options -fuse-ld=lld -nostdlib -shared -o %t.a.so %t.a.o
// RUN: clang++ %linux_x64_options -fuse-ld=lld -nostdlib -shared -o %t.b.so %t.b.o
// RUN: llvm-nm %t.a.so | FileCheck %s %filecheck_options -check-prefixes=ELF-NM,ELF-NM-A
// RUN: llvm-nm %t.b.so | FileCheck %s %filecheck_options -check-prefixes=ELF-NM,ELF-NM-B
// RUN: llvm-readelf --dyn-syms %t.a.so | FileCheck %s %filecheck_options -check-prefix=ELF-DYNSYM --implicit-check-not=$covered --implicit-check-not=$coverage_ --implicit-check-not=__start___autortfm_coverage --implicit-check-not=__stop___autortfm_coverage
// RUN: llvm-readelf --dyn-syms %t.b.so | FileCheck %s %filecheck_options -check-prefix=ELF-DYNSYM --implicit-check-not=$covered --implicit-check-not=$coverage_ --implicit-check-not=__start___autortfm_coverage --implicit-check-not=__stop___autortfm_coverage
// RUN: llvm-readelf --relocs %t.a.so | FileCheck %s %filecheck_options -check-prefix=ELF-RELOCS --implicit-check-not=$covered --implicit-check-not=$coverage_

// RUN: clang-cl %windows_options -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage /O2 /c /Fo%t.a.obj %s
// RUN: clang-cl %windows_options -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage /O2 /c /DOTHER /Fo%t.b.obj %s
// RUN: lld-link /nodefaultlib /noentry /dll /force:unresolved /map:%t.a.map /out:%t.a.dll %t.a.obj 2>&1 | FileCheck %s %filecheck_options -check-prefix=COFF-UNDEFINED --implicit-check-not=$covered --implicit-check-not=$coverage_
// RUN: lld-link /nodefaultlib /noentry /dll /force:unresolved /map:%t.b.map /out:%t.b.dll %t.b.obj 2>&1 | FileCheck %s %filecheck_options -check-prefix=COFF-UNDEFINED --implicit-check-not=$covered --implicit-check-not=$coverage_
// RUN: FileCheck %s %filecheck_options -check-prefixes=COFF-MAP --input-file=%t.a.map
// RUN: FileCheck %s %filecheck_options -check-prefixes=COFF-MAP --input-file=%t.b.map
// RUN: FileCheck %s %filecheck_options -check-prefix=ONCE -DSYM=__RTFM.$coverage_bias --input-file=%t.a.map
// RUN: FileCheck %s %filecheck_options -check-prefix=ONCE -DSYM=__RTFM.$coverage_image --input-file=%t.a.map
// RUN: FileCheck %s %filecheck_options -check-prefix=ONCE -DSYM=__RTFM.$coverage_register --input-file=%t.a.map
// RUN: FileCheck %s %filecheck_options -check-prefix=ONCE -DSYM=__RTFM.$coverage_sentinel --input-file=%t.a.map
// RUN: FileCheck %s %filecheck_options -check-prefix=ONCE -DSYM=__RTFM.$coverage_sentinel --input-file=%t.b.map
// RUN: llvm-readobj --coff-exports %t.a.dll | FileCheck %s %filecheck_options -check-prefix=COFF-EXPORTS --implicit-check-not=$covered --implicit-check-not=$coverage_

// Each image linked from instrumented translation units is a unit of coverage
// of its own. Two shared libraries built from these translation units each hold
// their own bias, record, registering constructor and sentinel flag, and their
// own copy of the flag of the exported inline function they both use. Nothing coverage-related
// is exported from an image or resolved from another one, so the only symbols an
// image needs from outside are the runtime's registration functions.

// ELF-NM:       b __RTFM.$coverage_bias{{$}}
// ELF-NM:       d __RTFM.$coverage_image{{$}}
// ELF-NM:       t __RTFM.$coverage_register{{$}}
// ELF-NM:       d __RTFM.$coverage_sentinel{{$}}
// ELF-NM:       t __RTFM.$coverage_unregister{{$}}
// ELF-NM-A:     d __RTFM.$covered.A{{$}}
// ELF-NM-B:     d __RTFM.$covered.B{{$}}
// ELF-NM:       d __RTFM.$covered._Z6SharedPi{{$}}
// ELF-NM:      [[#%x,START:]] d __start___autortfm_coverage
// ELF-NM-NEXT: [[#%.16x,START+4]] d __stop___autortfm_coverage
// ELF-NM:       U autortfm_coverage_register_image
// ELF-NM:       U autortfm_coverage_unregister_image

// ELF-DYNSYM-DAG: UND autortfm_coverage_register_image
// ELF-DYNSYM-DAG: UND autortfm_coverage_unregister_image

// The record reaches the image's own objects through relative relocations,
// never through a symbol the dynamic linker could bind to another image.
// ELF-RELOCS: R_X86_64_JUMP_SLOT {{.*}} autortfm_coverage_register_image

// COFF-UNDEFINED-DAG: undefined symbol: autortfm_coverage_register_image
// COFF-UNDEFINED-DAG: undefined symbol: autortfm_coverage_unregister_image

// COFF-MAP:      [[SEC:[0-9a-f]+]]:00000000 00000001H .artfmc$A
// COFF-MAP-NEXT: [[SEC]]:00000001 00000004H .artfmc$M
// COFF-MAP-NEXT: [[SEC]]:00000005 00000001H .artfmc$Z
// COFF-MAP:      [[SEC]]:00000000 __RTFM.$coverage_begin
// COFF-MAP-DAG:  [[SEC]]:0000000{{[1-4]}} __RTFM.$covered.?Shared@@YAXPEAH@Z
// COFF-MAP-DAG:  [[SEC]]:0000000{{[1-4]}} __RTFM.$coverage_sentinel
// COFF-MAP:      [[SEC]]:00000005 __RTFM.$coverage_end

// ONCE:     {{ }}[[SYM]]{{ }}
// ONCE-NOT: {{ }}[[SYM]]{{ }}

// COFF-EXPORTS: Name: ?Shared@@YAXPEAH@Z
// COFF-EXPORTS: Name: A

#if defined(_WIN32)
#define EXPORT __declspec(dllexport)
#else
#define EXPORT __attribute__((visibility("default")))
#endif

EXPORT inline void Shared(int* P)
{
	*P += 1;
}

#ifndef OTHER
static void LocalA(int* P)
{
	*P += 2;
}

extern "C" EXPORT void A(int* P)
{
	Shared(P);
	LocalA(P);
}
#else
static void LocalB(int* P)
{
	*P += 3;
}

extern "C" EXPORT void B(int* P)
{
	Shared(P);
	LocalB(P);
}
#endif
