// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Engine/EngineBaseTypes.h"
#include "Misc/Optional.h"

class UWorld;

struct FWorldContext;

namespace UE::WorldTickDriver
{
	/** The type of a world's simulation frame number, which counts one per fixed simulation tick. Distinct from the engine frame and from the Chaos solver's int32 step. */
	using FSimFrameType = uint64;
}

/** IWorldTickDriver: decides how often and with what delta a world's GT advances, not what the world does when ticking.
 * Install with UWorld::SetWorldTickDriver before world's first tick (e.g. subsystem Initialize). LIFETIME is installer's.
 * Only game and PIE worlds tick through TickWorldForContext; on any other world the engine ticks it itself, so a driver there must not want to drive it.
 * Drivers are per-world; ENGINE FRAME is not. Bracket world loop with NotifyEngineFrameBegin/End to signal per-frame boundaries. */
class IWorldTickDriver
{
public:
	virtual ~IWorldTickDriver() = default;

	/** Advance world by one engine frame; replaces World->Tick call. A no-op driver must call it itself. */
	virtual void TickWorld(UWorld* World, ELevelTick TickType, float DeltaSeconds) = 0;

	/** Whether driver actually intends to replace world tick (as opposed to being installed but idle). Not a substitute for TickWorld's own fall-through. */
	virtual bool WantsToDriveWorld(const UWorld* World) const
	{
		return true;
	}

	/** Called before each tick the engine loop requests for this world, before WantsToDriveWorld is consulted and whether or not the driver then drives it; never mid-tick or mid-resimulation. An installed-but-idle driver decides here whether to start driving. */
	virtual void BeginWorldFrame(UWorld* World)
	{
	}

	/** Used in PIE fixed-FPS stand-down warning to identify which driver stood down. */
	virtual FString GetDriverName() const
	{
		return TEXT("<unnamed world tick driver>");
	}

	/** This world's simulation frame: one per fixed simulation tick, rewound and re-advanced during a resimulation. Unset means the driver has no frame of its own. */
	virtual TOptional<UE::WorldTickDriver::FSimFrameType> GetSimulationFrame(const UWorld* World) const
	{
		return TOptional<UE::WorldTickDriver::FSimFrameType>();
	}

	/** True while the driver re-runs an already simulated frame of this world, so a system that must not repeat a side effect can stand down. */
	virtual bool IsResimulatingFrame(const UWorld* World) const
	{
		return false;
	}
};

namespace UE::WorldTickDriver
{
	/** Called once per engine frame, immediately before world-context tick loop. */
	ENGINE_API void NotifyEngineFrameBegin();

	/** Called once per engine frame, immediately after world-context tick loop. */
	ENGINE_API void NotifyEngineFrameEnd();

	/** Tick context's world through driver if installed, or as engine would otherwise. Shared implementation for both engine loops. */
	ENGINE_API void TickWorldForContext(FWorldContext& Context, ELevelTick TickType, float DeltaSeconds);

	/** Claims frame's game-time advance (returns first call, 0.0 thereafter). Only the claiming driver may re-advance game time; one that receives 0.0 must leave FApp game time alone. Game thread only. */
	ENGINE_API double ConsumeEngineFrameGameTimeAdvance();

	/** The world's GAME SIMULATION frame, as opposed to the render/engine frame: the advancing driver's fixed-tick counter, else the engine frame counter: a different number space, which PIE fixed-FPS can tick more than once per value. Game thread only. */
	ENGINE_API FSimFrameType GetSimulationFrame(const UWorld* World);

	/** True while the world's advancing driver re-runs an already simulated frame; false with no driver. Game thread only. */
	ENGINE_API bool IsResimulatingFrame(const UWorld* World);
}
