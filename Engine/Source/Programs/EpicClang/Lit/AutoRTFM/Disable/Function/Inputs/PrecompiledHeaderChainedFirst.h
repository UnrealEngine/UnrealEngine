// Copyright Epic Games, Inc. All Rights Reserved.

// The first link of the chain built by PrecompiledHeaderChained.cpp. Compiled
// into a precompiled header of its own, which the second header below is then
// compiled against.

#pragma once

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

AUTORTFM_DISABLE inline void Disabled()
{
	AnExternalFunction();
}

// Inferred to disable here, in the first AST file of the chain, with Disabled
// recorded as the reason.
AUTORTFM_INFER inline void First()
{
	Disabled();
}
