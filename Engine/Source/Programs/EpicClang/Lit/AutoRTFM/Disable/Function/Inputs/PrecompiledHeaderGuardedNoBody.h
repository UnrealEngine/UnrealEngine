// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Compiled into a precompiled header by PrecompiledHeaderGuardedNoBody.cpp,
// which also compiles it directly so the two paths can be compared.

#pragma once

#include "AutoRTFM.h"

// Explicitly AUTORTFM_INFER and never defined anywhere. Reporting that is what
// ValidateInferBodies is for.
AUTORTFM_INFER void NeverDefined();

// The only edge to it is guaranteed open. That decides this function's own
// mode, because a guaranteed-open edge can never propagate disable, but it
// decides nothing about whether NeverDefined has a body.
inline void GuardedCaller()
{
	AutoRTFM::UnreachableIfClosed();
	NeverDefined();
}
