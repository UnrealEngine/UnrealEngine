// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "BotNavigationSubsystem.generated.h"

class ANavigationData;
class ANavMeshBoundsVolume;
class UBotMovementFeature;
class UBotNavigationUpdateTrigger;

/**
 * Gives a world without navigation data a navmesh at runtime, for bots. Server only.
 * Builds over the loaded levels and locks the navmesh once it is quiet, so doors, props and destruction never cost a rebuild while bots play.
 * The world movement feature's update triggers open update windows: the navmesh takes in the changes it skipped, then locks again.
 * Enabled when the world begins play by GameplayBots.Nav.Runtime or the world adapter's movement feature (bGenerateNavigationAtRuntime).
 */
UCLASS()
class GAMEPLAYBOTSMOVEMENT_API UBotNavigationSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	static UBotNavigationSubsystem* Get(const UObject* WorldContextObject);

	/** Does nothing when the world already has navigation data. Triggers and bounds come from WorldMovement (Levels Changed and every level without one). */
	void EnableRuntimeNavigation(const UBotMovementFeature* WorldMovement);

	/** Requests close together open one window. Grown bounds rebuild everything instead: a locked navmesh cannot resize. */
	void RequestUpdateWindow(const UObject* Requester);

	/** Rebuilds now, unlocking the navmesh for the build. */
	void RequestRebuild();

	bool IsRuntimeNavigationEnabled() const { return BoundsVolume != nullptr; }

	int32 GetNumPendingChanges() const;

	FString DescribeNavigation() const;

	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

private:
	void HandleConfigurationsLoaded();
	const UBotMovementFeature* GetWorldMovement() const;
	FBox CalculateNavigationBounds() const;
	void SpawnBoundsVolume(const FBox& Bounds);
	void ApplyBounds(const FBox& Bounds);
	void StartListening(const UBotMovementFeature* WorldMovement);
	void OpenUpdateWindow();
	void Unlock(bool bRebuild);
	void StartLockCheck();
	void LockWhenQuiet();

	UFUNCTION()
	void HandleGenerationFinished(ANavigationData* NavData);

	UPROPERTY(Transient)
	TObjectPtr<ANavMeshBoundsVolume> BoundsVolume;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UBotNavigationUpdateTrigger>> UpdateTriggers;

	FBox CurrentBounds = FBox(ForceInit);
	FString LastUpdateRequester;
	FTimerHandle UpdateRequestTimer;
	FTimerHandle LockCheckTimer;
	FDelegateHandle ConfigurationsLoadedHandle;
	double LastNavigationActivityTime = 0.0;
	double BuildStartTime = 0.0;
	double UpdateWindowOpenTime = 0.0;
	double LastBuildSeconds = 0.0;
	int32 BuildCount = 0;
	int32 UpdateWindowCount = 0;
	bool bLocked = false;
};
