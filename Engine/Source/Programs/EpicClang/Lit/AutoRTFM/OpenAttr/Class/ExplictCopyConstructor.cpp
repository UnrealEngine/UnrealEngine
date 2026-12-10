// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

class AUTORTFM_OPEN Class
{
public:
    Class(const Class&) { AnExternalFunction(); }
};

// The method is inlined into Function() and DCE'd at O3.
// Verify the caller's closed clone: open body is NOT instrumented, maybe_throw() on return.
// CHECK-LABEL: void @__RTFM.Function(
// CHECK-NOT:   autortfm_record_write
// CHECK:       call void @AnExternalFunction
// CHECK:       call void @autortfm_maybe_throw()
// CHECK:       ret

extern "C" void Function(const Class& O)
{
	Class C{O};
}
