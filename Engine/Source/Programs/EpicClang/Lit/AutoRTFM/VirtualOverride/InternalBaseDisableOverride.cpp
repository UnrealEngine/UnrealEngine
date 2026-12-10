// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// AUTORTFM_INTERNAL base + AUTORTFM_DISABLE override is safe: closed
// callers of an internal base virtual are bracketed by
// begin_mode(internal) / end_mode(internal) at the call site, so the
// dispatch runs in internal context. The disable override then runs as
// internal-context code; no closed-context lookup of the override
// happens, so the missing closed clone is irrelevant.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s

#include "AutoRTFM/Defines.h"

struct Base
{
    [[clang::autortfm(autortfm_mode_internal)]] virtual void Foo() {}
};

struct Derived : Base
{
    AUTORTFM_DISABLE void Foo() override {}
};
