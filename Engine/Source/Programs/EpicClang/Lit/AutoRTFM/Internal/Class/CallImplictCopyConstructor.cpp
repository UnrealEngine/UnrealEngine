// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

class NonTrivial
{
public:
    NonTrivial(const NonTrivial&);
    ~NonTrivial();
};

class [[clang::autortfm(autortfm_mode_internal)]] Class
{
    NonTrivial NonTrivialMember;
};

// CHECK-LABEL: void @Function(
// CHECK:       call void @_ZN5ClassC2ERKS_
// CHECK:       ret

// CHECK-LABEL: void @__RTFM.Function(
// CHECK:       call void @_ZN5ClassC2ERKS_
// CHECK:       ret
extern "C" void Function(const Class& O)
{
	Class C{O};
}
