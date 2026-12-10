// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// AUTORTFM_OVERRIDE_MAY_DISABLE applied to a class propagates to every
// virtual that class declares. Disabled overrides of any of those
// virtuals should be accepted, matching the lexical scoping rules used
// by AUTORTFM_ENABLE / AUTORTFM_DISABLE / AUTORTFM_NO_SANITIZE.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s

#include "AutoRTFM/Defines.h"

struct AUTORTFM_OVERRIDE_MAY_DISABLE Base
{
    virtual void Foo() {}
    virtual void Bar() {}
};

struct Derived : Base
{
    AUTORTFM_DISABLE void Foo() override {}
    AUTORTFM_DISABLE void Bar() override {}
};

// The attribute on the base class still permits disabled overrides
// across a multi-level hierarchy, the same way the attribute on a
// single base virtual does.
struct AUTORTFM_OVERRIDE_MAY_DISABLE PureBase
{
    virtual void Baz() = 0;
};

struct Mid : PureBase
{
    void Baz() override {}
};

struct Leaf : Mid
{
    AUTORTFM_DISABLE void Baz() override {}
};
