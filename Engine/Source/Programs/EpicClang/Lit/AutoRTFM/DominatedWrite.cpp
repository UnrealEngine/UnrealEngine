// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options

// CHECK:     define dso_local void @__RTFM.BasicWrite(ptr {{[^%]+}}%[[X:[0-9a-zA-Z_.]+]], ptr {{[^%]+}}%[[Y:[0-9a-zA-Z_.]+]])
// CHECK:     call  void @autortfm_record_write_4{{(_ctx)?}}({{.*}}%[[X]])
// CHECK:     store i32 13
// CHECK:     call  void @autortfm_record_write_4{{(_ctx)?}}({{.*}}%[[Y]])
// CHECK-NOT: call  void @autortfm_record_write
// CHECK:     store i32 53
extern "C" void BasicWrite(int* X, int* Y)
{
	*X = 13;
	*Y += 42;

	// The compiler doesn't know that X and Y do not alias, so this write will
	// be preserved post optimizations.
	*X = 53;
}

// CHECK: define dso_local void @__RTFM.ArrayWrite
// CHECK: call  void @autortfm_record_write
// CHECK: store i32 13
// CHECK: call  void @autortfm_record_write
// CHECK-NOT: call  void @autortfm_record_write
// CHECK: store i32 53
extern "C" void ArrayWrite(int* X, int* Y)
{
	X[1] = 13;
	*Y += 42;

	// The compiler doesn't know that X and Y do not alias, so this write will
	// be preserved post optimizations.
	X[1] = 53;
}

// CHECK: define dso_local void @__RTFM.InBranch
// CHECK: call  void @autortfm_record_write
// CHECK: store i32 13
// CHECK: call  void @autortfm_record_write
// CHECK: store i32 53
// CHECK: call  void @autortfm_record_write
// CHECK: store i32 -10
// TODO: The record writes of X are hoistable here with care for clobbers!
extern "C" void InBranch(bool B, int* X, int* Y)
{
	if (B)
	{
		*Y = 13;
		*X += 42;
		*Y = 53;
	}
	else
	{
		*X = -10;
	}
}

// CHECK: define dso_local void @__RTFM.InLoop
// CHECK: call  void @autortfm_record_write
// CHECK-NOT: call  void @autortfm_record_write
// TODO: The record write of Y is hoistable with care for clobbers!
extern "C" void InLoop(int Count, int* X, int* Y)
{
#pragma clang loop vectorize(disable)
#pragma nounroll
	for (int I = 0; I < Count; I++)
	{
		*Y += X[I];
	}
}

// CHECK: define dso_local void @__RTFM.InLoopWithStoreAfter
// CHECK: call  void @autortfm_record_write
// CHECK: call  void @autortfm_record_write
// CHECK-NOT: call  void @autortfm_record_write
// TODO: The record write of Y is hoistable with care for clobbers!
extern "C" void InLoopWithStoreAfter(int Count, int* X, int* Y)
{
#pragma clang loop vectorize(disable)
#pragma nounroll
	for (int I = 0; I < Count; I++)
	{
		*Y += X[I];
	}

	*Y += 1;
}

// CHECK: define dso_local void @__RTFM.CannotHoistFromLoop
// CHECK: call  void @autortfm_record_write
// CHECK: call  void @autortfm_record_write
// CHECK-NOT: call  void @autortfm_record_write
// Because of the way the loop is we'll have two records (we could have more
// if we had vectorization and unrolling, so we disable that here).
extern "C" void CannotHoistFromLoop(int Count, int* X, int* Y)
{
#pragma clang loop vectorize(disable)
#pragma nounroll
	for (int I = 0; I < Count; I++)
	{
		Y[I] += X[I];
	}

	*Y += 1;
}

// CHECK: define dso_local void @__RTFM.CannotHoistFromPotentiallyUnreachableBranches
// CHECK: call  void @autortfm_record_write
// CHECK: call  void @autortfm_record_write
// CHECK: call  void @autortfm_record_write
// CHECK: call  void @autortfm_record_write
// CHECK-NOT: call  void @autortfm_record_write
extern "C" void CannotHoistFromPotentiallyUnreachableBranches(bool AlwaysFalse, bool AlsoAlwaysFalse, int* X, int* Y, int* Z)
{
	if (AlwaysFalse)
	{
		*Y = 42;
		*X += 42;
	}

	if (AlsoAlwaysFalse)
	{
		*Z = 53;
		*X += 13;
	}
}

// CHECK: define dso_local void @__RTFM.CannotHoistFromSwitch
// CHECK: call  void @autortfm_record_write
// CHECK: call  void @autortfm_record_write
// CHECK: call  void @autortfm_record_write
// CHECK: call  void @autortfm_record_write
// CHECK: call  void @autortfm_record_write
// CHECK-NOT: call  void @autortfm_record_write
extern "C" void CannotHoistFromSwitch(int A, int* X, int* Y, int* Z,  int* W)
{
	switch (A)
	{
	default:
		*Y = -10;
		break;
	case 0:
		*Z = -13;
		*X += 42;
		break;
	case 1:
		*W = -67;
		*X += 13;
		break;
	}
}

// CHECK: define dso_local void @__RTFM.DominatingBlockDoesWrite
// CHECK: call  void @autortfm_record_write
// CHECK: call  void @autortfm_record_write
// TODO: LLVM 15 means we cannot have this not check here which should be here
extern "C" void DominatingBlockDoesWrite(bool B, int* X, int* Y)
{
	*X = 13;
	*Y += 42;
	*X = 53;

	if (B)
	{
		*Y += -10;
	}
}

// CHECK: define dso_local void @__RTFM.CannotHoistFromSwitchInIf
// CHECK: br i1 %[[B:[0-9a-zA-Z_.]+]], label %[[if_then:[0-9a-zA-Z_.]+]], label %[[if_end:[0-9a-zA-Z_.]+]]
// CHECK: [[if_then]]:
// CHECK: switch i32 %[[A:[0-9a-zA-Z_.]+]], label %[[if_end]]
// CHECK: i32 0, label %[[sw_bb0:[0-9a-zA-Z_.]+]]
// CHECK: i32 1, label %[[sw_bb1:[0-9a-zA-Z_.]+]]
// CHECK: [[sw_bb0]]:
// CHECK: call  void @autortfm_record_write_4{{(_ctx)?}}({{.*}}%[[Z:[0-9a-zA-Z_.]+]])
// CHECK: call  void @autortfm_record_write_4{{(_ctx)?}}({{.*}}%[[X:[0-9a-zA-Z_.]+]])
// CHECK: [[sw_bb1]]:
// CHECK: call  void @autortfm_record_write_4{{(_ctx)?}}({{.*}}%[[W:[0-9a-zA-Z_.]+]])
// CHECK: call  void @autortfm_record_write_4{{(_ctx)?}}({{.*}}%[[X]])
// CHECK: [[if_end]]:
// CHECK: call  void @autortfm_record_write
// CHECK-NOT: call  void @autortfm_record_write
extern "C" void CannotHoistFromSwitchInIf(bool B, int A, int* X, int* Y, int* Z, int* W)
{
	if (B)
	{
		switch (A)
		{
		default:
			break;
		case 0:
			*Z = -13;
			*X += 42;
			return;
		case 1:
			*W = -67;
			*X += 42;
			return;
		}
	}

	*Y /= 53;
}

extern "C" bool SomeExternalThatReadsPointer(void*);

// CHECK: define dso_local void @__RTFM.CannotHoistFromBranchInWhileLoop
// CHECK-NOT: call  void @autortfm_record_write
// CHECK: %[[rem:[0-9a-zA-Z_.]+]] = srem i32
// CHECK: %[[cmp:[0-9a-zA-Z_.]+]] = icmp eq i32 %[[rem]], 0
// CHECK: br i1 %[[cmp]], label %[[if_then:[0-9a-zA-Z_.]+]], label %[[do_cond:[0-9a-zA-Z_.]+]]
// CHECK: [[if_then]]:
// CHECK: call  void @autortfm_record_write
// CHECK: br label %[[do_cond]]
// CHECK-NOT: call  void @autortfm_record_write
extern "C" void CannotHoistFromBranchInWhileLoop(int* X)
{
	while (SomeExternalThatReadsPointer(X))
	{
		if (*X % 3 == 0)
		{
			*X += 13;
		}
	}
}

// CHECK: define dso_local void @__RTFM.CannotHoistFromBranchInDoWhileLoop
// CHECK-NOT: call  void @autortfm_record_write
// CHECK: %[[rem:[0-9a-zA-Z_.]+]] = srem i32
// CHECK: %[[cmp:[0-9a-zA-Z_.]+]] = icmp eq i32 %[[rem]], 0
// CHECK: br i1 %[[cmp]], label %[[if_then:[0-9a-zA-Z_.]+]], label %[[do_cond:[0-9a-zA-Z_.]+]]
// CHECK: [[if_then]]:
// CHECK: call  void @autortfm_record_write
// CHECK: br label %[[do_cond]]
// CHECK-NOT: call  void @autortfm_record_write
extern "C" void CannotHoistFromBranchInDoWhileLoop(int* X)
{
	do
	{
		if (*X % 3 == 0)
		{
			*X += 13;
		}
	} while (SomeExternalThatReadsPointer(X));
}
