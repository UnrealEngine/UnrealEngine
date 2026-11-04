// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BotService.h"
#include "BotCombatServices.generated.h"

/** Aims and fires at the nearest visible enemy within Range while its behavior runs (an objective run that shoots on the way). */
UCLASS(meta = (DisplayName = "Fight While Running"))
class GAMEPLAYBOTSCOMBAT_API UBotService_FightWhileRunning : public UBotService
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Fight While Running", meta = (ClampMin = "0"))
	float Range = 1500.f;

	UBotService_FightWhileRunning();

	virtual void StartService_Implementation(UBotComponent* Bot) override;
	virtual void TickService_Implementation(UBotComponent* Bot, float DeltaSeconds) override;
	virtual void StopService_Implementation(UBotComponent* Bot) override;

private:
	bool bFighting = false;
};
