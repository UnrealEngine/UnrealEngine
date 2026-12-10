// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Modules/ModuleInterface.h"
#include "VerseVM/VVMCoroutine.h"

#ifndef UE_VERSE_SIMULATION_OVERRIDES
	#define UE_VERSE_SIMULATION_OVERRIDES 0
#endif // UE_VERSE_SIMULATION_OVERRIDES



class IVerseSimulationModule : public IModuleInterface
{
public:
	static VERSESIMULATION_API IVerseSimulationModule& Get();
};

#if UE_VERSE_SIMULATION_OVERRIDES

	/**
	 * Hooks that let a client program override the handling of time within a simulation.
	 */
	namespace verse::Simulation
	{
		VERSESIMULATION_API extern double (*GGetSimulationElapsedTimeOverride)();

		VERSESIMULATION_API extern FVerseResult (*GSleepOverride)(TVerseCall<void> Call, double Seconds);
	}

#endif // UE_VERSE_SIMULATION_OVERRIDES
