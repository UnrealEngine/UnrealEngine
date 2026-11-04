// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BotInstancedObject.h"
#include "BotDecisionPolicy.generated.h"

class UBotBehavior;
class UBotComponent;

/**
 * Decides which behavior a bot tries next. Set on a UBotConfiguration; each bot runs its own copy, so a policy can keep per-bot state.
 * The default picks by priority. A game that wants smarter bots plugs its own decision maker in here (a utility score, a planner,
 * a local or remote language model): subclass in C++ or Blueprint and order the candidates. Behaviors, features and the runner stay the same.
 */
UCLASS(Abstract, Blueprintable)
class GAMEPLAYBOTS_API UBotDecisionPolicy : public UBotInstancedObject
{
	GENERATED_BODY()

public:
	/**
	 * Orders Candidates by preference. The runner starts the first one whose CanStart passes; an empty result starts nothing this time.
	 * Candidates are ready (no cooldown or failure backoff), have their required features and pass their conditions.
	 * Bot->GetRecentResults() and the features' state describe what the bot did and is doing.
	 */
	UFUNCTION(BlueprintNativeEvent, Category = "Bots")
	TArray<UBotBehavior*> OrderBehaviors(UBotComponent* Bot, const TArray<UBotBehavior*>& Candidates) const;
};

/** Highest priority first; on equal priority, the behavior that ran least recently. */
UCLASS(meta = (DisplayName = "Priority"))
class GAMEPLAYBOTS_API UBotDecisionPolicy_Priority : public UBotDecisionPolicy
{
	GENERATED_BODY()

public:
	virtual TArray<UBotBehavior*> OrderBehaviors_Implementation(UBotComponent* Bot, const TArray<UBotBehavior*>& Candidates) const override;
};
