// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DataAsset.h"
#include "BotConfiguration.generated.h"

class UBotBehavior;
class UBotComponent;
class UBotContextMatcher;
class UBotDecisionPolicy;
class UBotGameAdapter;

/**
 * Bot setup for one game context (a game mode, an arena actor, ...). The game never references it:
 * the bots subsystem finds every configuration and picks, per bot, the highest-priority one whose context is active.
 */
UCLASS(BlueprintType)
class GAMEPLAYBOTS_API UBotConfiguration : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	static const FPrimaryAssetType PrimaryAssetType;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Context", meta = (AllowAbstract = "true"))
	TSoftClassPtr<UObject> ContextClass;

	/** Defaults to the game mode matcher. */
	UPROPERTY(EditAnywhere, Instanced, BlueprintReadOnly, Category = "Context")
	TObjectPtr<UBotContextMatcher> Matcher;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Context")
	int32 Priority = 0;

	UPROPERTY(EditAnywhere, Instanced, BlueprintReadOnly, Category = "Behaviors")
	TArray<TObjectPtr<UBotBehavior>> Behaviors;

	/** Orders the startable behaviors each time a bot picks one. Defaults to priority; plug a smarter decision maker (scores, a planner, a language model) in here. */
	UPROPERTY(EditAnywhere, Instanced, BlueprintReadOnly, Category = "Behaviors")
	TObjectPtr<UBotDecisionPolicy> DecisionPolicy;

	/** These bots run no behaviors and wait for commands (tools, tests). UBotComponent::SetManualDrive overrides it per bot. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Behaviors")
	bool bManualDrive = false;

	/** Optional; when empty the next matching configuration's adapter is used. */
	UPROPERTY(EditAnywhere, Instanced, BlueprintReadOnly, Category = "Game")
	TObjectPtr<UBotGameAdapter> GameAdapter;

	UBotConfiguration();

	bool TryMatch(UBotComponent* Bot, UObject*& OutContext) const;

#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif

	virtual FPrimaryAssetId GetPrimaryAssetId() const override;
};
