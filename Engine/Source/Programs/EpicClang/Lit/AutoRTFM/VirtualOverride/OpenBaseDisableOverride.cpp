// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// AUTORTFM_OPEN base + AUTORTFM_DISABLE override is safe: closed callers
// of an open base virtual are bracketed by begin_mode(open) / end_mode(open)
// at the call site (CodeGen's BeginCallSiteMarker uses the static target
// FunctionDecl), so the dispatch happens in open context. The disable
// override then runs as open code; no closed-context lookup ever consults
// the override's vtable entry, so the missing closed clone for the
// disable override doesn't matter.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s

#include "AutoRTFM/Defines.h"

struct Base
{
    AUTORTFM_OPEN virtual void Foo() {}
};

struct Derived : Base
{
    AUTORTFM_DISABLE void Foo() override {}
};
