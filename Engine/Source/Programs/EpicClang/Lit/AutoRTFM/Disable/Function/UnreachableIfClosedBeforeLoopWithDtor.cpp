// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options

// AutoRTFM::UnreachableIfClosed() at the top of an enclosing scope must
// propagate open-only state to every downstream element, including the
// implicit destructor edge of a local RAII object constructed in a
// nested scope inside a loop. The destructor is a member of a class-
// template specialization, so when the using function is recorded its
// body may not have been instantiated yet. PreScan must still see that
// implicit destructor edge as a potentially-disabled callee so the
// guard analysis runs and marks the edge open-only.

#include "AutoRTFM.h"

struct AUTORTFM_DISABLE DisabledResource
{
    void Release() {}
};

// Template -> destructor is infer; it calls a disabled member, so the
// destructor will resolve to disable via infer resolution.
template <typename T>
struct ScopedGuard
{
    T* Resource;
    ScopedGuard(T* R) : Resource(R) {}
    ~ScopedGuard() { Resource->Release(); }
};

extern "C" bool Predicate();
extern "C" void Work();

// CHECK: void @__RTFM.GuardedLoopWithScopedGuard(
extern "C" void GuardedLoopWithScopedGuard(DisabledResource* R)
{
    if (!Predicate())
    {
        AutoRTFM::UnreachableIfClosed("Trap before loop");

        bool bDone = false;
        do
        {
            if (Predicate())
            {
                Work();
            }
            {
                ScopedGuard<DisabledResource> G(R);
                if (Predicate())
                {
                    bDone = true;
                }
            } // ~ScopedGuard runs here; must be guarded by the trap above.
        } while (!bDone);
    }
}
