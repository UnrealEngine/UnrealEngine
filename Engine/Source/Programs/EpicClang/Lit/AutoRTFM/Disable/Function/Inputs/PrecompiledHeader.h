// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Compiled into a precompiled header by PrecompiledHeader.cpp, which is the
// translation unit that consumes it. Every function body below is parsed once,
// when the precompiled header is produced, and is then deserialized by the
// consuming translation unit rather than parsed again.

#pragma once

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

AUTORTFM_DISABLE inline void Disabled()
{
	AnExternalFunction();
}

// AutoRTFM-enabled by default, and calls a disabled function without a guard,
// so it must be reported however its body reaches the mode tracker.
inline void CallsDisabled()
{
	Disabled();
}

// An enabled-to-enabled call in the same precompiled header. It is legitimate,
// and reporting it would mean the widened body recording had introduced false
// positives.
inline void CallsEnabled()
{
	AnExternalFunction();
}
