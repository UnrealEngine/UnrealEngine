// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options

// Negative tests: boolean expressions that look superficially like a guard
// but don't actually establish open-only context. The validator must
// flag the disabled call in each case.

#include "AutoRTFM.h"

[[clang::autortfm(autortfm_mode_disable)]] void Disabled();
bool Other();

// `IsClosed() && other` then-arm requires IsClosed=true => CLOSED, so D()
// is NOT guarded.
// CHECK-DAG: error: call to AutoRTFM-disabled function 'Disabled' from AutoRTFM-enabled function 'AndClosedThen'
[[clang::autortfm(autortfm_mode_enable)]] void AndClosedThen()
{
    if (AutoRTFM::IsClosed() && Other())
    {
        Disabled();
    }
}

// `P || !IsClosed()` then-arm reachable via P=true regardless of mode, so D() is NOT guarded.
// CHECK-DAG: error: call to AutoRTFM-disabled function 'Disabled' from AutoRTFM-enabled function 'OrNegated'
[[clang::autortfm(autortfm_mode_enable)]] void OrNegated()
{
    if (Other() || !AutoRTFM::IsClosed())
    {
        Disabled();
    }
}

// `IsClosed() || other` else-arm: reaching else requires both false, so
// `!IsClosed()` holds; else-arm IS open and would allow D(). But the
// then-arm is NOT open (could be reached when other=true and !IsClosed).
// CHECK-DAG: error: call to AutoRTFM-disabled function 'Disabled' from AutoRTFM-enabled function 'OrIsClosedThen'
[[clang::autortfm(autortfm_mode_enable)]] void OrIsClosedThen()
{
    if (AutoRTFM::IsClosed() || Other())
    {
        Disabled();   // not guaranteed open
    }
}
