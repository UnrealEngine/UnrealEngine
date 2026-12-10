// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WorldTickDriver.h"

#include "CoreGlobals.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "UnrealEngine.h"

namespace UE::WorldTickDriver
{
	namespace Private
	{
		/** Defined in UnrealEngine.cpp, where the engine applies the advance. */
		double TakeEngineFrameGameTimeAdvance();
	}

	/** Real frame delta the engine advanced FApp::GameTime by; game-thread-only, deliberately not keyed on GFrameCounter. */
	static double GEngineFrameGameTimeAdvance = 0.0;
	static bool bGameTimeAdvanceClaimed = false;

	/** Nesting depth of NotifyEngineFrameBegin/End: the PIE loop can run a nested tick loop while stopped at a breakpoint, and only the outermost bracket is the engine frame. */
	static int32 EngineFrameDepth = 0;

	/** Set when a driver ticked a world this engine frame; it may have run no World->Tick, which is where GC normally runs. */
	static bool bDriverTickedThisFrame = false;

	void NotifyEngineFrameBegin()
	{
		check(IsInGameThread());

		if (EngineFrameDepth++ == 0)
		{
			/** The advance the engine actually applied, exact and only once, rather than the Tick parameter, which a caller that never advanced game time also passes. */
			GEngineFrameGameTimeAdvance = Private::TakeEngineFrameGameTimeAdvance();
			bGameTimeAdvanceClaimed = false;
			bDriverTickedThisFrame = false;
		}
	}

	void NotifyEngineFrameEnd()
	{
		check(IsInGameThread());

		if (ensureMsgf(EngineFrameDepth > 0, TEXT("NotifyEngineFrameEnd without a matching NotifyEngineFrameBegin")))
		{
			--EngineFrameDepth;
		}

		/** A frame the driver ran zero sub-ticks on still gets its GC step and timer advance; a no-op when a World->Tick already ran GC this frame. */
		if (EngineFrameDepth == 0 && bDriverTickedThisFrame && GEngine != nullptr)
		{
			bDriverTickedThisFrame = false;
			GEngine->ConditionalCollectGarbage();
		}
	}

	double ConsumeEngineFrameGameTimeAdvance()
	{
		check(IsInGameThread());

		/** Returning 0.0 rather than the delta is the safe failure when frame identity is unknown: prevents running FApp::GameTime backwards. */
		if (EngineFrameDepth == 0 || bGameTimeAdvanceClaimed)
		{
			return 0.0;
		}

		bGameTimeAdvanceClaimed = true;
		return GEngineFrameGameTimeAdvance;
	}

	/** PIE fixed-FPS replaces any installed driver for its world; nesting two fixed-tick accumulators has no correct interpretation. */
	static bool IsStoodDownByPIEFixedFPS(const FWorldContext* Context)
	{
		return Context != nullptr && Context->PIEFixedTickSeconds > 0.f;
	}

	FSimFrameType GetSimulationFrame(const UWorld* World)
	{
		if (World != nullptr)
		{
			/** The same stand-down rules as TickWorldForContext: a driver that is idle, or replaced by PIE fixed-FPS, is not advancing this world. */
			const IWorldTickDriver* Driver = World->GetWorldTickDriver();
			if (Driver != nullptr && Driver->WantsToDriveWorld(World) && !IsStoodDownByPIEFixedFPS(GEngine ? GEngine->GetWorldContextFromWorld(World) : nullptr))
			{
				/** Only a driver that advances the world on its own clock has a simulation frame distinct from the engine frame. */
				if (const TOptional<FSimFrameType> DriverFrame = Driver->GetSimulationFrame(World))
				{
					return *DriverFrame;
				}
			}
		}

		/** Not GFrameCounter: another world's driver sub-ticks advance that, so an undriven world would skip frames it never ticked. */
		return UEngine::GetEngineFrameCounter();
	}

	bool IsResimulatingFrame(const UWorld* World)
	{
		if (World == nullptr)
		{
			return false;
		}

		/** The same stand-down rules as GetSimulationFrame: a driver replaced by PIE fixed-FPS is not resimulating this world. */
		const IWorldTickDriver* Driver = World->GetWorldTickDriver();
		return Driver != nullptr && Driver->WantsToDriveWorld(World) && !IsStoodDownByPIEFixedFPS(GEngine ? GEngine->GetWorldContextFromWorld(World) : nullptr) && Driver->IsResimulatingFrame(World);
	}

	void TickWorldForContext(FWorldContext& Context, ELevelTick TickType, float DeltaSeconds)
	{
		UWorld* World = Context.World();
		if (World == nullptr)
		{
			return;
		}

		IWorldTickDriver* Driver = World->GetWorldTickDriver();
		if (Driver != nullptr)
		{
			Driver->BeginWorldFrame(World);
		}

		/** An installed-but-idle driver is not a driver as far as anything below is concerned. */
		if (Driver != nullptr && !Driver->WantsToDriveWorld(World))
		{
			Driver = nullptr;
		}

		/** PIE fixed-FPS is itself a driver, so stand down and warn. */
		if (Driver != nullptr && IsStoodDownByPIEFixedFPS(&Context))
		{
			static bool bLoggedFixedTickStandDown = false;
			UE_CLOGF(!bLoggedFixedTickStandDown, LogEngine, Warning,
				"A world tick driver (%ls) is installed but PIE fixed-FPS is also set (ServerFixedFPS/ClientFixedFPS, PIEFixedTickSeconds=%.4f). The driver will NOT be used for this session - two fixed-tick accumulators cannot be nested. Clear the PIE fixed-FPS setting to use the driver.",
				*Driver->GetDriverName(), Context.PIEFixedTickSeconds);
			bLoggedFixedTickStandDown = true;

			Driver = nullptr;
		}

		if (Driver != nullptr)
		{
			bDriverTickedThisFrame = true;
			Driver->TickWorld(World, TickType, DeltaSeconds);
		}
		else
		{
			World->Tick(TickType, DeltaSeconds);
		}
	}
}
