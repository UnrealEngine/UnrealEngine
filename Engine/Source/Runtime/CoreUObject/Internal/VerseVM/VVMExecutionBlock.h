// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM/Defines.h"
#include "CoreTypes.h"
#include "Misc/CoreMiscDefines.h"

// FSolarisIde::BuildAll blocks Verse execution.
// The backends (InitCDO, TryLink, TranslateExpressions) and the Verse test harness release it around the Verse they run.
// Any new use of a scope needs sign-off from the Verse build's owners.
// IsExecutionBlocked() only reads: use it to skip or defer work, not to avoid the blocked-execution ensure.
// Game and project modules must not include this header.
// Do not create or destroy the scopes in a transaction: their writes are not rolled back.

namespace verse
{
// True while a Verse build blocks execution.
AUTORTFM_OPEN COREUOBJECT_API bool IsExecutionBlocked();

// Blocks Verse execution until scope exit, then restores the previous state. Game thread only.
class AUTORTFM_DISABLE FScopedBlockExecutionForBuild
{
public:
	COREUOBJECT_API FScopedBlockExecutionForBuild();
	COREUOBJECT_API ~FScopedBlockExecutionForBuild();
	UE_NONCOPYABLE(FScopedBlockExecutionForBuild);

private:
	// IsExecutionBlocked() reads the flag through this scope's access to FExecutionContext.
	friend COREUOBJECT_API bool IsExecutionBlocked();
	static bool IsBlocked();

	const bool bWasBlocked;
};

// Allows Verse execution until scope exit, then restores the previous state, so a build can run Verse it has already built.
// Game thread only: on another thread it reports an ensure and does nothing.
class AUTORTFM_DISABLE FScopedAllowExecutionForBuild
{
public:
	COREUOBJECT_API FScopedAllowExecutionForBuild();
	COREUOBJECT_API ~FScopedAllowExecutionForBuild();
	UE_NONCOPYABLE(FScopedAllowExecutionForBuild);

private:
	const bool bWasBlocked;
};
} // namespace verse
