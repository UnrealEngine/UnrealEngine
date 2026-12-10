// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_x64_options -S -emit-llvm -O2 -o %t.x64.ll %s
// RUN: opt -passes=verify -disable-output %t.x64.ll
// RUN: FileCheck %s %filecheck_options --input-file=%t.x64.ll -check-prefixes=CHECK,ELF
// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_aarch64_options -S -emit-llvm -O2 -o %t.arm64.ll %s
// RUN: opt -passes=verify -disable-output %t.arm64.ll
// RUN: FileCheck %s %filecheck_options --input-file=%t.arm64.ll -check-prefixes=CHECK,ELF
// RUN: clang-cl %windows_options -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage /c -Xclang -emit-llvm /O2 /Fo%t.win.ll %s
// RUN: opt -passes=verify -disable-output %t.win.ll
// RUN: FileCheck %s %filecheck_options --input-file=%t.win.ll -check-prefixes=CHECK,COFF
// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_x64_options -S -emit-llvm -O2 -DNO_FLAGS -o - %s | FileCheck %s %filecheck_options -check-prefixes=NONE

// A translation unit that emits coverage flags also emits one copy of each
// object its image needs to register those flags with the runtime, and one copy
// of the image's sentinel flag. Every copy is a hidden linkonce_odr definition
// in a comdat of its own, so a link keeps exactly one per image and no image
// ever binds to another image's copy.

// The image's bias, which every closed variant in the image adds to a flag's
// address, starts at zero.
// CHECK-DAG: $"__RTFM.$coverage_bias" = comdat any
// CHECK-DAG: @"__RTFM.$coverage_bias" = linkonce_odr hidden global i64 0, comdat, align 8

// The image's flags are bounded by the section bounds the ELF linker
// synthesizes, declared hidden so that each image reaches its own.
// ELF-DAG: @__start___autortfm_coverage = external hidden global i8
// ELF-DAG: @__stop___autortfm_coverage = external hidden global i8

// COFF synthesizes no bounds, so a bracketing byte sorts before the flags and
// another after them.
// COFF-DAG: $"__RTFM.$coverage_begin" = comdat any
// COFF-DAG: $"__RTFM.$coverage_end" = comdat any
// COFF-DAG: @"__RTFM.$coverage_begin" = linkonce_odr hidden global i8 -1, section ".artfmc$A", comdat, align 1
// COFF-DAG: @"__RTFM.$coverage_end" = linkonce_odr hidden global i8 -1, section ".artfmc$Z", comdat, align 1

// The image record holds the layout version, the bounds of the image's flags and
// the addresses of the image's bias and sentinel, with the runtime's fields
// zeroed. The first flag on COFF is one past the opening bracket.
// CHECK-DAG: $"__RTFM.$coverage_image" = comdat any
// ELF-DAG:  @"__RTFM.$coverage_image" = linkonce_odr hidden global { i32, i32, ptr, ptr, ptr, ptr, ptr, ptr } { i32 2, i32 0, ptr @__start___autortfm_coverage, ptr @__stop___autortfm_coverage, ptr @"__RTFM.$coverage_bias", ptr @"__RTFM.$coverage_sentinel", ptr null, ptr null }, comdat, align 8
// COFF-DAG: @"__RTFM.$coverage_image" = linkonce_odr hidden global { i32, i32, ptr, ptr, ptr, ptr, ptr, ptr } { i32 2, i32 0, ptr getelementptr {{.*}}(i8, ptr @"__RTFM.$coverage_begin", i64 1), ptr @"__RTFM.$coverage_end", ptr @"__RTFM.$coverage_bias", ptr @"__RTFM.$coverage_sentinel", ptr null, ptr null }, comdat, align 8

// The image's sentinel is one more flag byte among the image's flags, starting
// at the same value as every flag. It belongs to no function, and nothing marks
// it.
// CHECK-DAG: $"__RTFM.$coverage_sentinel" = comdat any
// ELF-DAG:   @"__RTFM.$coverage_sentinel" = linkonce_odr hidden global i8 -1, section "__autortfm_coverage", comdat, align 1
// COFF-DAG:  @"__RTFM.$coverage_sentinel" = linkonce_odr hidden global i8 -1, section ".artfmc$M", comdat, align 1

// The registering constructor and the sentinel are kept even though nothing
// references them, and the constructor's table entry is keyed to its comdat so
// that it runs once per image.
// CHECK-DAG: @llvm.used = appending global [2 x ptr] {{\[ptr @"__RTFM.\$coverage_register", ptr @"__RTFM.\$coverage_sentinel"\]|\[ptr @"__RTFM.\$coverage_sentinel", ptr @"__RTFM.\$coverage_register"\]}}
// CHECK-DAG: @llvm.global_ctors = appending global [{{[0-9]+}} x { i32, ptr, ptr }] [{{.*}}{ i32 0, ptr @"__RTFM.$coverage_register", ptr @"__RTFM.$coverage_register" }

// The constructor registers the record and arranges for it to be unregistered
// when the image is unloaded or the process exits.
// CHECK-DAG: $"__RTFM.$coverage_register" = comdat any
// CHECK-DAG: $"__RTFM.$coverage_unregister" = comdat any
// CHECK:     define linkonce_odr hidden void @"__RTFM.$coverage_unregister"(){{.*}} comdat
// CHECK:       call void @autortfm_coverage_unregister_image(ptr {{.*}}@"__RTFM.$coverage_image")
// CHECK:     define linkonce_odr hidden void @"__RTFM.$coverage_register"(){{.*}} comdat
// CHECK:       call void @autortfm_coverage_register_image(ptr {{.*}}@"__RTFM.$coverage_image")
// CHECK:       call i32 @atexit(ptr {{.*}}@"__RTFM.$coverage_unregister")

// Neither function has a closed variant, and neither records its own coverage.
// CHECK-NOT: @"__RTFM.__RTFM.$coverage_
// CHECK-NOT: $covered.__RTFM.$coverage_

// A translation unit with no flags has nothing to register.
// NONE-NOT: $coverage_

#ifndef NO_FLAGS
extern "C" void Enabled(int* P)
{
	*P = 1;
}
#else
#include "AutoRTFM.h"

extern "C" AUTORTFM_DISABLE void Disabled(int* P)
{
	*P = 2;
}
#endif
