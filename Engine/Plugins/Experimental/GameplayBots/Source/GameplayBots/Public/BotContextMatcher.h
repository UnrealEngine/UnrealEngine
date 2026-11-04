// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BotInstancedObject.h"
#include "Templates/SubclassOf.h"
#include "BotContextMatcher.generated.h"

class UBotComponent;

/** Decides whether a configuration's context is active. Bot is null when resolving for the world (e.g. before spawning). */
UCLASS(Abstract, Blueprintable)
class GAMEPLAYBOTS_API UBotContextMatcher : public UBotInstancedObject
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintNativeEvent, Category = "Bots")
	bool FindActiveContext(UBotComponent* Bot, TSubclassOf<UObject> ContextClass, UObject*& OutContext) const;
};
