// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -mllvm -autortfm-enable-redirection-instrumentation -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options --check-prefixes=CHECK,%instrumentation_mode
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -mllvm -autortfm-enable-redirection-instrumentation -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options --check-prefixes=CHECK,%instrumentation_mode
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm -Xclang -mllvm -Xclang -autortfm-enable-redirection-instrumentation /O2 /Fo%t_winO2.ll %s && FileCheck %s %filecheck_options --check-prefixes=CHECK,%instrumentation_mode --input-file=%t_winO2.ll

#include "AutoRTFM.h"

// In the early instrumentation mode the optimizer tests the sign of the pointer
// directly, and converts it to an integer only on the redirecting path.

// CHECK-LABEL: define dso_local i32 @RedirectedHeapIntRead
// CHECK:       load i32, ptr %[[P:[0-9a-zA-Z_.]+]], align 4
//
// CHECK-LABEL: define dso_local i32 @__RTFM.RedirectedHeapIntRead
// FULL:        %[[PAsInt:[0-9a-zA-Z_.]+]] = ptrtoint ptr %[[P:[0-9a-zA-Z_.]+]] to i64
// FULL:        %[[PIsNeg:[0-9a-zA-Z_.]+]] = icmp slt i64 %{{[0-9a-zA-Z_.]+}}, 0
// EARLY:       %[[PIsNeg:[0-9a-zA-Z_.]+]] = icmp slt ptr %[[P:[0-9a-zA-Z_.]+]], null
// CHECK:       br i1 %[[PIsNeg]], label %[[LoadRedirectBlock:[0-9a-zA-Z_.]+]], label %[[LoadOkBlock:[0-9a-zA-Z_.]+]]

// CHECK:       [[LoadOkBlock]]:
// CHECK:       %[[LoadedValOk:[0-9a-zA-Z_.]+]] = load i32, ptr %[[P]], align 4
// CHECK:       br label %[[MergeBlock:[0-9a-zA-Z_.]+]]

// CHECK:       [[LoadRedirectBlock]]:
// CHECK:       %[[LoadedValRedirected:[0-9a-zA-Z_.]+]] = {{(tail )?}}call i32 @autortfm_redirected_load_4(i32 0, i64 %{{[0-9a-zA-Z_.]+}}, i1 false)
// CHECK:       br label %[[MergeBlock]]

// CHECK:       [[MergeBlock]]:
// CHECK:       phi i32 [ %[[LoadedValOk]], %[[LoadOkBlock]] ], [ %[[LoadedValRedirected]], %[[LoadRedirectBlock]] ]
extern "C" int RedirectedHeapIntRead(int* P)
{
	return P[0];
}

// CHECK-LABEL: define dso_local void @RedirectedHeapIntWrite
// CHECK:       store i32 %[[StoreVal:[0-9a-zA-Z_.]+]], ptr %[[P:[0-9a-zA-Z_.]+]], align 4
//
// CHECK-LABEL: define dso_local void @__RTFM.RedirectedHeapIntWrite
// FULL:        %[[PAsInt:[0-9a-zA-Z_.]+]] = ptrtoint ptr %[[P:[0-9a-zA-Z_.]+]] to i64
// FULL:        %[[PIsNeg:[0-9a-zA-Z_.]+]] = icmp slt i64 %{{[0-9a-zA-Z_.]+}}, 0
// EARLY:       %[[PIsNeg:[0-9a-zA-Z_.]+]] = icmp slt ptr %[[P:[0-9a-zA-Z_.]+]], null
// CHECK:       br i1 %[[PIsNeg]], label %[[StoreRedirectBlock:[0-9a-zA-Z_.]+]], label %[[StoreOkBlock:[0-9a-zA-Z_.]+]]

// CHECK:       [[StoreOkBlock]]:
// CHECK:       call void @autortfm_record_write_4(ptr {{[^%]*}}%[[P]])
// CHECK:       store i32 %[[V:[0-9a-zA-Z_.]+]], ptr %[[P]], align 4

// CHECK:       [[StoreRedirectBlock]]:
// CHECK:       call void @autortfm_redirected_store_4(i32 0, i64 %{{[0-9a-zA-Z_.]+}}, i32 %[[V]])
extern "C" void RedirectedHeapIntWrite(int* P, int V)
{
	P[2] = V;
}

// CHECK-LABEL: define dso_local double @RedirectedHeapDoubleRead
// CHECK:       load double, ptr %[[P:[0-9a-zA-Z_.]+]], align 8
//
// CHECK-LABEL: define dso_local double @__RTFM.RedirectedHeapDoubleRead
// FULL:        %[[PAsInt:[0-9a-zA-Z_.]+]] = ptrtoint ptr %[[P:[0-9a-zA-Z_.]+]] to i64
// FULL:        %[[PIsNeg:[0-9a-zA-Z_.]+]] = icmp slt i64 %{{[0-9a-zA-Z_.]+}}, 0
// EARLY:       %[[PIsNeg:[0-9a-zA-Z_.]+]] = icmp slt ptr %[[P:[0-9a-zA-Z_.]+]], null
// CHECK:       br i1 %[[PIsNeg]], label %[[LoadRedirectBlock:[0-9a-zA-Z_.]+]], label %[[LoadOkBlock:[0-9a-zA-Z_.]+]]

// CHECK:       [[LoadOkBlock]]:
// CHECK:       %[[LoadedValOk:[0-9a-zA-Z_.]+]] = load double, ptr %[[P]], align 8
// CHECK:       br label %[[MergeBlock:[0-9a-zA-Z_.]+]]

// CHECK:       [[LoadRedirectBlock]]:
// CHECK:       %[[LoadedValRaw:[0-9a-zA-Z_.]+]] = {{(tail )?}}call i64 @autortfm_redirected_load_8(i32 0, i64 %{{[0-9a-zA-Z_.]+}}, i1 false)
// CHECK:       %[[LoadedValRedirected:[0-9a-zA-Z_.]+]] = bitcast i64 %[[LoadedValRaw]] to double
// CHECK:       br label %[[MergeBlock]]

// CHECK:       [[MergeBlock]]:
// CHECK:       phi double [ %[[LoadedValOk]], %[[LoadOkBlock]] ], [ %[[LoadedValRedirected]], %[[LoadRedirectBlock]] ]
extern "C" double RedirectedHeapDoubleRead(double* P)
{
	return P[0];
}

// CHECK-LABEL: define dso_local void @RedirectedHeapDoubleWrite
// CHECK:       store double %[[V:[0-9a-zA-Z_.]+]], ptr %[[ArrayIdx:[0-9a-zA-Z_.]+]], align 8
//
// CHECK-LABEL: define dso_local void @__RTFM.RedirectedHeapDoubleWrite
// FULL:        %[[PAsInt:[0-9a-zA-Z_.]+]] = ptrtoint ptr %[[P:[0-9a-zA-Z_.]+]] to i64
// FULL:        %[[PIsNeg:[0-9a-zA-Z_.]+]] = icmp slt i64 %{{[0-9a-zA-Z_.]+}}, 0
// EARLY:       %[[PIsNeg:[0-9a-zA-Z_.]+]] = icmp slt ptr %[[P:[0-9a-zA-Z_.]+]], null
// CHECK:       br i1 %[[PIsNeg]], label %[[StoreRedirectBlock:[0-9a-zA-Z_.]+]], label %[[StoreOkBlock:[0-9a-zA-Z_.]+]]

// CHECK:       [[StoreOkBlock]]:
// CHECK:       call void @autortfm_record_write_8(ptr {{[^%]*}}%[[P]])
// CHECK:       store double %[[V:[0-9a-zA-Z_.]+]], ptr %[[P]], align 8

// CHECK:       [[StoreRedirectBlock]]:
// CHECK:       %[[VRaw:[0-9a-zA-Z_.]+]] = bitcast double %[[V]] to i64
// CHECK:       call void @autortfm_redirected_store_8(i32 0, i64 %{{[0-9a-zA-Z_.]+}}, i64 %[[VRaw]])
extern "C" void RedirectedHeapDoubleWrite(double* P, double V)
{
	P[2] = V;
}

// A load of P followed by a store to P in the same basic block. The load
// should receive WillWriteHint=true because the Gen bit for P is set in
// the same block.
//
// CHECK-LABEL: define dso_local i32 @RedirectedHeapIntReadThenWrite
// CHECK:       load i32, ptr %[[P:[0-9a-zA-Z_.]+]], align 4
// CHECK:       store i32 %{{[0-9a-zA-Z_.]+}}, ptr %[[P]], align 4
//
// CHECK-LABEL: define dso_local i32 @__RTFM.RedirectedHeapIntReadThenWrite
// FULL:        %[[PAsInt:[0-9a-zA-Z_.]+]] = ptrtoint ptr %[[P:[0-9a-zA-Z_.]+]] to i64
// FULL:        %[[PIsNeg:[0-9a-zA-Z_.]+]] = icmp slt i64 %{{[0-9a-zA-Z_.]+}}, 0
// EARLY:       %[[PIsNeg:[0-9a-zA-Z_.]+]] = icmp slt ptr %[[P:[0-9a-zA-Z_.]+]], null
// CHECK:       br i1 %[[PIsNeg]], label %[[LoadRedirectBlock:[0-9a-zA-Z_.]+]], label %[[LoadOkBlock:[0-9a-zA-Z_.]+]]

// CHECK:       [[LoadOkBlock]]:
// CHECK:       %[[LoadedValOk:[0-9a-zA-Z_.]+]] = load i32, ptr %[[P]], align 4
// CHECK:       br label %[[MergeBlock:[0-9a-zA-Z_.]+]]

// CHECK:       [[LoadRedirectBlock]]:
// CHECK:       %[[LoadedValRedirected:[0-9a-zA-Z_.]+]] = {{(tail )?}}call i32 @autortfm_redirected_load_4(i32 0, i64 %{{[0-9a-zA-Z_.]+}}, i1 true)
// EARLY:       call void @autortfm_redirected_store_4(i32 0, i64 %{{[0-9a-zA-Z_.]+}}, i32 %{{[0-9a-zA-Z_.]+}})
// CHECK:       br label %[[MergeBlock]]

// The early instrumentation mode leaves the optimizer to duplicate the store
// into each path.
// CHECK:       [[MergeBlock]]:
// FULL:        phi i32 [ %[[LoadedValOk]], %[[LoadOkBlock]] ], [ %[[LoadedValRedirected]], %[[LoadRedirectBlock]] ]
// FULL:        call void @autortfm_redirected_store_4(i32 0, i64 %{{[0-9a-zA-Z_.]+}}, i32 %{{[0-9a-zA-Z_.]+}})
// EARLY:       phi i32 [ %[[LoadedValRedirected]], %[[LoadRedirectBlock]] ], [ %[[LoadedValOk]], %[[LoadOkBlock]] ]
extern "C" int RedirectedHeapIntReadThenWrite(int* P)
{
	int val = P[0];
	P[0] = val + 1;
	return val;
}

// Same as RedirectedHeapIntReadThenWrite but for double, verifying the
// bitcast path also receives WillWriteHint=true.
//
// CHECK-LABEL: define dso_local double @RedirectedHeapDoubleReadThenWrite
// CHECK:       load double, ptr %[[P:[0-9a-zA-Z_.]+]], align 8
// CHECK:       store double %{{[0-9a-zA-Z_.]+}}, ptr %[[P]], align 8
//
// CHECK-LABEL: define dso_local double @__RTFM.RedirectedHeapDoubleReadThenWrite
// FULL:        %[[PAsInt:[0-9a-zA-Z_.]+]] = ptrtoint ptr %[[P:[0-9a-zA-Z_.]+]] to i64
// FULL:        %[[PIsNeg:[0-9a-zA-Z_.]+]] = icmp slt i64 %{{[0-9a-zA-Z_.]+}}, 0
// EARLY:       %[[PIsNeg:[0-9a-zA-Z_.]+]] = icmp slt ptr %[[P:[0-9a-zA-Z_.]+]], null
// CHECK:       br i1 %[[PIsNeg]], label %[[LoadRedirectBlock:[0-9a-zA-Z_.]+]], label %[[LoadOkBlock:[0-9a-zA-Z_.]+]]

// CHECK:       [[LoadOkBlock]]:
// CHECK:       %[[LoadedValOk:[0-9a-zA-Z_.]+]] = load double, ptr %[[P]], align 8
// CHECK:       br label %[[MergeBlock:[0-9a-zA-Z_.]+]]

// CHECK:       [[LoadRedirectBlock]]:
// CHECK:       %[[LoadedValRaw:[0-9a-zA-Z_.]+]] = {{(tail )?}}call i64 @autortfm_redirected_load_8(i32 0, i64 %{{[0-9a-zA-Z_.]+}}, i1 true)
// CHECK:       %[[LoadedValRedirected:[0-9a-zA-Z_.]+]] = bitcast i64 %[[LoadedValRaw]] to double
// EARLY:       call void @autortfm_redirected_store_8(i32 0, i64 %{{[0-9a-zA-Z_.]+}}, i64 %{{[0-9a-zA-Z_.]+}})
// CHECK:       br label %[[MergeBlock]]

// CHECK:       [[MergeBlock]]:
// FULL:        phi double [ %[[LoadedValOk]], %[[LoadOkBlock]] ], [ %[[LoadedValRedirected]], %[[LoadRedirectBlock]] ]
// FULL:        call void @autortfm_redirected_store_8(i32 0, i64 %{{[0-9a-zA-Z_.]+}}, i64 %{{[0-9a-zA-Z_.]+}})
// EARLY:       phi double [ %[[LoadedValRedirected]], %[[LoadRedirectBlock]] ], [ %[[LoadedValOk]], %[[LoadOkBlock]] ]
extern "C" double RedirectedHeapDoubleReadThenWrite(double* P)
{
	double val = P[0];
	P[0] = val * 2.0;
	return val;
}

// A load of P where both branches of the subsequent conditional store to P.
// The must-store dataflow analysis should set WillWriteHint=true because every
// path from the load to the function exit stores to P.
//
// CHECK-LABEL: define dso_local i32 @__RTFM.RedirectedHeapIntReadWriteAllPaths
// CHECK:       call i32 @autortfm_redirected_load_4(i32 0, i64 %{{[0-9a-zA-Z_.]+}}, i1 true)
extern "C" int RedirectedHeapIntReadWriteAllPaths(int* P, int cond)
{
	int val = P[0];
	if (cond)
		P[0] = val + 1;
	else
		P[0] = val - 1;
	return val;
}

// A load of P where only one branch subsequently stores to P. The must-store
// dataflow analysis should leave WillWriteHint=false because the path that
// skips the conditional store reaches the function exit without storing to P.
//
// CHECK-LABEL: define dso_local i32 @__RTFM.RedirectedHeapIntReadMaybeWrite
// CHECK:       call i32 @autortfm_redirected_load_4(i32 0, i64 %{{[0-9a-zA-Z_.]+}}, i1 false)
extern "C" int RedirectedHeapIntReadMaybeWrite(int* P, int cond)
{
	int val = P[0];
	if (cond)
		P[0] = val + 1;
	return val;
}

// A load of P followed by a store to a different pointer Q. The analysis must
// not confuse the two pointers: P gets no store on any path, so WillWriteHint=false.
//
// CHECK-LABEL: define dso_local i32 @__RTFM.RedirectedHeapIntReadWriteDifferentPtr
// CHECK:       call i32 @autortfm_redirected_load_4(i32 0, i64 %{{[0-9a-zA-Z_.]+}}, i1 false)
extern "C" int RedirectedHeapIntReadWriteDifferentPtr(int* P, int* Q)
{
	int val = P[0];
	Q[0] = val;
	return val;
}

// An early return on one path means that path exits the function without
// storing to P, so WillWriteHint=false even though the common case stores.
//
// CHECK-LABEL: define dso_local i32 @__RTFM.RedirectedHeapIntReadEarlyReturn
// CHECK:       call i32 @autortfm_redirected_load_4(i32 0, i64 %{{[0-9a-zA-Z_.]+}}, i1 false)
extern "C" int RedirectedHeapIntReadEarlyReturn(int* P, int cond)
{
	int val = P[0];
	if (!cond)
		return val;	// this path reaches the exit without storing to P
	P[0] = val + 1;
	return val;
}

// Nested conditionals where every leaf of the decision tree stores to P.
// The must-store analysis propagates through both levels of branching and
// all meet operations resolve to true, so WillWriteHint=true.
//
// CHECK-LABEL: define dso_local i32 @__RTFM.RedirectedHeapIntReadNestedAllPaths
// CHECK:       call i32 @autortfm_redirected_load_4(i32 0, i64 %{{[0-9a-zA-Z_.]+}}, i1 true)
extern "C" int RedirectedHeapIntReadNestedAllPaths(int* P, int a, int b)
{
	int val = P[0];
	if (a)
	{
		if (b)
			P[0] = 1;
		else
			P[0] = 2;
	}
	else
	{
		P[0] = 3;
	}
	return val;
}

// Same nested structure as above but one leaf is missing its store, leaving
// a path (a=true, b=false) that exits without storing to P, so
// WillWriteHint=false.
//
// CHECK-LABEL: define dso_local i32 @__RTFM.RedirectedHeapIntReadNestedMissingPath
// CHECK:       call i32 @autortfm_redirected_load_4(i32 0, i64 %{{[0-9a-zA-Z_.]+}}, i1 false)
extern "C" int RedirectedHeapIntReadNestedMissingPath(int* P, int a, int b)
{
	int val = P[0];
	if (a)
	{
		if (b)
			P[0] = 1;
		// no store when a=true, b=false
	}
	else
	{
		P[0] = 3;
	}
	return val;
}

// The store to P comes after a branch (at the join point), so it executes
// unconditionally regardless of which branch was taken. Both paths through
// the branch lead to a block that stores P, so WillWriteHint=true.
//
// CHECK-LABEL: define dso_local i32 @__RTFM.RedirectedHeapIntReadStoreAtJoin
// CHECK:       call i32 @autortfm_redirected_load_4(i32 0, i64 %{{[0-9a-zA-Z_.]+}}, i1 true)
extern "C" int RedirectedHeapIntReadStoreAtJoin(int* P, int* Q, int cond)
{
	int val = P[0];
	int tmp;
	if (cond)
		tmp = Q[0];
	else
		tmp = Q[1];
	P[0] = val + tmp;	// always executes: both branches fall through to here
	return val;
}

// A loop where the store to P appears only inside the loop body. If the loop
// executes zero iterations the store is skipped, so WillWriteHint=false.
//
// CHECK-LABEL: define dso_local i32 @__RTFM.RedirectedHeapIntReadLoopBodyOnly
// CHECK:       call i32 @autortfm_redirected_load_4(i32 0, i64 %{{[0-9a-zA-Z_.]+}}, i1 false)
extern "C" int RedirectedHeapIntReadLoopBodyOnly(int* P, int n)
{
	int val = P[0];
	for (int i = 0; i < n; i++)
		P[0] = i;	// zero-iteration path reaches exit without storing
	return val;
}

// A loop where the store to P appears both inside the loop body and
// unconditionally after the loop. The post-loop store's Gen bit breaks the
// circular dependency introduced by the back edge, so the dataflow converges
// to WillWriteHint=true: whether the loop runs zero or more times, P is
// always stored before the function returns.
//
// CHECK-LABEL: define dso_local i32 @__RTFM.RedirectedHeapIntReadLoopBodyAndAfter
// CHECK:       call i32 @autortfm_redirected_load_4(i32 0, i64 %{{[0-9a-zA-Z_.]+}}, i1 true)
extern "C" int RedirectedHeapIntReadLoopBodyAndAfter(int* P, int n)
{
	int val = P[0];
	for (int i = 0; i < n; i++)
		P[0] = i;		// store in loop body
	P[0] = val + 1;	// unconditional store after loop
	return val;
}
