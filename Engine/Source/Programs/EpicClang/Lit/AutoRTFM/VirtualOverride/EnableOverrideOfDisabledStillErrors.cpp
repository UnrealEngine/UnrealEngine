// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// A three-level chain: A (enable, with may-disable opt-in), B (disable
// override of A, accepted via the opt-in), and C (enable override of B).
// The B->C edge is a disable-base + enable-override, which is safe -
// closed code can't statically call B::Foo, so the C override's enable
// mode is unreachable from closed context. The chain compiles cleanly.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s

#include "AutoRTFM/Defines.h"

struct A
{
    AUTORTFM_OVERRIDE_MAY_DISABLE virtual void Foo() {}
};

struct B : A
{
    AUTORTFM_DISABLE void Foo() override {}
};

struct C : B
{
    void Foo() override {}
};
