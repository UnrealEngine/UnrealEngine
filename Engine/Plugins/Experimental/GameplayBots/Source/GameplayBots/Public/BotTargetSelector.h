// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BotInstancedObject.h"
#include "BotTargetSelector.generated.h"

class AActor;
class UBotComponent;

/** Picks the actor a behavior works on. Returning null means the behavior can't start. */
UCLASS(Abstract, Blueprintable)
class GAMEPLAYBOTS_API UBotTargetSelector : public UBotInstancedObject
{
	GENERATED_BODY()

public:
	/** Bots working on one target at a time (1 = one bot per pickup, 2 = two escorts); 0 = no limit. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Selector", meta = (ClampMin = "0"))
	int32 MaxBotsPerTarget = 0;

	UFUNCTION(BlueprintNativeEvent, Category = "Bots")
	AActor* SelectTarget(UBotComponent* Bot) const;

	/** Where to go for Target (past a door, beside a carrier); defaults to its location. Read once when a move starts. */
	UFUNCTION(BlueprintNativeEvent, BlueprintPure, Category = "Bots")
	FVector GetGoalLocation(UBotComponent* Bot, AActor* Target) const;

	/** Checked every tick while a behavior works on Target; false ends the behavior (a pickup taken, a flag picked up). */
	UFUNCTION(BlueprintNativeEvent, BlueprintPure, Category = "Bots")
	bool IsTargetValid(UBotComponent* Bot, AActor* Target) const;

	/** True when MaxBotsPerTarget other bots already work on Target. */
	UFUNCTION(BlueprintPure, Category = "Bots")
	bool IsTargetTaken(UBotComponent* Bot, AActor* Target) const;
};
