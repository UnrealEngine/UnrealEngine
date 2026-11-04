// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BotInstancedObject.h"
#include "TimerManager.h"
#include "BotNavigationUpdateTrigger.generated.h"

class ULevel;

/**
 * Tells the locked runtime navmesh when to take in the changes it skipped (opened doors, moved platforms).
 * Each request opens an update window: the navmesh applies the pending changes and locks again once quiet.
 */
UCLASS(Abstract, Blueprintable)
class GAMEPLAYBOTSMOVEMENT_API UBotNavigationUpdateTrigger : public UBotInstancedObject
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintNativeEvent, Category = "Bots|Navigation")
	void StartListening();

	UFUNCTION(BlueprintNativeEvent, Category = "Bots|Navigation")
	void StopListening();

	/** Requests close together open one window. */
	UFUNCTION(BlueprintCallable, Category = "Bots|Navigation")
	void RequestNavigationUpdate();

	UFUNCTION(BlueprintPure, Category = "Bots|Navigation")
	bool HasPendingNavigationChanges() const;
};

/** Levels added or removed. */
UCLASS(DisplayName = "Levels Changed")
class GAMEPLAYBOTSMOVEMENT_API UBotNavigationUpdateTrigger_LevelsChanged : public UBotNavigationUpdateTrigger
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

/** Every IntervalSeconds, when changes are pending. */
UCLASS(DisplayName = "Interval")
class GAMEPLAYBOTSMOVEMENT_API UBotNavigationUpdateTrigger_Interval : public UBotNavigationUpdateTrigger
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Navigation", meta = (ClampMin = "0.5"))
	float IntervalSeconds = 5.f;

	virtual void StartListening_Implementation() override;
	virtual void StopListening_Implementation() override;

private:
	void HandleInterval();

	FTimerHandle IntervalTimer;
};
