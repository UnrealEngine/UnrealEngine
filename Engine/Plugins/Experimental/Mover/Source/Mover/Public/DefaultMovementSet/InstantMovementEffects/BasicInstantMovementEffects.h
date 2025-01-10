// Copyright Epic Games, Inc. All Rights Reserved.


#pragma once

#include "InstantMovementEffect.h"
#include "BasicInstantMovementEffects.generated.h"

/** Teleport: instantly moves an actor to a new location and rotation
 * For async-compatible teleportation, use AsyncTeleportEffect instead.
 */
USTRUCT(BlueprintType, Category = "Mover|Instant Movement Effect", DisplayName = "Teleport Instant Movement Effect")
struct MOVER_API FTeleportEffect : public FInstantMovementEffect
{
	GENERATED_BODY()

	FTeleportEffect();
	virtual ~FTeleportEffect() {}

	// Location to teleport to, in world space
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover)
	FVector TargetLocation;

	// Whether this teleport effect should keep the actor's current rotation or use a specified one (TargetRotation)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover)
	bool bUseActorRotation;
	
	// Actor rotation is set to this value on teleport if bUseActorRotation is false
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover, meta=(EditCondition="bUseActorRotation==false", EditConditionHides))
	FRotator TargetRotation;
	
	virtual bool ApplyMovementEffect(FApplyMovementEffectParams& ApplyEffectParams, FMoverSyncState& OutputState) override;

	virtual FInstantMovementEffect* Clone() const override;

	virtual void NetSerialize(FArchive& Ar) override;

	virtual UScriptStruct* GetScriptStruct() const override;

	virtual FString ToSimpleString() const override;

	virtual void AddReferencedObjects(class FReferenceCollector& Collector) override;
};

/** Async Teleport: instantly moves an actor to a new location and rotation (compatible with async movement simulation) */
USTRUCT(BlueprintType, Category = "Mover|Instant Movement Effect", DisplayName = "Async Teleport Instant Movement Effect")
struct MOVER_API FAsyncTeleportEffect : public FTeleportEffect
{
	GENERATED_BODY()

	virtual bool ApplyMovementEffect(FApplyMovementEffectParams& ApplyEffectParams, FMoverSyncState& OutputState) override;

	virtual FInstantMovementEffect* Clone() const override;

	virtual UScriptStruct* GetScriptStruct() const override;

	virtual FString ToSimpleString() const override;
};

/** Jump Impulse: introduces an instantaneous upwards change in velocity. This overrides the existing 'up' component of the actor's current velocity
  * Note: this only applies the impulse for one tick!
  */
USTRUCT(BlueprintType, Category = "Mover|Instant Movement Effect", DisplayName = "Jump Impulse Instant Movement Effect")
struct MOVER_API FJumpImpulseEffect : public FInstantMovementEffect
{
	GENERATED_BODY()

	FJumpImpulseEffect();

	virtual ~FJumpImpulseEffect() {}

	// Units per second, in whatever direction the target actor considers 'up'
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover, meta = (ClampMin = "0", UIMin = "0", ForceUnits = "cm/s"))
	float UpwardsSpeed;

	virtual bool ApplyMovementEffect(FApplyMovementEffectParams& ApplyEffectParams, FMoverSyncState& OutputState) override;

	virtual FInstantMovementEffect* Clone() const override;

	virtual void NetSerialize(FArchive& Ar) override;

	virtual UScriptStruct* GetScriptStruct() const override;

	virtual FString ToSimpleString() const override;

	virtual void AddReferencedObjects(class FReferenceCollector& Collector) override;
};

/** Apply Velocity: provides an impulse velocity to the actor after (optionally) forcing them into a particular movement mode
  * Note: this only applies the impulse for one tick!
  */
USTRUCT(BlueprintType, Category = "Mover|Instant Movement Effect", DisplayName = "Apply Velocity Instant Movement Effect")
struct MOVER_API FApplyVelocityEffect : public FInstantMovementEffect
{
	GENERATED_BODY()

	FApplyVelocityEffect();
	virtual ~FApplyVelocityEffect() {}

	// Velocity to apply to the actor.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover, meta=(ForceUnits="cm/s"))
	FVector VelocityToApply;

	// If true VelocityToApply will be added to current velocity on this actor. If false velocity will be set directly to VelocityToApply
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover)
	bool bAdditiveVelocity;
	
	// Optional movement mode name to force the actor into before applying the impulse velocity.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover)
	FName ForceMovementMode;

	virtual bool ApplyMovementEffect(FApplyMovementEffectParams& ApplyEffectParams, FMoverSyncState& OutputState) override;
	
	virtual FInstantMovementEffect* Clone() const override;

	virtual void NetSerialize(FArchive& Ar) override;

	virtual UScriptStruct* GetScriptStruct() const override;

	virtual FString ToSimpleString() const override;

	virtual void AddReferencedObjects(class FReferenceCollector& Collector) override;
};
