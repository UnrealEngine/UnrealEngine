// Copyright Epic Games, Inc. All Rights Reserved.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

class NonTrivial
{
public:
    NonTrivial(const NonTrivial&);
    ~NonTrivial();
};

// CHECK-LABEL: void @_ZN5ClassC2ERKS_(
// CHECK:       ret

// CHECK-LABEL: void @__RTFM._ZN5ClassC2ERKS_(
// CHECK:       call void @_ZN5ClassC2ERKS_
// CHECK-NEXT:  call void @autortfm_maybe_throw()
// CHECK-NEXT:  ret
class AUTORTFM_OPEN Class
{
    NonTrivial NonTrivialMember;
};

extern "C" void Function(const Class& O)
{
	Class C{O};
}
