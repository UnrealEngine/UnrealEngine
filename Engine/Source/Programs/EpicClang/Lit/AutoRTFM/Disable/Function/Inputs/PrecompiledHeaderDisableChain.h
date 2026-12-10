// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Compiled into a precompiled header by PrecompiledHeaderDisableChain.cpp,
// which also compiles it directly so the two paths can be compared. Everything
// the chain of notes needs is settled here, so the consumer is handed the
// answer rather than deriving it.

#pragma once

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

AUTORTFM_DISABLE inline void Disabled()
{
	AnExternalFunction();
}

// Inferred to disable by its unguarded edge to Disabled. That is a legitimate
// resolution rather than a violation, so nothing is reported here, and the
// closure is entirely inside this header so the answer is final and carried to
// every consumer.
AUTORTFM_INFER inline void Middle()
{
	Disabled();
}
