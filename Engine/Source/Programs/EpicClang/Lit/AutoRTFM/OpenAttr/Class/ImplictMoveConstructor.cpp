// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

#include <utility>

class NonTrivial
{
public:
    NonTrivial(NonTrivial&&);
    ~NonTrivial();
};

// CHECK-LABEL: void @_ZN5ClassC2EOS_(
// CHECK:       ret

// CHECK-LABEL: void @__RTFM._ZN5ClassC2EOS_(
// CHECK:       call void @_ZN5ClassC2EOS_
// CHECK-NEXT:  call void @autortfm_maybe_throw()
// CHECK-NEXT:  ret
class AUTORTFM_OPEN Class
{
    NonTrivial NonTrivialMember;
};

extern "C" void Function(Class&& O)
{
	Class C{std::move(O)};
}
