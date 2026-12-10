// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Compiled into a precompiled header by SkippedBodiesReadByInference.cpp with
// the parser told to skip function bodies, and compiled directly there as well
// so the two paths can be compared.

#pragma once

#include "AutoRTFM.h"

AUTORTFM_DISABLE void Disabled();

// Carries no attribute, so nothing about this declaration says its body
// matters. It is a member of a class template, though, so instantiating the
// body is the only way to learn the mode.
template <typename T>
struct TPlain
{
	void Reach() { Disabled(); }
};

// Reaches the disabled callee only through that template member, so both bodies
// have to be parsed for the closure to resolve.
AUTORTFM_INFER inline void ReachesViaTemplate()
{
	TPlain<int> P;
	P.Reach();
}

// Reaches the disabled callee from its own body, which is the shallow case.
AUTORTFM_INFER inline void ReachesDirectly()
{
	Disabled();
}
