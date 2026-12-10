// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fno-exceptions -fautortfm %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options

// Coverage does not change what is inlined into open code. Middle is built from
// many small functions, each of which has coverage of its own, and is inlined
// into its open caller with and without coverage alike.

// CHECK-LABEL: define {{.*}} i32 @Caller(
// CHECK-NOT:     call {{.*}}Middle
// CHECK:       {{^}}}

inline int A(int X) { return X * 3 + 1; }
inline int B(int X) { return X ^ (X >> 3); }
inline int C(int X) { return A(X) + B(X); }
inline int D(int X) { return C(X) - A(X >> 1); }
inline int E(int X) { return D(X) + C(X >> 2) + B(X << 1); }

int Middle(int X)
{
	return E(X) + D(X + 1) + C(X + 2) + E(X ^ 7) + D(X - 3);
}

extern "C" int Caller(int* P, int N)
{
	int S = 0;
	for (int I = 0; I < N; ++I)
	{
		S += Middle(P[I]);
	}
	return S;
}
