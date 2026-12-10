// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ %linux_x64_options -fautortfm -fno-exceptions -Xclang -disable-llvm-passes -S -emit-llvm -O0 -o %t.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t.ll

#include "AutoRTFM.h"

AUTORTFM_OPEN void OpenCallee();

extern "C" AUTORTFM_DISABLE int OuterFunction()
{
    // The lambda's call operator carries AUTORTFM_ENABLE. The call
    // to OpenCallee() is an enable -> open transition and must be
    // bracketed by autortfm_begin_mode(open) / autortfm_end_mode.

    // CHECK-LABEL: define {{.*}}@"_ZZ13OuterFunctionENK3$_{{[0-9]+}}clEv"(
    // CHECK:       call {{.*}} @autortfm_begin_mode(i32 3)
    // CHECK:       call void @_Z10OpenCalleev()
    // CHECK:       call void @autortfm_end_mode({{.*}}, i32 3)
    auto Lambda = [] AUTORTFM_ENABLE
    {
        OpenCallee();
        return 1;
    };
    return Lambda();
}
