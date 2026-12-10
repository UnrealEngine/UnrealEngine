// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s

// __autortfm_get_mode can query an AUTORTFM_INFER function while parsing is
// still in progress, before every function it transitively calls has been
// defined. Here Caller reaches a disabled function only through
// CalleeDefinedLater, an AUTORTFM_INFER function that is declared before the
// query but defined after it.

#include "AutoRTFM.h"

AUTORTFM_DISABLE void DisabledLeaf();

AUTORTFM_INFER void CalleeDefinedLater();

AUTORTFM_INFER void Caller() { CalleeDefinedLater(); }

static_assert(AUTORTFM_MODE_OF(&Caller) == autortfm_mode_enable,
              "a query before the callee's body is seen cannot observe the "
              "disabled callee and reports enable, without freezing");

AUTORTFM_INFER void CalleeDefinedLater() { DisabledLeaf(); }
