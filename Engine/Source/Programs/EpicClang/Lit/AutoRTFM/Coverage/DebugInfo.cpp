// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fno-exceptions -fautortfm -g -Xclang -mllvm -Xclang -autortfm-coverage %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fno-exceptions -fautortfm -g -Xclang -mllvm -Xclang -autortfm-coverage %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /Z7 -Xclang -mllvm -Xclang -autortfm-coverage /c -Xclang -emit-llvm /O2 /Fo%t.ll %s && FileCheck %s %filecheck_options --input-file=%t.ll

// Every flag carries debug info describing it, which is what lets the offline
// tooling say which function a byte belongs to. A PE image carries no symbol
// table, so a flag with internal linkage is named only by its debug record, and
// a byte that cannot be named is a function that ran and does not appear in the
// report. Reading that absence as "never reached" is what would have someone
// disable a function production executes, so identity is not optional.

// A function the compiler describes with no debug information of its own is the
// case that matters, because its flag would otherwise inherit that silence. It
// gives up its line number, never its name.
__attribute__((__nodebug__)) void NoDebug(int* P)
{
	*P = 1;
}

// CHECK-DAG: @{{.*}}$covered.{{[^ ]*}}NoDebug{{[^ ]*}} ={{.*}} global i8 -1,{{.*}} !dbg

// An ordinary function, for contrast, is described at its own declaration.
static void Plain(int* P)
{
	*P = 2;
}

// CHECK-DAG: @{{.*}}$covered.{{[^ ]*}}Plain{{[^ ]*}} = internal global i8 -1,{{.*}} !dbg

extern "C" void Use(int* P)
{
	NoDebug(P);
	Plain(P);
}

// CHECK-DAG: @{{.*}}$covered.Use{{[^ ]*}} ={{.*}} global i8 -1,{{.*}} !dbg
