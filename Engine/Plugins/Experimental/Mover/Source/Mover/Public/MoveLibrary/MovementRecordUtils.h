// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "MovementRecordUtils.generated.h"

struct FMovementRecord;

/**
 * MovementRecordUtils: a collection of stateless static BP-accessible functions for movement record related operations
 */
UCLASS()
class MOVER_API UMovementRecordUtils : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Sets the delta time these moves took place over */
	UFUNCTION(BlueprintCallable, Category = Mover, DisplayName="Set Delta Seconds")
	static void K2_SetDeltaSeconds(UPARAM(Ref) FMovementRecord& OutMovementRecord, float DeltaSeconds);

	/** Get all the move delta applied to the actor/record */
	UFUNCTION(BlueprintPure, Category = Mover, DisplayName="Get Total Move Delta")
	static const FVector& K2_GetTotalMoveDelta(const FMovementRecord& MovementRecord);

	/** Get relevant move delta applied to the actor/record */
	UFUNCTION(BlueprintPure, Category = Mover, DisplayName="Get Relevant Move Delta")
	static const FVector& K2_GetRelevantMoveDelta(const FMovementRecord& MovementRecord);

	/** Get relevant velocity applied to the actor/record */
	UFUNCTION(BlueprintPure, Category = Mover, DisplayName="Get Relevant Velocity")
	static FVector K2_GetRelevantVelocity(const FMovementRecord& MovementRecord);
};
