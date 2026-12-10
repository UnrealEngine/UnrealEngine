// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// AUTORTFM_INTERNAL base + AUTORTFM_OPEN override is safe: closed
// callers of an internal base virtual are bracketed with
// begin_mode(internal) / end_mode(internal) at the call site, so the
// dispatch runs in internal context. The open override's body is
// reached via the open vtable; the override's own mode is irrelevant
// to the closed caller.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s

#include "AutoRTFM/Defines.h"

struct Base
{
    [[clang::autortfm(autortfm_mode_internal)]] virtual void Foo() {}
};

struct Derived : Base
{
    AUTORTFM_OPEN void Foo() override {}
};
