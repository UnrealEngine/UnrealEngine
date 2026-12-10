// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// AUTORTFM_OVERRIDE_MAY_DISABLE on a base virtual explicitly permits
// disabled overrides. The validator should accept the mismatch without
// emitting a diagnostic.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s

#include "AutoRTFM/Defines.h"

struct Base
{
    AUTORTFM_OVERRIDE_MAY_DISABLE virtual void Foo() {}
};

struct Derived : Base
{
    AUTORTFM_DISABLE void Foo() override {}
};

// Pure-virtual base with the opt-in also works.
struct PureBase
{
    AUTORTFM_OVERRIDE_MAY_DISABLE virtual void Bar() = 0;
};

struct ConcreteDerived : PureBase
{
    AUTORTFM_DISABLE void Bar() override {}
};
