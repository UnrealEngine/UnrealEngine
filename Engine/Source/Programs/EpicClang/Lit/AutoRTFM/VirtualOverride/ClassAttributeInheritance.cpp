// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// A class-level AUTORTFM_DISABLE propagates to its methods. An override
// in a sibling class without the attribute resolves to AUTORTFM_ENABLE,
// which is safe: a disabled base virtual can't be called from closed
// code, so the override's enable mode is irrelevant for closed dispatch.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s

#include "AutoRTFM/Defines.h"

struct AUTORTFM_DISABLE Base
{
    virtual void Foo() {}
};

struct Derived : Base
{
    void Foo() override {}
};
