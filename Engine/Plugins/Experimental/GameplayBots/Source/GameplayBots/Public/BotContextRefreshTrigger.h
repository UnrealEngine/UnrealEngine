// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BotInstancedObject.h"
#include "BotContextRefreshTrigger.generated.h"

class ULevel;

/**
 * A game event after which every bot re-checks its context at once (an arena went live, a round ended, a level streamed in),
 * instead of waiting for the next poll. Listed on the game adapter; the game adds its own in Blueprint or C++.
 */
UCLASS(Abstract, Blueprintable)
class GAMEPLAYBOTS_API UBotContextRefreshTrigger : public UBotInstancedObject
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintNativeEvent, Category = "Bots|Context")
	void StartListening();

	UFUNCTION(BlueprintNativeEvent, Category = "Bots|Context")
	void StopListening();

	/** Every bot in the world re-resolves its configuration and context now. */
	UFUNCTION(BlueprintCallable, Category = "Bots|Context")
	void RequestContextRefresh();
};

/** Levels added or removed. */
UCLASS(DisplayName = "Levels Changed")
class GAMEPLAYBOTS_API UBotContextRefreshTrigger_LevelsChanged : public UBotContextRefreshTrigger
{
	GENERATED_BODY()

public:
	virtual void StartListening_Implementation() override;
	virtual void StopListening_Implementation() override;

private:
	void HandleLevelsChanged(ULevel* Level, UWorld* World);

	FDelegateHandle LevelAddedHandle;
	FDelegateHandle LevelRemovedHandle;
};
