// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=autortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=autortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options

// Coverage works together with the open-write sanitizer. The open variant holds
// no marks, and every write in it is reported to the sanitizer. The closed
// variant marks its own flag and that of the body inlined into it without
// reporting either mark, records its own writes, and reports the write that the
// open function inlined into it makes.

// CHECK-LABEL: define {{.*}} void @Closed(
// CHECK-NOT:     $covered
// CHECK:         call void @autortfm_sanitizer_open_write(ptr %[[P:[0-9a-zA-Z_.]+]], i64 4)
// CHECK-NEXT:    store i32 2, ptr %[[P]]
// CHECK:         call void @autortfm_sanitizer_open_write(ptr %[[Q:[0-9a-zA-Z_.]+]], i64 4)
// CHECK-NEXT:    store i32 1, ptr %[[Q]]
// CHECK-NOT:     $covered
// CHECK:       {{^}}}

// CHECK-LABEL: define {{.*}} void @__RTFM.Closed(
// CHECK-DAG:     getelementptr i8, ptr @"__RTFM.$covered.Closed"
// CHECK-DAG:     getelementptr i8, ptr @"__RTFM.$covered._Z6HelperPi"
// CHECK-NOT:     autortfm_sanitizer_open_write
// CHECK:         call void @autortfm_record_write_4(ptr {{[^%]*}}%[[P:[0-9a-zA-Z_.]+]])
// CHECK-NEXT:    store i32 2, ptr %[[P]]
// CHECK:         call void @autortfm_sanitizer_open_write(ptr %[[Q:[0-9a-zA-Z_.]+]], i64 4)
// CHECK-NEXT:    store i32 1, ptr %[[Q]]
// CHECK:         call void @autortfm_maybe_throw()
// CHECK:       {{^}}}

#include "AutoRTFM.h"

[[clang::autortfm(autortfm_mode_open), clang::always_inline]]
inline void OpenAssign(int* Pointer, int Value)
{
	*Pointer = Value;
}

inline void Helper(int* Pointer)
{
	*Pointer = 2;
}

extern "C" void Closed(int* P, int* Q)
{
	Helper(P);
	OpenAssign(Q, 1);
}
