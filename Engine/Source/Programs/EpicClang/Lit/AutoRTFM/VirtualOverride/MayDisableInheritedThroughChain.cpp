// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// AUTORTFM_OVERRIDE_MAY_DISABLE on the topmost base permits disabled
// overrides anywhere in the chain. An intermediate non-disabled override
// does not need to re-annotate. Mirrors the real-world AutomationTest
// pattern: FAutomationTestBase::RunTest carries the attribute, an
// intermediate test class overrides without an attribute, and a leaf
// test class overrides with AUTORTFM_DISABLE.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s

#include "AutoRTFM/Defines.h"

struct Base
{
    AUTORTFM_OVERRIDE_MAY_DISABLE virtual void Foo() {}
};

struct Mid : Base
{
    void Foo() override {}
};

struct Leaf : Mid
{
    AUTORTFM_DISABLE void Foo() override {}
};
