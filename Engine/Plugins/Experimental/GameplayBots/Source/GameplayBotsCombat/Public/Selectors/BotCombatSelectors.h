// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BotTargetSelector.h"
#include "BotCombatSelectors.generated.h"

/** Nearest living pawn the combat feature calls hostile. */
UCLASS(meta = (DisplayName = "Nearest Hostile Pawn"))
class GAMEPLAYBOTSCOMBAT_API UBotTargetSelector_NearestHostile : public UBotTargetSelector
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Selector", meta = (ClampMin = "0"))
	float MaxDistance = 3000.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Selector")
	bool bRequireLineOfSight = true;

	virtual AActor* SelectTarget_Implementation(UBotComponent* Bot) const override;
};
