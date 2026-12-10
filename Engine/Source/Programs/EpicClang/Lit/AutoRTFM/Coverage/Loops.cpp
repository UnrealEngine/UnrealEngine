// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage -Xclang -llvm-verify-each %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage -Xclang -llvm-verify-each %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fno-exceptions -fautortfm -g -Xclang -mllvm -Xclang -autortfm-coverage -Xclang -llvm-verify-each %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options

// A body inlined into a closed loop is marked wherever it runs in the loop, and
// once, outside the loop, where nothing in the loop could observe the mark. The
// open variant of a loop holds no marks and is vectorized as it is without
// coverage.

// The open variant is vectorized and marks nothing.
// CHECK-LABEL: define {{.*}} void @ClampAll(
// CHECK-NOT:     $covered
// CHECK:         store <4 x i32>
// CHECK-NOT:     $covered
// CHECK:       {{^}}}

// The closed variant marks Clamp.
// CHECK-LABEL: define {{.*}} void @__RTFM.ClampAll(
// CHECK:         getelementptr i8, ptr @"__RTFM.$covered._Z5Clampi"
// CHECK:       {{^}}}

// Rare is marked only where the branch to it is taken.
// CHECK-LABEL: define {{.*}} void @__RTFM.Sometimes(
// CHECK:         icmp eq i32 %{{.*}}, 42
// CHECK-NEXT:    br i1
// CHECK:         getelementptr i8, ptr @"__RTFM.$covered._Z4Rarei"
// CHECK:       {{^}}}

// A loop that only reads marks Clamp once, after the loop.
// CHECK-LABEL: define {{.*}} i32 @__RTFM.SumClamped(
// CHECK-NOT:     @"__RTFM.$covered._Z5Clampi"
// CHECK:         br i1 {{.*}}, !llvm.loop
// CHECK:         getelementptr i8, ptr @"__RTFM.$covered._Z5Clampi"
// CHECK-NOT:     @"__RTFM.$covered._Z5Clampi"
// CHECK:       {{^}}}

// A body run in an inner loop is marked.
// CHECK-LABEL: define {{.*}} void @__RTFM.Nested(
// CHECK:         getelementptr i8, ptr @"__RTFM.$covered._Z5Clampi"
// CHECK:       {{^}}}

// A loop that runs one of two bodies on each iteration marks whichever body runs.
// CHECK-LABEL: define {{.*}} void @__RTFM.CallEither(
// CHECK-DAG:     @"__RTFM.$covered._Z6SetOnePi"
// CHECK-DAG:     @"__RTFM.$covered._Z6SetTwoPi"
// CHECK:       {{^}}}

// A loop inlined into a closed variant from an open function runs open, so it
// marks nothing. The open variant of its caller is vectorized.
// CHECK-LABEL: define {{.*}} void @CallsOpenLoop(
// CHECK-NOT:     $covered
// CHECK:         store <4 x i32>
// CHECK-NOT:     $covered
// CHECK:       {{^}}}
// CHECK-LABEL: define {{.*}} void @__RTFM.CallsOpenLoop(
// CHECK-NOT:     @"__RTFM.$covered._Z5Clampi"
// CHECK:       {{^}}}

#include "AutoRTFM.h"

extern "C" void Note(int);

inline int Clamp(int V)
{
	return V < 0 ? 0 : (V > 255 ? 255 : V);
}

inline void Rare(int V)
{
	Note(V);
}

extern "C" void ClampAll(int* __restrict D, const int* __restrict S, int N)
{
	for (int I = 0; I < N; ++I)
	{
		D[I] = Clamp(S[I]);
	}
}

extern "C" void Sometimes(const int* S, int N)
{
	for (int I = 0; I < N; ++I)
	{
		if (S[I] == 42)
		{
			Rare(S[I]);
		}
	}
}

extern "C" int SumClamped(const int* S, int N)
{
	int Sum = 0;
	for (int I = 0; I < N; ++I)
	{
		Sum += Clamp(S[I]);
	}
	return Sum;
}

extern "C" void Nested(int* __restrict D, const int* __restrict S, int N, int M)
{
	for (int I = 0; I < N; ++I)
	{
		for (int J = 0; J < M; ++J)
		{
			D[I * M + J] = Clamp(S[I * M + J]);
		}
	}
}

inline void SetOne(int* P)
{
	*P = 1;
}

inline void SetTwo(int* P)
{
	*P = 2;
}

inline void Either(int* __restrict D, const int* __restrict S, int N)
{
	for (int I = 0; I < N; ++I)
	{
		if (S[I] & 1)
		{
			SetOne(&D[I]);
		}
		else
		{
			SetTwo(&D[I]);
		}
	}
}

extern "C" void CallEither(int* __restrict D, const int* __restrict S, int N)
{
	Either(D, S, N);
}

AUTORTFM_OPEN __attribute__((always_inline)) inline void ClampAllOpen(int* __restrict D, const int* __restrict S, int N)
{
	for (int I = 0; I < N; ++I)
	{
		D[I] = Clamp(S[I]);
	}
}

extern "C" void CallsOpenLoop(int* __restrict D, const int* __restrict S, int N)
{
	ClampAllOpen(D, S, N);
}
