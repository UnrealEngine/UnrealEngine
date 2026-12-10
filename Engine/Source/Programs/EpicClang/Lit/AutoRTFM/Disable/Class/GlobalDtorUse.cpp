// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that global destructors are excluded from disabled-function validation,
// just like global constructors. Global dtors run outside any transaction.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

// CHECK-NOT: @__RTFM.ExternalFunction()
extern "C" void ExternalFunction();

class Class
{
public:
    AUTORTFM_DISABLE [[clang::noinline]] Class()
    {
        ExternalFunction();
    }
    AUTORTFM_DISABLE [[clang::noinline]] ~Class()
    {
        ExternalFunction();
    }
};

// Global variable — its constructor AND destructor are called from
// llvm.global_ctors / llvm.global_dtors. Neither should produce errors.
Class GlobalVariable;
