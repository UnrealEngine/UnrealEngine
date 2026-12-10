// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "Chaos/Core.h"

namespace Chaos
{
	namespace ResimConsoleVars
	{
		extern CHAOS_API bool bIsBubbleResimEnabled;
		extern CHAOS_API bool bCanFrozenParticlesModifyContacts;

		/** How much resim tracing to emit; each level adds to the one below it. */
		enum class EDebugLogLevel : int32
		{
			Off = 0,
			SyncState = 1,
			GameThreadOverlay = 2,
			ParticleState = 3
		};

		/** p.Resim.Debug.LogLevel, as an EDebugLogLevel. */
		extern CHAOS_API int32 DebugLogLevel;

		inline bool ShouldLogSyncState()
		{
			return DebugLogLevel >= static_cast<int32>(EDebugLogLevel::SyncState);
		}

		inline bool ShouldLogGameThreadOverlay()
		{
			return DebugLogLevel >= static_cast<int32>(EDebugLogLevel::GameThreadOverlay);
		}

		inline bool ShouldLogParticleState()
		{
			return DebugLogLevel >= static_cast<int32>(EDebugLogLevel::ParticleState);
		}
	}
}

/** Solver-driven resimulation CVars, defined in PBDRigidsSolver.cpp; Chaos-internal, so not exported. */
namespace PhysicsReplicationCVars
{
	namespace ResimulationCVars
	{
		extern bool bApplyTargetsWhileResimulating;
		extern bool bEnableAdaptiveCoalescing;
		extern float CoalescingBudgetMultiplier;
		extern int32 MaxCoalesceMultiplier;
		extern int32 CoalescingAccurateHeadFrames;
		extern int32 DebugLogAdaptiveCoalescing;
	}
}
