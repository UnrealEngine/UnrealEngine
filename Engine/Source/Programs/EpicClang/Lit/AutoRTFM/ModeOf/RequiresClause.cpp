// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -std=c++20 -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s

// Verifies that __autortfm_get_mode can be used inside a C++20 requires
// clause for overload selection. The mode resolution must succeed during
// constraint satisfaction checking - well before the end of the TU.

#include "AutoRTFM.h"

AUTORTFM_DISABLE void DisabledLeaf();
AUTORTFM_INFER void InferEnabled() {}
AUTORTFM_INFER void InferDisabled() { DisabledLeaf(); }

// Two overloads selected by a requires clause that queries the mode of
// the template argument. Only the matching overload should be viable for
// each instantiation.
template <auto Fn>
requires (AUTORTFM_MODE_OF(Fn) == autortfm_mode_enable)
constexpr int Categorise()
{
    return 1;
}

template <auto Fn>
requires (AUTORTFM_MODE_OF(Fn) == autortfm_mode_disable)
constexpr int Categorise()
{
    return 2;
}

static_assert(Categorise<&InferEnabled>() == 1,
              "requires clause should select the enable overload for an "
              "infer function with no disabled callees");
static_assert(Categorise<&InferDisabled>() == 2,
              "requires clause should select the disable overload for an "
              "infer function reaching a disabled callee");
