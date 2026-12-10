// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ %linux_x64_options -fautortfm -fno-exceptions -S -emit-llvm -O0 -o %t.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t.ll

// ConvertModeMarkers strips begin_mode / end_mode by RAUW'ing the begin_mode
// return value (the EH-threading handle) to PoisonValue.
// That leaves the frontend's slot pattern as:
//     alloca ptr
//     store ptr poison, ptr %slot
//     load ptr, ptr %slot     ; result unused after end_mode is erased
// CleanupDeadMarkerSlots erases the whole dead chain. This test
// ensures that no `poison` value escapes into shipping IR after the
// full pipeline (including ConvertModeMarkers + CleanupDeadMarkerSlots)
// has run.

#include "AutoRTFM.h"

AUTORTFM_OPEN void OpenCallee1();
AUTORTFM_OPEN void OpenCallee2();

extern "C" AUTORTFM_DISABLE int OuterFunction()
{
    // CHECK-LABEL: define {{.*}}@"_ZZ13OuterFunctionENK3$_{{[0-9]+}}clEv"(
    // CHECK-NOT:   poison
    auto Lambda = [] AUTORTFM_ENABLE
    {
        OpenCallee1();
        OpenCallee2();
        return 1;
    };
    return Lambda();
}
