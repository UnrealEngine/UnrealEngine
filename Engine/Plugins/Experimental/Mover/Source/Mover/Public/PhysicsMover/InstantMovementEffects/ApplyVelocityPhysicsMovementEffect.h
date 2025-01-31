// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InstantMovementEffect.h"
#include "ApplyVelocityPhysicsMovementEffect.generated.h"

/** Apply Velocity: provides a velocity to the actor after (optionally) forcing them into a particular movement mode
  * Note: this only applies the velocity for one tick!
  */
USTRUCT(BlueprintType, Category = "Mover|Instant Movement Effect|Physics", DisplayName = "Apply Velocity Physics Instant Movement Effect")
struct MOVER_API FApplyVelocityPhysicsEffect : public FInstantMovementEffect
{
	GENERATED_BODY()

	FApplyVelocityPhysicsEffect();
	virtual ~FApplyVelocityPhysicsEffect() {}

	// Velocity to apply to the actor.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover, meta = (ForceUnits = "cm/s"))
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