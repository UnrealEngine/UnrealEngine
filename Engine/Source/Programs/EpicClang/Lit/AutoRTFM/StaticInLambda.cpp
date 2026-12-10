// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ %linux_x64_options -fautortfm -fno-exceptions -Xclang -disable-llvm-passes -S -emit-llvm -O0 -o %t.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t.ll

// A static-local inside an AUTORTFM_ENABLE lambda whose enclosing function is
// AUTORTFM_DISABLE must be bracketed by the open-mode wrap
// (autortfm_begin_mode + pre-hook + post-hook + end_mode).

#include "AutoRTFM.h"

extern "C" int Ctor();
extern "C" void Dtor();

// A class template specialization reachable from MyStruct's implicit
// constructor. Its own non-trivial ctor is enough to force the local
// MyStruct's implicit ctor to be non-trivial, which is the shape that
// triggers the static-init guarded-emission path in clang's CodeGen.
template <typename Tag>
struct TemplateMember
{
    TemplateMember() { Ctor(); }
    ~TemplateMember() { Dtor(); }
};

struct TagType {};

extern "C" AUTORTFM_DISABLE int OuterFunction()
{
    // MyStruct is a local class. Its implicit ctor inherits disable
    // from OuterFunction via the lexical/semantic ancestry walk.
    struct MyStruct final
    {
        TemplateMember<TagType> Member;
    };

    // The lambda's call operator carries AUTORTFM_ENABLE. The static
    // local Singleton's init runs in the lambda's call op, so the
    // wrap must fire with the lambda's mode (enable), not the outer
    // function's mode (disable).
    //
    // The CHECK-LABEL anchors to the lambda's call op (Itanium
    // mangling: `_ZZ<outer-fn>EN K 3$_<lambda-index> cl Ev`). The
    // RUN line uses -disable-llvm-passes so the begin_mode/end_mode
    // markers are visible (they would otherwise be stripped by
    // ConvertModeMarkers in the open variant).
    //
    // CHECK-LABEL: define {{.*}}@"_ZZ13OuterFunctionENK3$_{{[0-9]+}}clEv"(
    // CHECK:       call {{.*}} @autortfm_begin_mode(i32 3)
    // CHECK:       call void @autortfm_pre_static_local_initializer()
    // CHECK:       call void @_ZZ13OuterFunctionEN8MyStructC2Ev
    // CHECK:       call void @autortfm_post_static_local_initializer()
    // CHECK:       call void @autortfm_end_mode({{.*}}, i32 3)
    auto Lambda = [] AUTORTFM_ENABLE
    {
        static MyStruct Singleton;
        return 42;
    };
    return Lambda();
}
