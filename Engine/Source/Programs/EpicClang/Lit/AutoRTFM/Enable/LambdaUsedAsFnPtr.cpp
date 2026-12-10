// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options --check-prefixes "LINUX_CHECK"
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options  --check-prefixes "LINUX_CHECK"
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options  --check-prefixes "LINUX_CHECK"
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options  --check-prefixes "LINUX_CHECK"
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options  --check-prefixes "LINUX_CHECK"
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options  --check-prefixes "LINUX_CHECK"
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s && FileCheck %s %filecheck_options --input-file=%t_winOd.ll --check-prefixes "WINDOWS_CHECK"
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O1 /Fo%t_winO1.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO1.ll --check-prefixes "WINDOWS_CHECK"
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO2.ll --check-prefixes "WINDOWS_CHECK"

#include "AutoRTFM.h"

AUTORTFM_ENABLE void TakesFunctionPointer(void(*)());

// Test that the AutoRTFM mode on the lambda is used (and not the outer function
// AutoRTFM mode), for the static __invoke function generated to wrap a lambda,
// when that lambda is used as a C function pointer.

// LINUX_CHECK:   __RTFM._ZZ8DisabledEN3$_08__invokeEv
// WINDOWS_CHECK: __RTFM.?__invoke@<lambda_0>@?0??Disabled@@9@CA?A?<auto>@@XZ
extern "C" AUTORTFM_DISABLE void Disabled()
{
    TakesFunctionPointer([] AUTORTFM_ENABLE {});
}
