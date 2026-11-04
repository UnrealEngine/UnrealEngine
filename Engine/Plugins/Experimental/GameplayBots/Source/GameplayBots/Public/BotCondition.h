// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BotInstancedObject.h"
#include "BotCondition.generated.h"

class UBotComponent;

/** A check a behavior needs to start and to keep running (has a weapon, carries the flag...). */
UCLASS(Abstract, Blueprintable)
class GAMEPLAYBOTS_API UBotCondition : public UBotInstancedObject
{
	GENERATED_BODY()

public:
	/** Passes when IsMet returns false. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Condition")
	bool bInvert = false;

	bool Passes(UBotComponent* Bot) const;

	UFUNCTION(BlueprintNativeEvent, BlueprintPure, Category = "Bots")
	bool IsMet(UBotComponent* Bot) const;
};
