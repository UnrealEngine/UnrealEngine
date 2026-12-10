// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s

// Verifies that __autortfm_get_mode reflects the result of a
// [[clang::autortfm(mode, condition)]] attribute whose condition depends
// on a template parameter. Different template arguments must produce
// different resolved modes for the same template body.
//
// The frontend resolves the condition expression in the instantiation
// context before stamping the AutoRTFM attribute on the LLVM function,
// so the resolved mode matches the per-specialization evaluation.

#include "AutoRTFM.h"

// Conditional disable: when T is bool, the function is disabled; for any
// other type it remains enable (the default).
template <typename T>
AUTORTFM_DISABLE_IF(__is_same(T, bool))
void Maybe(T)
{
}

static_assert(AUTORTFM_MODE_OF(&Maybe<bool>) == autortfm_mode_disable,
              "AUTORTFM_DISABLE_IF must take effect when the condition "
              "evaluates true in the specialization");
static_assert(AUTORTFM_MODE_OF(&Maybe<int>) == autortfm_mode_enable,
              "AUTORTFM_DISABLE_IF must NOT take effect when the condition "
              "evaluates false in the specialization");

// Same idea, but driven by a non-type template parameter so the body is
// otherwise identical across instantiations.
template <bool Disable>
AUTORTFM_DISABLE_IF(Disable)
void Toggle()
{
}

static_assert(AUTORTFM_MODE_OF(&Toggle<true>) == autortfm_mode_disable);
static_assert(AUTORTFM_MODE_OF(&Toggle<false>) == autortfm_mode_enable);
