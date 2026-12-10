// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_x64_options -O2 -c -o %t.a.o %s
// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_x64_options -O2 -c -DOTHER -o %t.b.o %s
// RUN: clang++ %linux_x64_options -fuse-ld=lld -nostdlib -Wl,-e,A -Wl,--unresolved-symbols=ignore-all -o %t.elf %t.a.o %t.b.o
// RUN: llvm-nm %t.elf | FileCheck %s %filecheck_options -check-prefix=ELF-NM
// RUN: llvm-readelf -S %t.elf | FileCheck %s %filecheck_options -check-prefix=ELF-SECTIONS
// RUN: clang++ %linux_x64_options -fuse-ld=lld -nostdlib -Wl,-e,A -Wl,--unresolved-symbols=ignore-all -Wl,--gc-sections -o %t.gc.elf %t.a.o %t.b.o
// RUN: llvm-nm %t.gc.elf | FileCheck %s %filecheck_options -check-prefix=ELF-GC

// RUN: clang-cl %windows_options -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage /O2 /c /Fo%t.a.obj %s
// RUN: clang-cl %windows_options -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage /O2 /c /DOTHER /Fo%t.b.obj %s
// RUN: lld-link /nodefaultlib /entry:A /subsystem:console /force:unresolved /opt:ref /map:%t.map /out:%t.exe %t.a.obj %t.b.obj
// RUN: FileCheck %s %filecheck_options -check-prefix=COFF-MAP --input-file=%t.map
// RUN: FileCheck %s %filecheck_options -check-prefix=ONCE -DSYM=__RTFM.$coverage_bias --input-file=%t.map
// RUN: FileCheck %s %filecheck_options -check-prefix=ONCE -DSYM=__RTFM.$coverage_image --input-file=%t.map
// RUN: FileCheck %s %filecheck_options -check-prefix=ONCE -DSYM=__RTFM.$coverage_register --input-file=%t.map
// RUN: FileCheck %s %filecheck_options -check-prefix=ONCE -DSYM=__RTFM.$coverage_sentinel --input-file=%t.map
// RUN: llvm-readobj --sections %t.exe | FileCheck %s %filecheck_options -check-prefix=COFF-SECTIONS
// RUN: clang-cl %windows_options -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage /O2 /Z7 /c /Fo%t.a.debug.obj %s
// RUN: clang-cl %windows_options -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage /O2 /Z7 /c /DOTHER /Fo%t.b.debug.obj %s
// RUN: lld-link /nodefaultlib /entry:A /subsystem:console /force:unresolved /debug /opt:ref /pdb:%t.pdb /out:%t.debug.exe %t.a.debug.obj %t.b.debug.obj
// RUN: llvm-pdbutil dump --publics %t.pdb | FileCheck %s %filecheck_options -check-prefix=COFF-PUBLICS

// Every translation unit linked into one image shares one coverage
// registration. The image holds exactly one bias, one record, one registering
// constructor and one sentinel flag however many translation units contributed
// flags, and the bounds the record names span the flags of all of them. Flags of
// functions that more than one translation unit defines fold onto one byte, and
// flags of functions local to a translation unit stay apart.
//
// The two translation units here contribute five flags between them, for A, B,
// the shared inline function, and each one's own local function. The sentinel
// makes six.

// Flags of functions with external linkage are local to the image.
// ELF-NM:     {{ }}__RTFM.$coverage_bias{{$}}
// ELF-NM-NOT: {{ }}__RTFM.$coverage_bias{{$}}
// ELF-NM:     {{ }}__RTFM.$coverage_image{{$}}
// ELF-NM-NOT: {{ }}__RTFM.$coverage_image{{$}}
// ELF-NM:     {{ }}__RTFM.$coverage_register{{$}}
// ELF-NM-NOT: {{ }}__RTFM.$coverage_register{{$}}
// ELF-NM:     {{[0-9a-f]+}} d __RTFM.$coverage_sentinel{{$}}
// ELF-NM-NOT: {{ }}__RTFM.$coverage_sentinel{{$}}
// ELF-NM:     {{[0-9a-f]+}} d __RTFM.$covered.A{{$}}
// ELF-NM:     {{[0-9a-f]+}} d __RTFM.$covered.B{{$}}
// ELF-NM:     {{[0-9a-f]+}} d __RTFM.$covered._Z6SharedPi{{$}}
// ELF-NM-NOT: {{ }}__RTFM.$covered._Z6SharedPi{{$}}
// ELF-NM:      [[#%x,START:]] d __start___autortfm_coverage
// ELF-NM-NEXT: [[#%.16x,START+6]] d __stop___autortfm_coverage

// Dead stripping keeps the sentinel, although nothing references it.
// ELF-GC: d __RTFM.$coverage_sentinel{{$}}

// The flags occupy their own section, and the constructor table holds one entry
// per translation unit for its own constructor plus the image's one registering
// constructor.
// ELF-SECTIONS: .init_array INIT_ARRAY {{[0-9a-f]+}} {{[0-9a-f]+}} 000018
// ELF-SECTIONS: __autortfm_coverage PROGBITS {{[0-9a-f]+}} {{[0-9a-f]+}} 000006

// COFF brackets the flags with one byte either side. The opening bracket sorts
// first and the closing one last, with every flag between, including the
// sentinel, which survives /OPT:REF.
// COFF-MAP:      [[SEC:[0-9a-f]+]]:00000000 00000001H .artfmc$A
// COFF-MAP-NEXT: [[SEC]]:00000001 00000006H .artfmc$M
// COFF-MAP-NEXT: [[SEC]]:00000007 00000001H .artfmc$Z
// COFF-MAP:      [[SEC]]:00000000 __RTFM.$coverage_begin
// COFF-MAP:      [[SEC]]:0000000{{[1-6]}} __RTFM.$coverage_sentinel
// COFF-MAP:      [[SEC]]:00000007 __RTFM.$coverage_end
// COFF-SECTIONS:      Name: .artfmc
// COFF-SECTIONS-NEXT: VirtualSize: 0x8

// The PDB names the sentinel among its public symbols.
// COFF-PUBLICS:      S_PUB32 {{.*}} `__RTFM.$coverage_sentinel`
// COFF-PUBLICS-NEXT:   flags = none, addr = {{[0-9]+}}:{{[0-9]+}}

// The image holds one bias, one record, one registering constructor and one
// sentinel.
// ONCE:     {{ }}[[SYM]]{{ }}
// ONCE-NOT: {{ }}[[SYM]]{{ }}

inline void Shared(int* P)
{
	*P += 1;
}

#ifndef OTHER
static void LocalA(int* P)
{
	*P += 2;
}

extern "C" void A(int* P)
{
	Shared(P);
	LocalA(P);
}
#else
static void LocalB(int* P)
{
	*P += 3;
}

extern "C" void B(int* P)
{
	Shared(P);
	LocalB(P);
}
#endif
