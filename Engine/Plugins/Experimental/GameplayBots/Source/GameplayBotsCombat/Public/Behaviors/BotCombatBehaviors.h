// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BotBehavior.h"
#include "BotCombatBehaviors.generated.h"

class AActor;
class UBotTargetSelector;

/** Aims at the selected enemy and fires (combat feature); closes in beyond PreferredRange when the game has the movement feature. */
UCLASS(meta = (DisplayName = "Engage"))
class GAMEPLAYBOTSCOMBAT_API UBotBehavior_Engage : public UBotBehavior
{
	GENERATED_BODY()

public:
	/** Defaults to the nearest visible hostile pawn. */
	UPROPERTY(EditAnywhere, Instanced, BlueprintReadOnly, Category = "Engage")
	TObjectPtr<UBotTargetSelector> Target;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Engage", meta = (ClampMin = "0"))
	float PreferredRange = 1200.f;

	/** Seconds without line of sight before giving up. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Engage", meta = (ClampMin = "0"))
	float LoseSightSeconds = 2.f;

	UBotBehavior_Engage();

	virtual bool CanStart_Implementation(UBotComponent* Bot) override;
	virtual void StartBehavior_Implementation(UBotComponent* Bot) override;
	virtual EBotBehaviorStatus TickBehavior_Implementation(UBotComponent* Bot, float DeltaSeconds) override;

private:
	UPROPERTY(Transient)
	TObjectPtr<AActor> Enemy;

	float SecondsWithoutSight = 0.f;
	bool bClosingIn = false;
};
