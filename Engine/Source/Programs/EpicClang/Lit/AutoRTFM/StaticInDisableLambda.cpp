// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ %linux_x64_options -fautortfm -fno-exceptions -Xclang -disable-llvm-passes -S -emit-llvm -O0 -o %t.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t.ll

// Static-locals inside AUTORTFM_DISABLE and AUTORTFM_OPEN lambdas must
// still be bracketed by the open-mode wrap (begin_mode + pre-hook +
// post-hook + end_mode) so the runtime sees the
// NonTransactionalScope transition.
//
// AUTORTFM_DISABLE is the shape produced by `UE_AUTORTFM_OPEN { ... };`
// and by a user writing `AutoRTFM::Open([] AUTORTFM_DISABLE { ... })`.
// AUTORTFM_OPEN is the shape produced by an explicit
// `AUTORTFM_OPEN [] { ... }` lambda or `AUTORTFM_OPEN` on a function.
//
// In both cases the lambda body runs in open mode at runtime - reached
// from closed code via the autortfm_open() runtime trampoline (disable)
// or the __RTFM.<name> trampoline (open) - so the runtime needs to be
// told "NonTransactionalScope" via the pre-hook, otherwise
// IsTransactional() returns true during the init body and breaks the
// invariant that static-local init runs as if outside any active
// transaction.
//
// Neither shape has a closed clone of the body, so the
// begin_mode / end_mode markers strip away at the InstrumentationPass
// stage and the pre/post hooks remain as direct calls to their open
// variants.

#include "AutoRTFM.h"

extern "C" int Ctor();
extern "C" void Dtor();

// Class template specialization reachable from MyStruct's implicit
// constructor. Its own non-trivial ctor forces the local MyStruct's
// implicit ctor to be non-trivial, which is the shape that triggers
// the static-init guarded-emission path in clang's CodeGen.
template <typename Tag>
struct TemplateMember
{
    TemplateMember() { Ctor(); }
    ~TemplateMember() { Dtor(); }
};

struct DisableTag {};
struct OpenTag {};

// Outer function is AUTORTFM_DISABLE so the direct invocation of the
// disable lambda matches the matrix-skip rule (disable -> disable).
// In real code the disable lambda would be reached via the
// autortfm_open() runtime trampoline inside AutoRTFM::Open; this
// stand-in keeps the test self-contained without invoking the runtime.
extern "C" AUTORTFM_DISABLE int OuterDisable()
{
    struct MyStruct final
    {
        TemplateMember<DisableTag> Member;
    };

    // CHECK-LABEL: define {{.*}}@"_ZZ12OuterDisableENK3$_{{[0-9]+}}clEv"(
    // CHECK:       call {{.*}} @autortfm_begin_mode(i32 3)
    // CHECK:       call void @autortfm_pre_static_local_initializer()
    // CHECK:       call void @_ZZ12OuterDisableEN8MyStructC2Ev
    // CHECK:       call void @autortfm_post_static_local_initializer()
    // CHECK:       call void @autortfm_end_mode({{.*}}, i32 3)
    auto Lambda = [] AUTORTFM_DISABLE
    {
        static MyStruct Singleton;
        return 42;
    };
    return Lambda();
}

// An AUTORTFM_OPEN lambda inside an enable outer function. The call
// site is bracketed with begin_mode(open) / end_mode(open) by the
// (enable -> open) matrix cell, and the lambda body itself runs in
// open mode. Its static-local init still needs the runtime hooks for
// the same reason as the disable case: the body can be reached while
// a transaction is on the stack.
extern "C" int OuterEnable()
{
    struct MyStruct final
    {
        TemplateMember<OpenTag> Member;
    };

    // CHECK-LABEL: define {{.*}}@"_ZZ11OuterEnableENK3$_{{[0-9]+}}clEv"(
    // CHECK:       call {{.*}} @autortfm_begin_mode(i32 3)
    // CHECK:       call void @autortfm_pre_static_local_initializer()
    // CHECK:       call void @_ZZ11OuterEnableEN8MyStructC2Ev
    // CHECK:       call void @autortfm_post_static_local_initializer()
    // CHECK:       call void @autortfm_end_mode({{.*}}, i32 3)
    auto Lambda = [] AUTORTFM_OPEN
    {
        static MyStruct Singleton;
        return 42;
    };
    return Lambda();
}
