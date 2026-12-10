// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// AUTORTFM_DISABLE base + AUTORTFM_INTERNAL override is safe: closed
// code can't statically call a disabled base virtual
// (ValidateDisabledCalls rejects it at compile time), so the dispatch
// never reaches the override from closed context. Open callers reach
// the internal override directly through the open vtable.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s

#include "AutoRTFM/Defines.h"

struct Base
{
    AUTORTFM_DISABLE virtual void Foo() {}
};

struct Derived : Base
{
    [[clang::autortfm(autortfm_mode_internal)]] void Foo() override {}
};
