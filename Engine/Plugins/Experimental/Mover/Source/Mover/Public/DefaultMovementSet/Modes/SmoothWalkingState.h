// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "MovementMode.h"
#include "MoverTypes.h"
#include "SmoothWalkingState.generated.h"

#define UE_API MOVER_API

/**
* Internal state data for smooth walking: the spring intermediates that USmoothWalkingMode and the other smooth walking
* implementations (UChaosSmoothWalkingMode, UChaosCharacterSmoothWalkingSource) keep in the sync state.
*/
USTRUCT()
struct FSmoothWalkingState : public FMoverDataStructBase
{
	GENERATED_BODY()

	UE_API virtual UScriptStruct* GetScriptStruct() const override;
	UE_API virtual FMoverDataStructBase* Clone() const override;
	UE_API virtual bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess) override;
	UE_API virtual void ToString(FAnsiStringBuilderBase& Out) const override;
	UE_API virtual bool ShouldReconcile(const FMoverDataStructBase& AuthorityState) const override;
	UE_API virtual void Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct) override;

	// Velocity of internal velocity spring
	UPROPERTY(BlueprintReadOnly, Category = "Mover|Experimental")
	FVector SpringVelocity = FVector::ZeroVector;

	// Acceleration of internal velocity spring
	UPROPERTY(BlueprintReadOnly, Category = "Mover|Experimental")
	FVector SpringAcceleration = FVector::ZeroVector;

	// Intermediate velocity which the velocity spring tracks as a target
	UPROPERTY(BlueprintReadOnly, Category = "Mover|Experimental")
	FVector IntermediateVelocity = FVector::ZeroVector;

	// Intermediate facing direction when using a double spring
	UPROPERTY(BlueprintReadOnly, Category = "Mover|Experimental")
	FQuat IntermediateFacing = FQuat::Identity;

	// Angular velocity of the intermediate spring when using a double spring, in radians per second
	UPROPERTY(BlueprintReadOnly, Category = "Mover|Experimental")
	FVector IntermediateAngularVelocity = FVector::ZeroVector;

	// Whether the owning mode or move source smooths facing with a double spring, the only case that reads IntermediateFacing and
	// IntermediateAngularVelocity. Whoever updates this state sets it each tick. The compact serialization
	// (mover.SmoothWalking.CompactNetSerialize) leaves both out and does not compare them when this is false.
	bool bUsesFacingSpring = true;

	// Whether this state was last read from the compact format, so its spring velocity is a direction and its facing spring may be absent.
	// ShouldReconcile compares against such an authority state only what that format carries, even where the local setting asks for
	// full precision. Meaningful on a received state only: simulating forward from it does not clear it.
	bool bHoldsCompactFormat = false;
};

#undef UE_API
