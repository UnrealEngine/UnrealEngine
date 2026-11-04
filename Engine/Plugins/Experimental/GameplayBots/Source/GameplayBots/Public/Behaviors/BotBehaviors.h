// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BotBehavior.h"
#include "BotBehaviors.generated.h"

UCLASS(meta = (DisplayName = "Wait"))
class GAMEPLAYBOTS_API UBotBehavior_Wait : public UBotBehavior
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Wait", meta = (ClampMin = "0"))
	float Seconds = 1.f;

	virtual void StartBehavior_Implementation(UBotComponent* Bot) override;
	virtual EBotBehaviorStatus TickBehavior_Implementation(UBotComponent* Bot, float DeltaSeconds) override;

private:
	float Elapsed = 0.f;
};
