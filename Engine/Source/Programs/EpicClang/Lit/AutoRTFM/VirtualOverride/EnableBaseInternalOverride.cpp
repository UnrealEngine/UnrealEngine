// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// AUTORTFM_ENABLE base + AUTORTFM_INTERNAL override is safe: closed
// dispatch goes through autortfm_lookup_function on the vtable slot,
// and EarlyPass's EmitModeTrampolinesForAddressTakes rewrites every
// non-call use of an internal-mode function (including its vtable
// entry) to a mode trampoline. The trampoline is an enable-mode wrapper
// that brackets the call with begin_mode(internal) / end_mode(internal),
// so the lookup succeeds and the internal body runs in internal context.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s

#include "AutoRTFM/Defines.h"

struct Base
{
    virtual void Foo() {}
};

struct Derived : Base
{
    [[clang::autortfm(autortfm_mode_internal)]] void Foo() override {}
};
