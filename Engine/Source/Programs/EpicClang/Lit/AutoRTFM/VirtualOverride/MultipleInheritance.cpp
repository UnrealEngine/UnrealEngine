// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// An override that overrides two bases with different modes (here
// AUTORTFM_DISABLE and AUTORTFM_ENABLE) is checked against each base
// independently. Both edges are safe under the validator's rule (only
// AUTORTFM_ENABLE base + AUTORTFM_DISABLE override is rejected): the
// disabled-base edge is safe because closed code can't statically call
// the disabled base, and the enabled-base edge matches.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s

#include "AutoRTFM/Defines.h"

struct BaseA
{
    AUTORTFM_DISABLE virtual void Foo() {}
};

struct BaseB
{
    virtual void Foo() {}
};

struct Derived : BaseA, BaseB
{
    void Foo() override {}
};
