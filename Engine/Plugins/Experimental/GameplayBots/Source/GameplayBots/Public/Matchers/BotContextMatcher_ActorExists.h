// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BotContextMatcher.h"
#include "BotContextMatcher_ActorExists.generated.h"

/** Active when an actor of ContextClass exists; the context is the one nearest the bot's pawn (or the first one found). */
UCLASS(meta = (DisplayName = "Actor Exists (nearest)"))
class GAMEPLAYBOTS_API UBotContextMatcher_ActorExists : public UBotContextMatcher
{
	GENERATED_BODY()

public:
	/** 0 = any distance. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Matcher", meta = (ClampMin = "0"))
	float MaxDistance = 0.f;

	virtual bool FindActiveContext_Implementation(UBotComponent* Bot, TSubclassOf<UObject> ContextClass, UObject*& OutContext) const override;
};
