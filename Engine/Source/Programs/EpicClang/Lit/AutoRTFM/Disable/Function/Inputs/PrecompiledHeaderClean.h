// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Compiled into a precompiled header by PrecompiledHeaderNoFalsePositive.cpp.
// Everything here is legitimate, so neither the build of the precompiled
// header nor the build of the translation unit that consumes it may report
// anything.

#pragma once

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

AUTORTFM_DISABLE inline void Disabled()
{
	AnExternalFunction();
}

// Enabled calling enabled.
inline void CallsEnabled()
{
	AnExternalFunction();
}

// Enabled calling disabled behind a guard that proves the call cannot run in
// closed context. The guard analysis runs over the CFG while this body is
// parsed into the precompiled header, so this also covers guard recognition
// surviving into the prefix translation unit's validation.
inline void CallsDisabledGuarded()
{
	AutoRTFM::UnreachableIfClosed();
	Disabled();
}

// Inferred from its callees. Reaches nothing disabled, so it resolves to
// enable, and its closure is entirely inside this header so the answer is
// final here rather than deferred.
AUTORTFM_INFER inline void InfersToEnable()
{
	CallsEnabled();
}

// Inferred to disable by its unguarded edge to Disabled. That is a legitimate
// resolution, not a violation, so it must not be reported.
AUTORTFM_INFER inline void InfersToDisable()
{
	Disabled();
}
