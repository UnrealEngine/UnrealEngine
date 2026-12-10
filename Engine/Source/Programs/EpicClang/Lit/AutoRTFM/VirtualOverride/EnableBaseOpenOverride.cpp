// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// An AUTORTFM_OPEN override of an AUTORTFM_ENABLE base is permitted
// without any opt-in attribute: the override has a closed clone (the
// open trampoline) so the runtime lookup succeeds, and the override
// author explicitly chose open semantics. The EarlyPass's
// RewireOpenFunctionAddressTakes also redirects the vtable slot to a
// marker-bracketed wrapper, so the devirtualization+inlining hazard
// that would otherwise corrupt the closed clone is closed - see
// lit/VirtualOverride/DevirtualizedOpenOverride.cpp for the
// regression test of that fix.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s

#include "AutoRTFM/Defines.h"

struct Base
{
    virtual void Foo() {}
};

struct Derived : Base
{
    AUTORTFM_OPEN void Foo() override {}
};
