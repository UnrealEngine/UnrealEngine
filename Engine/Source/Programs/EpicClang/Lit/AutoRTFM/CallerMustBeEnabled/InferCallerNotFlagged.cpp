// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// An AUTORTFM_INFER caller is never flagged, even when it resolves to disabled.
// Only unconditionally declared non-enabled modes are flagged; an inferred mode
// is a derived property, not an unconditional commitment. Passes iff clang
// returns 0.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s

#include "AutoRTFM/Defines.h"

AUTORTFM_CALLER_MUST_BE_ENABLED void RequiresEnabled();
AUTORTFM_DISABLE void Disabled();

AUTORTFM_INFER void InferResolvesDisable()
{
    // The unguarded call to Disabled() makes InferResolvesDisable infer to
    // disable, but because the caller's mode is inferred rather than declared
    // unconditionally, the RequiresEnabled() call is still accepted.
    Disabled();
    RequiresEnabled();
}
