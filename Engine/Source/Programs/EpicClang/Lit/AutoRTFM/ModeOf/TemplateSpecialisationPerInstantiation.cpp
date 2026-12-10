// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s

// Verifies that __autortfm_get_mode of a function-template specialization
// resolves to different values for different template arguments, because
// the per-specialization body has different callees.
//
// The frontend ModeTracker records the body of each instantiated
// specialization separately, so the inferred mode reflects the actual
// callees of that specialization. This matches the LLVM-side behaviour
// the prior pipeline produced after the EarlyPass infer resolution.

#include "AutoRTFM.h"

struct DisabledTag
{
    AUTORTFM_DISABLE static void Run() {}
};

struct EnabledTag
{
    static void Run() {}
};

// The template body calls T::Run(). Per the standard mode-resolution rules
// the template pattern is `infer`; each specialization's resolved mode
// depends on whether T::Run is enable or disable.
template <typename T>
AUTORTFM_INFER void Dispatch()
{
    T::Run();
}

static_assert(AUTORTFM_MODE_OF(&Dispatch<DisabledTag>) == autortfm_mode_disable,
              "specialization against DisabledTag must resolve to disable");
static_assert(AUTORTFM_MODE_OF(&Dispatch<EnabledTag>) == autortfm_mode_enable,
              "specialization against EnabledTag must resolve to enable");
