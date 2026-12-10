// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// A caller whose non-enabled mode comes from a conditional attribute
// (AUTORTFM_DISABLE_IF, and friends) is never flagged, even when the condition
// is true and the caller resolves to disabled. Only an unconditionally declared
// non-enabled mode is flagged. Passes iff clang returns 0.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s

#include "AutoRTFM/Defines.h"

AUTORTFM_CALLER_MUST_BE_ENABLED void RequiresEnabled();

// Conditionally disabled (condition true), so the disable is not unconditional.
AUTORTFM_DISABLE_IF(true) void ConditionallyDisabled()
{
    RequiresEnabled();
}

// Conditionally open (condition true) is likewise not unconditional.
[[clang::autortfm(autortfm_mode_open, true)]] void ConditionallyOpen()
{
    RequiresEnabled();
}
