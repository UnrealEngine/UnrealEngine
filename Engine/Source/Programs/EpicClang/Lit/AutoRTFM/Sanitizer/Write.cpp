// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsanitize=autortfm -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsanitize=autortfm -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsanitize=autortfm -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options --check-prefixes "CHECK-OPT"
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsanitize=autortfm -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options --check-prefixes "CHECK-OPT"
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsanitize=autortfm -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options --check-prefixes "CHECK-OPT"
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsanitize=autortfm -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options --check-prefixes "CHECK-OPT"
// RUN: clang-cl %windows_options -fautortfm /c -fsanitize=autortfm -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s && FileCheck %s %filecheck_options --input-file=%t_winOd.ll
// RUN: clang-cl %windows_options -fautortfm /c -fsanitize=autortfm -Xclang -emit-llvm /O1 /Fo%t_winO1.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO1.ll --check-prefixes "CHECK-OPT"
// RUN: clang-cl %windows_options -fautortfm /c -fsanitize=autortfm -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO2.ll --check-prefixes "CHECK-OPT"

#include "AutoRTFM/Constants.h"
#include <cstdint>
#include <cstdlib>

// CHECK-LABEL: define dso_local void @WriteToPtr 
// CHECK:       call void @autortfm_sanitizer_open_write(ptr %[[Ptr:[0-9a-zA-Z_.]+]], i64 4)
// CHECK:       store i32 42, ptr %[[Ptr]]
// CHECK:       ret void

// CHECK-LABEL: define dso_local void @__RTFM.WriteToPtr
// CHECK-NOT:   @autortfm_sanitizer_open_write
// CHECK:       ret void
extern "C" void WriteToPtr(uint32_t* Ptr)
{
    *Ptr = 42;
}

// CHECK-OPT-LABEL: define dso_local void @WriteToMalloc
// CHECK-OPT-NOT:   @autortfm_sanitizer_open_write
// CHECK-OPT:       ret void

// CHECK-LABEL: define dso_local void @__RTFM.WriteToMalloc
// CHECK-NOT:   @autortfm_sanitizer_open_write
// CHECK:       ret void
extern "C" void WriteToMalloc()
{
    uint32_t* HeapAllocation = reinterpret_cast<uint32_t*>(malloc(sizeof(uint32_t)));
    *HeapAllocation = 42;
}

// CHECK-OPT-LABEL: define dso_local void @WriteToNew 
// CHECK-OPT-NOT:   @autortfm_sanitizer_open_write
// CHECK-OPT:       ret void

// CHECK-LABEL: define dso_local void @__RTFM.WriteToNew
// CHECK-NOT:   @autortfm_sanitizer_open_write
// CHECK:       ret void
extern "C" void WriteToNew()
{
    uint32_t* HeapAllocation = new uint32_t;
    *HeapAllocation = 42;
}

// CHECK-OPT-LABEL: define dso_local void @WriteToStack 
// CHECK-OPT-NOT:   @autortfm_sanitizer_open_write
// CHECK-OPT:       ret void

// CHECK-LABEL: define dso_local void @__RTFM.WriteToStack
// CHECK-NOT:   @autortfm_sanitizer_open_write
// CHECK:       ret void
extern "C" void WriteToStack()
{
    uint32_t StackAllocation;
    StackAllocation = 42;
}

// CHECK-LABEL: define dso_local void @Disable 
// CHECK:       call void @autortfm_sanitizer_open_write(ptr %[[Ptr:[0-9a-zA-Z_.]+]], i64 4)
// CHECK:       store i32 42, ptr %[[Ptr]]
// CHECK:       ret void
extern "C" [[clang::autortfm(autortfm_mode_disable)]] void Disable(uint32_t* Ptr)
{
    *Ptr = 42;
}

// CHECK-LABEL: define dso_local void @DisableNoSanitize 
// CHECK-NOT:   @autortfm_sanitizer_open_write
// CHECK:       ret void
extern "C" [[clang::autortfm(autortfm_mode_disable), clang::autortfm_no_sanitize]] void DisableNoSanitize(uint32_t* Ptr)
{
    *Ptr = 42;
}

// CHECK-LABEL: define dso_local void @Internal 
// CHECK-NOT:   @autortfm_sanitizer_open_write
// CHECK:       ret void
extern "C" [[clang::autortfm(autortfm_mode_internal)]] void Internal(uint32_t* Ptr)
{
    *Ptr = 42;
}
