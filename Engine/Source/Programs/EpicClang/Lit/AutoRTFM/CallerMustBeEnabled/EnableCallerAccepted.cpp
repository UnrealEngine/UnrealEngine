// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Every caller here is (or resolves to) AUTORTFM_ENABLE, or calls a callee whose
// AUTORTFM_CALLER_MUST_BE_ENABLED_IF condition is false, so no diagnostic should
// fire. Intentionally not using FileCheck: the test passes iff clang returns 0.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s

#include "AutoRTFM/Defines.h"

AUTORTFM_CALLER_MUST_BE_ENABLED void RequiresEnabled();
AUTORTFM_CALLER_MUST_BE_ENABLED_IF(false) void RequiresIfFalse();

// Default mode (enable) caller.
void DefaultCaller()
{
    RequiresEnabled();
}

// Explicit enable caller.
AUTORTFM_ENABLE void EnableCaller()
{
    RequiresEnabled();
}

// Infer caller whose only edge is to an enable function, so it resolves to
// enable and is an accepted caller.
AUTORTFM_INFER void InferResolvesEnable()
{
    RequiresEnabled();
}

// The requirement's condition is false, so an open caller is fine.
AUTORTFM_OPEN void OpenCallerConditionFalse()
{
    RequiresIfFalse();
}
