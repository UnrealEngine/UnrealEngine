// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The user-reported crash case: a base virtual is implicitly AUTORTFM_ENABLE
// (the default mode) and its override is AUTORTFM_DISABLE. Without
// validation this compiles cleanly and crashes at runtime when closed code
// dispatches through the base pointer and autortfm_lookup_function returns
// null for the missing closed clone.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM/Defines.h"

struct Base
{
    virtual void Foo() {}
};

struct Derived : Base
{
    // CHECK: EnableBaseDisableOverride.cpp:[[# @LINE + 2]]:{{[0-9]+}}: error: function 'Foo' has AutoRTFM mode AUTORTFM_DISABLE but overrides function which has mode AUTORTFM_ENABLE
    // CHECK: EnableBaseDisableOverride.cpp:[[# @LINE - 6]]:{{[0-9]+}}: note: overridden function 'Foo' declared here with mode AUTORTFM_ENABLE
    AUTORTFM_DISABLE void Foo() override {}
};
