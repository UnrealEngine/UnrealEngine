// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// A three-level chain. Layer A and Layer B both have mode AUTORTFM_ENABLE
// (the default), so A<->B is fine. Layer C overrides B with
// AUTORTFM_DISABLE. The error is reported at the direct B<->C edge.
// overridden_methods() only returns the immediate parent, so transitive
// chains are checked link-by-link.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM/Defines.h"

struct A
{
    virtual void Foo() {}
};

struct B : A
{
    void Foo() override {}
};

struct C : B
{
    // CHECK: TransitiveChain.cpp:[[# @LINE + 2]]:{{[0-9]+}}: error: function 'Foo' has AutoRTFM mode AUTORTFM_DISABLE but overrides function which has mode AUTORTFM_ENABLE
    // CHECK: TransitiveChain.cpp:[[# @LINE - 6]]:{{[0-9]+}}: note: overridden function 'Foo' declared here with mode AUTORTFM_ENABLE
    AUTORTFM_DISABLE void Foo() override {}
};
