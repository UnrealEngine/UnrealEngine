// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Interface.h"
#include "Math/Vector.h"
#include "Math/Rotator.h"
#include "Math/Quat.h"
#include "MovementModifier.h"
#include "MoverObjectInterface.generated.h"

struct FMoverSyncState;
struct FMoverAuxStateContext;
struct FModeChangeParams;
struct FQueueModifierParams;
struct FQueueInstantMovementEffectParams;
struct FQueueLayeredMoveParams;

class UMoverSimulation;

/**
 * MoverObjectInterface: abstraction over the object that Mover operates on.
 * Both Actor-based (UMoverComponent) and Entity-based (verse::component) Mover
 * objects implement this interface, allowing core systems to work with either model.
 *
 * NOTE: This interface deliberately avoids methods that would collide with
 * UActorComponent's existing API (e.g. GetNetMode, GetOwnerRole). Networking
 * role access is handled model-side, not through this abstraction.
 */
UINTERFACE(MinimalAPI)
class UMoverObjectInterface : public UInterface
{
	GENERATED_BODY()
};

class IMoverObjectInterface
{
	GENERATED_BODY()

public:
	// ── Transform ───────────────────────────────────────────
	virtual FVector GetMoverLocation() const { return FVector::ZeroVector; }
	virtual FRotator GetMoverRotation() const { return FRotator::ZeroRotator; }
	virtual FQuat GetMoverQuat() const { return GetMoverRotation().Quaternion(); }
	virtual FVector GetMoverVelocity() const { return FVector::ZeroVector; }
	virtual FVector GetMoverAngularVelocity() const { return FVector::ZeroVector; }

	// ── Simulation ──────────────────────────────────────────
	virtual void SetMoverSimulation(UMoverSimulation& InSimulation) { }

	/** Called by the simulation/system when a new sync state and aux state are produced. */
	virtual void OnStateUpdated(const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState) { }

	/** Queue a movement mode change. The mode will switch at the next simulation tick boundary. */
	virtual void QueueNextMode(const FModeChangeParams& ModeChangeParams) { }

	/** Queue a movement modifier to activate on the next simulation tick. Returns a handle that can be used to reference it. */
	virtual FMovementModifierHandle QueueMovementModifier(const FQueueModifierParams& QueueModifierParams) { return FMovementModifierHandle(MODIFIER_INVALID_HANDLE); }

	/** Cancel an active or queued movement modifier. If active, it will deactivate at the next opportunity. */
	virtual void CancelModifierFromHandle(FMovementModifierHandle ModifierHandle) { }

	/** Queue an instant movement effect for the next simulation tick. */
	virtual void QueueInstantMovementEffect(const FQueueInstantMovementEffectParams& Params) {}

	/** Queue a layered move to activate on the next simulation tick. */
	virtual void QueueLayeredMove(const FQueueLayeredMoveParams& Params) {}

};
