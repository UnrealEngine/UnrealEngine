// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Every override mode exactly matches its base. No diagnostic should
// fire. Intentionally not using FileCheck: the test passes iff clang
// returns 0.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s

#include "AutoRTFM/Defines.h"

struct Base
{
    virtual void Enabled() {}
    AUTORTFM_DISABLE virtual void Disabled() {}
    AUTORTFM_OPEN virtual void Open() {}
    [[clang::autortfm(autortfm_mode_internal)]] virtual void Internal() {}
};

struct Derived : Base
{
    void Enabled() override {}
    AUTORTFM_DISABLE void Disabled() override {}
    AUTORTFM_OPEN void Open() override {}
    [[clang::autortfm(autortfm_mode_internal)]] void Internal() override {}
};
