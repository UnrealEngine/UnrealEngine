// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// AUTORTFM_OPEN base + AUTORTFM_ENABLE override is safe: closed callers
// of an open base virtual are bracketed by begin_mode(open) / end_mode(open)
// at the call site, so the dispatch runs in open context. The enable
// override's open variant is called through the open vtable - the closed
// clone is never consulted - so the override's body runs in open mode
// regardless of its own declared mode.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s

#include "AutoRTFM/Defines.h"

struct Base
{
    AUTORTFM_OPEN virtual void Foo() {}
};

struct Derived : Base
{
    void Foo() override {}
};
