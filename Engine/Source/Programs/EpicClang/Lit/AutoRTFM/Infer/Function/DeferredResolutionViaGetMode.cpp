// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s

// Verifies that __autortfm_get_mode resolves AUTORTFM_INFER functions to
// their final (enable or disable) mode at constant-expression-evaluation
// time, rather than reporting `autortfm_mode_infer`.
//
// The frontend ModeTracker runs the whole-translation-unit infer
// resolution on demand when __autortfm_get_mode queries an infer function,
// matching the answer the end-of-TU pass would arrive at.

#include "AutoRTFM.h"

// An infer function with no callees resolves to enable.
AUTORTFM_INFER void InferEmpty() {}
static_assert(AUTORTFM_MODE_OF(&InferEmpty) == autortfm_mode_enable,
              "empty-body AUTORTFM_INFER function should resolve to enable");

// An infer function that calls an explicitly-disabled function resolves to
// disable.
AUTORTFM_DISABLE void DisabledLeaf() {}
AUTORTFM_INFER void InferCallsDisabled() { DisabledLeaf(); }
static_assert(AUTORTFM_MODE_OF(&InferCallsDisabled) == autortfm_mode_disable,
              "AUTORTFM_INFER reaching a disabled callee resolves to disable");

// An infer function that calls another infer function which in turn reaches a
// disable resolves to disable via reverse propagation along the call graph.
AUTORTFM_INFER void InferMiddle() { InferCallsDisabled(); }
static_assert(AUTORTFM_MODE_OF(&InferMiddle) == autortfm_mode_disable,
              "AUTORTFM_INFER reaching disabled transitively resolves to "
              "disable");

// Guarded calls are filtered out of inference: a call inside the false arm
// of `if (AutoRTFM::IsClosed())` runs only in open context, so it does not
// propagate the callee's disable.
AUTORTFM_INFER void InferGuarded()
{
    if (AutoRTFM::IsClosed())
    {
        // closed arm: nothing
    }
    else
    {
        DisabledLeaf();
    }
}
static_assert(AUTORTFM_MODE_OF(&InferGuarded) == autortfm_mode_enable,
              "AUTORTFM_INFER with a guarded disabled call resolves to "
              "enable, not disable");
