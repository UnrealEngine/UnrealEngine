// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fexceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options

// Tests AutoRTFM's emission of static-local initializers in the presence
// of C++ exceptions. The frontend brackets the init body with
// autortfm_pre/post_static_local_initializer hooks plus
// autortfm_begin_mode(open)/autortfm_end_mode(open). If the init body
// throws, the unwind path runs the end_mode + post-hook cleanup followed
// by __cxa_guard_abort and then propagates the exception.

extern bool ShouldThrow();
extern void Destructor();

struct FMayThrow
{
    FMayThrow()
    {
        if (ShouldThrow()) { throw(42); }
    }
};

struct FCallDestructor
{
    ~FCallDestructor()
    {
        Destructor();
    }
};

// The function has the standard guard sequence: load + cmp + branch + acquire.
// CHECK-LABEL: @_Z18StaticInitWithDtorv()
// CHECK:    personality ptr @__gxx_personality_v0
//
// CHECK:  call i32 @__cxa_guard_acquire
//
// Init body: pre hook, then the (potentially-throwing) constructor invoke,
// then post hook, then release.
// CHECK:  call void @autortfm_pre_static_local_initializer()
// CHECK:  invoke void @_ZN9FMayThrowC2Ev
// CHECK:  call void @autortfm_post_static_local_initializer()
// CHECK:  call void @__cxa_guard_release
//
// On the unwind path from the throwing constructor, we land on a
// landingpad. The cleanup invokes __cxa_guard_abort to undo the
// guard and propagate the exception. The autortfm post hook is also
// invoked on unwind via the EHCleanup pushed by the frontend wrap.
// CHECK:  landingpad
// CHECK:  call void @__cxa_guard_abort
//
// The dtor of FCallDestructor is registered to fire on exit.
// CHECK:  invoke void @_Z10Destructorv()
// CHECK-NOT:   $autortfm_static_init
void* StaticInitWithDtor()
{
    FCallDestructor Dtor;
    static FMayThrow MayThrow;
    return &MayThrow;
}
