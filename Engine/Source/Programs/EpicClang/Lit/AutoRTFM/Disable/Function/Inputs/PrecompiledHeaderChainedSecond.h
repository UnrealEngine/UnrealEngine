// Copyright Epic Games, Inc. All Rights Reserved.

// The second link of the chain built by PrecompiledHeaderChained.cpp. Compiled
// into a precompiled header against the first one, so First() below arrives
// already settled rather than being derived again.

#pragma once

#include "PrecompiledHeaderChainedFirst.h"

// Inferred to disable by its unguarded call to First(), whose own disabled mode
// this compilation reads out of the first AST file instead of rebuilding the call
// graph that produced it.
AUTORTFM_INFER inline void Second()
{
	First();
}
