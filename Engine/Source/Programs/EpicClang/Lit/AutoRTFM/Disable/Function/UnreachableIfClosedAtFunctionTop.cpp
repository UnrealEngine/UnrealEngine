// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s

// AutoRTFM::UnreachableIfClosed() at the top of an enable function
// should make the entire function body open-only, including code after a
// control-flow split (e.g. an early-return if-statement). The validator
// must allow disabled callees throughout the body.

#include "AutoRTFM.h"

[[clang::autortfm(autortfm_mode_disable)]] bool EarlyCheck();
[[clang::autortfm(autortfm_mode_disable)]] void LateWork();

[[clang::autortfm(autortfm_mode_enable)]] void Enabled()
{
    AutoRTFM::UnreachableIfClosed();

    if (EarlyCheck())
    {
        return;
    }

    LateWork();
}
