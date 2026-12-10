// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Compiled into a precompiled header by
// PrecompiledHeaderTransitiveWithdrawal.cpp, which also compiles it directly so
// the two paths can be compared.
//
// The chain below is Outer -> Inner -> Middle -> Undecided. Only Middle has an
// edge to something the precompiled header cannot decide, so only Middle and
// Inner fail the validated mark on their own account. Outer has to lose it by
// the transitive rule, its own edges landing entirely on Inner, whose declared
// mode is decided.

#pragma once

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

AUTORTFM_DISABLE inline void Disabled()
{
	AnExternalFunction();
}

// Declared AUTORTFM_INFER with no body here, so nothing that reaches it can be
// settled. The translation unit that consumes the header defines it.
AUTORTFM_INFER void Undecided();

// Inferred, and undecided in turn because the callee that would decide it has no
// body here.
AUTORTFM_INFER inline void Middle()
{
	Undecided();
}

// AutoRTFM-enabled by default, so its own mode is decided, but its callee is
// not. This is the function the disabled-call violation is reported against once
// the consumer supplies the missing definition.
inline void Inner()
{
	Middle();
}

// AutoRTFM-enabled by default, and its only callee is Inner, whose mode is
// decided by its declaration. Nothing about Outer taken by itself is unsettled;
// it is two edges from the undecided callee, so only the transitive withdrawal
// can take its mark away.
inline void Outer()
{
	Inner();
}
