// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage -Xclang -llvm-verify-each %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage -Xclang -llvm-verify-each %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options

// A body inlined more than once is marked once where nothing between the copies
// could observe the mark. A copy that runs after a call, or on a path no other
// copy has marked, keeps its own mark.

// Nothing between the two copies of Twist observes the mark, so it is marked once.
// CHECK-LABEL: define {{.*}} i32 @__RTFM.TwiceNoCall(
// CHECK:         getelementptr i8, ptr @"__RTFM.$covered._Z5Twisti"
// CHECK-NOT:     @"__RTFM.$covered._Z5Twisti"
// CHECK:       {{^}}}

// Each copy of Helper is marked, on either side of the call between them.
// CHECK-LABEL: define {{.*}} void @__RTFM.Twice(
// CHECK:         getelementptr i8, ptr @"__RTFM.$covered._Z6Helperi"
// CHECK:         call void
// CHECK:         getelementptr i8, ptr @"__RTFM.$covered._Z6Helperi"
// CHECK:       {{^}}}

// The first copy of Helper runs only when V > 10, so the second, which always
// runs, keeps its mark.
// CHECK-LABEL: define {{.*}} void @__RTFM.ThenAfter(
// CHECK:         icmp sgt i32 %{{.*}}, 10
// CHECK-NEXT:    br i1
// CHECK:         getelementptr i8, ptr @"__RTFM.$covered._Z6Helperi"
// CHECK:         getelementptr i8, ptr @"__RTFM.$covered._Z6Helperi"
// CHECK:       {{^}}}

__attribute__((noinline)) void Sink(int);

inline int Twist(int V)
{
	return V ^ (V >> 3);
}

inline void Helper(int V)
{
	Sink(V);
}

extern "C" int TwiceNoCall(int V)
{
	return Twist(V) + Twist(V + 1);
}

extern "C" void Twice(int V)
{
	Helper(V);
	Helper(V + 1);
}

extern "C" void ThenAfter(int V)
{
	if (V > 10)
	{
		Helper(V);
	}
	Sink(0);
	Helper(V + 1);
}
