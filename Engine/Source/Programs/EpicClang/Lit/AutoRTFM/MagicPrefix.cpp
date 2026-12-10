// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Magic prefix data is only emitted when AutoRTFM instrumentation is enabled.
// Merely switching a translation unit to EpicClang without -fautortfm must not
// attach prefix data to every function, as that bloats the binary. With
// -fautortfm, each function that has a closed clone carries the magic prefix
// data the runtime uses to recover that closed variant.

// RUN: clang++ -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options -check-prefixes=OFF
// RUN: clang++ -fno-exceptions -fautortfm %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options -check-prefixes=ON
// RUN: clang++ -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options -check-prefixes=OFF
// RUN: clang++ -fno-exceptions -fautortfm %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options -check-prefixes=ON
// RUN: clang-cl %windows_options /c -Xclang -emit-llvm /O2 /Fo%t_off.ll %s && FileCheck %s %filecheck_options -check-prefixes=OFF --input-file=%t_off.ll
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_on.ll %s && FileCheck %s %filecheck_options -check-prefixes=ON --input-file=%t_on.ll

// Without -fautortfm: Foo is defined with no prefix data and no closed clone.
// OFF: define {{.*}} @Foo(
// OFF-NOT: prefix
// OFF-NOT: __RTFM

// With -fautortfm: Foo carries magic prefix data referencing its closed clone,
// which is itself emitted.
// ON: define {{.*}} @Foo(
// ON-SAME: prefix i64 add (i64 {{.*}}ptrtoint (ptr @__RTFM.Foo to i64)
// ON: define {{.*}} @__RTFM.Foo(

extern "C" void Foo(int* P)
{
	*P = 42;
}
