// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_x64_options -flto=thin -S -emit-llvm -O2 -o %t.thin.ll %s && FileCheck %s %filecheck_options --input-file=%t.thin.ll
// RUN: opt -passes='thinlto<O2>' %t.thin.ll -S -o - | FileCheck %s %filecheck_options
// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_x64_options -flto -S -emit-llvm -O2 -o %t.full.ll %s && FileCheck %s %filecheck_options --input-file=%t.full.ll
// RUN: opt -passes='lto<O2>' %t.full.ll -S -o - | FileCheck %s %filecheck_options
// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_x64_options -flto=thin -O2 -c -o %t.thin.o %s
// RUN: clang++ %linux_x64_options -fuse-ld=lld -flto=thin -nostdlib -Wl,-e,Caller -Wl,--unresolved-symbols=ignore-all -Wl,--gc-sections -o %t.thin.elf %t.thin.o
// RUN: llvm-nm %t.thin.elf | FileCheck %s %filecheck_options -check-prefix=LINKED
// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_x64_options -flto -O2 -c -o %t.full.o %s
// RUN: clang++ %linux_x64_options -fuse-ld=lld -flto -nostdlib -Wl,-e,Caller -Wl,--unresolved-symbols=ignore-all -Wl,--gc-sections -o %t.full.elf %t.full.o
// RUN: llvm-nm %t.full.elf | FileCheck %s %filecheck_options -check-prefix=LINKED

// Coverage records the same thing under link time optimization, where the
// pipeline runs once before the link and once at it, and the AutoRTFM passes run
// only before it. The first four runs are the two pre-link compiles and the two
// link-time pipelines applied to what they produced, and the last two link each
// flavor with dead stripping. The link-time pipeline neither drops a mark nor
// deletes a flag, and inlining a closed variant into another carries its mark
// along.

// CHECK-DAG: @"__RTFM.$covered.Caller" = hidden global i8 -1, section "__autortfm_coverage"
// CHECK-DAG: @"__RTFM.$covered._ZL6HelperPi" = internal global i8 -1, section "__autortfm_coverage"
// CHECK-DAG: @llvm.compiler.used = {{.*}}@"__RTFM.$covered.Caller"

// The image's sentinel flag survives both halves of the pipeline, although
// nothing references it.
// CHECK-DAG: @"__RTFM.$coverage_sentinel" = {{.*}}global i8 -1, section "__autortfm_coverage"
// CHECK-DAG: @llvm.used = {{.*}}@"__RTFM.$coverage_sentinel"

// A linked image holds the sentinel among its flags.
// LINKED: d __RTFM.$coverage_sentinel{{$}}
// LINKED: d __RTFM.$covered.Caller{{$}}

// The caller's closed variant marks its own flag and the one belonging to the
// body it inlined, each displaced by the bias the runtime publishes.
// CHECK:     define {{.*}} @__RTFM.Caller(
// CHECK-DAG:   load i64, ptr @"__RTFM.$coverage_bias"
// CHECK-DAG:   getelementptr i8, ptr @"__RTFM.$covered.Caller"
// CHECK-DAG:   getelementptr i8, ptr @"__RTFM.$covered._ZL6HelperPi"
// CHECK-DAG:   store i8 0

static void Helper(int* P)
{
	*P += 3;
}

extern "C" void Caller(int* P)
{
	Helper(P);
}
