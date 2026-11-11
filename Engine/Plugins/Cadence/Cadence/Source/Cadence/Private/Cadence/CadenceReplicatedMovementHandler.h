// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "UObject/WeakObjectPtr.h"
#include "Cadence/CadenceStateCacheSubsystem.h"
#include "Cadence/CadenceSubsystem.h"
#include "Engine/World.h"
#include "Net/ReplicatedMovementHandler.h"

/** Per-world movement handler for every replicated object Cadence tracks, actors and entities alike: stamps outgoing movement with the simulation frame and routes received movement into the state cache. */
class FCadenceReplicatedMovementHandler : public IReplicatedMovementHandler
{
public:
	explicit FCadenceReplicatedMovementHandler(UWorld* InWorld)
		: World(InWorld)
	{
	}

	virtual int32 GetReplicatedServerFrame(const UObject* Replicated) const override
	{
		UWorld* ResolvedWorld = World.Get();
		if (ResolvedWorld == nullptr)
		{
			return INDEX_NONE;
		}

		/** Tracked objects only, cheap otherwise (one map lookup + IsRunning bool for every replicated object per frame). */
		UCadenceStateCacheSubsystem* StateCache = ResolvedWorld->GetSubsystem<UCadenceStateCacheSubsystem>();
		if (StateCache == nullptr || !StateCache->IsTracked(Replicated))
		{
			return INDEX_NONE;
		}

		return GetCurrentReplicatedServerFrame();
	}

	virtual int32 GetCurrentReplicatedServerFrame() const override
	{
		UWorld* ResolvedWorld = World.Get();
		if (ResolvedWorld == nullptr || !UCadenceSubsystem::IsRunning(ResolvedWorld))
		{
			return INDEX_NONE;
		}

		const UCadenceSubsystem* Cadence = ResolvedWorld->GetSubsystem<UCadenceSubsystem>();
		return Cadence ? Cadence->GetReplicatedStateFrame(nullptr) : INDEX_NONE;
	}

	virtual bool TryConsumeReplicatedMovement(EChannel Channel, UObject* Replicated, int32 ServerFrame, const FVector& Location, const FQuat& Rotation,
		const FVector* Scale, const FVector* LinearVelocity, const FVector* AngularVelocity, const bool* bSleeping, const bool* bSimulatingPhysics) override
	{
		UWorld* ResolvedWorld = World.Get();
		if (ResolvedWorld == nullptr)
		{
			return false;
		}

		/** A body Chaos now simulates belongs to the physics resim and the stock correction, not the game-thread state cache. */
		if (bSimulatingPhysics != nullptr && *bSimulatingPhysics)
		{
			return false;
		}

		/** Returns false (built-in apply unchanged) when Cadence state replication is off or the object is not tracked. */
		UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(ResolvedWorld);
		return StateCache != nullptr
			&& StateCache->TryConsumeAuthoritativeState(Replicated, ServerFrame, Location, Rotation, Scale, LinearVelocity, AngularVelocity, bSleeping, Channel);
	}

	virtual void TrackPredictedState(UObject* Replicated, EPredictedAccess Access) override
	{
		UWorld* ResolvedWorld = World.Get();
		UCadenceStateCacheSubsystem* StateCache = ResolvedWorld != nullptr ? UCadenceStateCacheSubsystem::GetActiveFor(ResolvedWorld) : nullptr;
		if (StateCache != nullptr)
		{
			StateCache->TrackPredictedState(Replicated, Access);
		}
	}

private:
	TWeakObjectPtr<UWorld> World;
};
