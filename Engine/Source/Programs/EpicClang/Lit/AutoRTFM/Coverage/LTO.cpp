// Copyright Epic Games, Inc. All Rights Reserved.

// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_x64_options -flto=thin -S -emit-llvm -O2 -o %t.thin.ll %s && FileCheck %s %filecheck_options --input-file=%t.thin.ll
// RUN: opt -passes='thinlto<O2>' %t.thin.ll -S -o - | FileCheck %s %filecheck_options
// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_x64_options -flto -S -emit-llvm -O2 -o %t.full.ll %s && FileCheck %s %filecheck_options --input-file=%t.full.ll
// RUN: opt -passes='lto<O2>' %t.full.ll -S -o - | FileCheck %s %filecheck_options

// Coverage records the same thing under link time optimization, where the whole
// pipeline runs twice and the passes sit in the earlier half of it. The probes
// go in at the start of the pre-link pipeline and the InstrumentationPass lowers
// them at its end, which for ThinLTO is before the module has been simplified
// even once more and for both flavors is before the link-time pipeline runs at
// all. The four runs below are the two pre-link compiles and the two link-time
// pipelines applied to what they produced.
//
// Everything the link-time half then does to a marked function is what should
// happen: inlining a closed variant into another closed variant carries the
// mark with the body, which is the same answer the mark gave on its own. The
// store is volatile, so nothing may drop or move it, and the flag is in
// llvm.compiler.used, so nothing may delete the byte it names.

// CHECK-DAG: @"__RTFM.$covered.Caller" = hidden global i8 -1, section "__autortfm_coverage"
// CHECK-DAG: @"__RTFM.$covered._ZL6HelperPi" = internal global i8 -1, section "__autortfm_coverage"
// CHECK-DAG: @llvm.compiler.used = {{.*}}@"__RTFM.$covered.Caller"

// The caller's closed variant marks its own flag and the one belonging to the
// body it inlined, each displaced by the bias the runtime publishes.
// CHECK:     define {{.*}} @__RTFM.Caller(
// CHECK-DAG:   load i64, ptr @"__RTFM.$coverage_bias"
// CHECK-DAG:   getelementptr i8, ptr @"__RTFM.$covered.Caller"
// CHECK-DAG:   getelementptr i8, ptr @"__RTFM.$covered._ZL6HelperPi"
// CHECK-DAG:   store volatile i8 0

static void Helper(int* P)
{
	*P += 3;
}

extern "C" void Caller(int* P)
{
	Helper(P);
}
