// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s

// Verifies that __autortfm_get_mode can drive `if constexpr` selection
// inside a template. Because constant evaluation runs through
// ModeTracker::ResolveMode, the if-constexpr arm chosen at instantiation
// time correctly depends on the infer resolution of the queried function.

#include "AutoRTFM.h"

AUTORTFM_DISABLE void DisabledLeaf();
AUTORTFM_INFER void InferEnabled() {}
AUTORTFM_INFER void InferDisabled() { DisabledLeaf(); }

// Template that branches on the queried mode. The body must compile for
// every instantiation, and the selected arm must reflect the queried
// function's *resolved* mode.
template <auto Fn>
constexpr bool SelectsEnabledArm()
{
    if constexpr (AUTORTFM_MODE_OF(Fn) == autortfm_mode_enable)
    {
        return true;
    }
    else
    {
        return false;
    }
}

static_assert(SelectsEnabledArm<&InferEnabled>(),
              "infer function with no disabled callees selects the enable "
              "arm of an if constexpr");
static_assert(!SelectsEnabledArm<&InferDisabled>(),
              "infer function reaching a disabled callee selects the "
              "non-enable arm of an if constexpr");
