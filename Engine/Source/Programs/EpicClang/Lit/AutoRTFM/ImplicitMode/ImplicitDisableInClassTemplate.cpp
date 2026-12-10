// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s

// AUTORTFM_IMPLICIT_DISABLE on a parameter should stamp the lambda call
// operator with disable so the frontend disabled-call validator allows the
// lambda body to call disabled functions.

#include "AutoRTFM.h"

[[clang::autortfm(autortfm_mode_disable)]] void DisabledCallee();

template<typename T>
struct FOuter
{
    [[clang::autortfm(autortfm_mode_enable)]] void Method()
    {
        AutoRTFM::OnCommit([this]
        {
            DisabledCallee();
        });
    }
};

void Force()
{
    FOuter<int> o;
    o.Method();
}
