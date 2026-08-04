// Copyright Epic Games, Inc. All Rights Reserved.

// The header of the clang module built by ClangModule.cpp, via
// ClangModule.modulemap.

#pragma once

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

AUTORTFM_DISABLE inline void Disabled()
{
	AnExternalFunction();
}

// Inferred to disable by its unguarded edge to Disabled, and settled while the
// module is built because everything it reaches is in this header.
AUTORTFM_INFER inline void InfersToDisable()
{
	Disabled();
}

// Inferred to enable, reaching nothing disabled.
AUTORTFM_INFER inline void InfersToEnable()
{
	AnExternalFunction();
}
