// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Chaos/ResimConsoleVariables.h"
#include "HAL/IConsoleManager.h"

namespace Chaos
{
	namespace ResimConsoleVars
	{
		bool bIsBubbleResimEnabled = false;
		static FAutoConsoleVariableRef CVarIsBubbleResimEnabled(
			TEXT("p.Chaos.BubbleResim.Enable"),
			bIsBubbleResimEnabled,
			TEXT("If true bubble resim is enabled, otherwise a resim causes the whole world to resimulate, not just bubbles around server corrected particles"));

		bool bCanFrozenParticlesModifyContacts = true;
		static FAutoConsoleVariableRef CVarCanFrozenParticlesModifyContacts(
			TEXT("p.Chaos.BubbleResim.EnableCanFrozenParticlesModifyContacts"),
			bCanFrozenParticlesModifyContacts,
			TEXT("Whether frozen particles are still allowed to modify contacts during a resim."));

		int32 DebugLogLevel = 0;
		static FAutoConsoleVariableRef CVarDebugLogLevel(
			TEXT("p.Resim.Debug.LogLevel"),
			DebugLogLevel,
			TEXT("Resimulation tracing, each level adding to the one below it. 0 off. 1 sync state: per-frame CurFrame/LatestFrame/IsFinalResim bookkeeping, every desync, every final-resim restore, and each externally driven resim's phases. 2 also the game-thread overlay marshalled per resimulated step. 3 also each declared full-resim particle's position, kinematic target and velocity per resimulated step."));
	}
}
