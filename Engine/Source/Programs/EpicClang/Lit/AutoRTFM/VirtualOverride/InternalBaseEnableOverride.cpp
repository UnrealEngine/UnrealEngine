// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// AUTORTFM_INTERNAL base + AUTORTFM_ENABLE override is safe: closed
// callers of an internal base virtual are bracketed by
// begin_mode(internal) / end_mode(internal) at the call site
// (BeginCallSiteMarker uses the static target FunctionDecl), so the
// dispatch happens in internal context. The enable override is called
// directly through the open vtable - the closed clone is never consulted.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s

#include "AutoRTFM/Defines.h"

struct Base
{
    [[clang::autortfm(autortfm_mode_internal)]] virtual void Foo() {}
};

struct Derived : Base
{
    void Foo() override {}
};
