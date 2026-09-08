// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "ObjectTrackingTrace.h"

#include "ObjectTrackingActorTracker.generated.h"

class AActor;
class ULevel;
class UWorld;

#if UE_TRACE_OBJECT_TRACKING_ENABLED
namespace ObjectTrackingRules
{
	// A single tracking rule.
	struct FResolvedRule
	{
		TSoftClassPtr<AActor> ActorClass;
		FString Category;
		float SamplingDistanceSq = 0.0f;
	};

	// Global registry of active rule sets.
	// Typically filled by UGameFeatureAction_TrackObjects
	// Only call from the game thread
	uint32 RegisterRuleSet(TArray<FResolvedRule> InRules);
	void UnregisterRuleSet(uint32 InHandle);
	void GetActiveRules(TArray<FResolvedRule>& OutRules);

	// Serial number that increases every time a rule set is added or removed
	uint32 GetSerial();
}
#endif // UE_TRACE_OBJECT_TRACKING_ENABLED

/**
 * Position tracker for the actor classes registered into ObjectTrackingRules.
 * The number of updates per frame is limited by Trace.ObjectTracking.MaxLocationUpdatesPerFrame
 */
UCLASS()
class UObjectTrackingActorTracker : public UWorldSubsystem
{
	GENERATED_BODY()

public:

	//~ Begin UWorldSubsystem Interface.
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	//~ End UWorldSubsystem Interface.

#if UE_TRACE_OBJECT_TRACKING_ENABLED

	//~ Begin USubsystem Interface.
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	//~ End USubsystem Interface.
#endif // UE_TRACE_OBJECT_TRACKING_ENABLED

private:

#if UE_TRACE_OBJECT_TRACKING_ENABLED

	struct FTrackedActor
	{
		TWeakObjectPtr<AActor> Actor;
		FString Category;
		FVector LastSampledLocation = FVector::ZeroVector;
		float SamplingDistanceSq = 0.0f;
		bool bRegistered : 1 = false;
		bool bHasSample : 1 = false;
	};

	void OnWorldPostActorTick(UWorld* InWorld, ELevelTick InTickType, float InDeltaSeconds);

	void OnActorSpawned(AActor* InActor);
	void OnActorDestroyed(AActor* InActor);

	void OnLevelAddedToWorld(ULevel* InLevel, UWorld* InWorld);
	void OnPreLevelRemovedFromWorld(ULevel* InLevel, UWorld* InWorld);

	void BindActorHandlers(UWorld* InWorld);
	void UnbindActorHandlers(UWorld* InWorld);

	// Tracks InActor if it matches an active rule and isn't already tracked.
	void ConsiderActor(AActor* InActor);

	// Stops tracking an Actor.
	void RemoveTrackedActor(uint64 InObjectId);

	// Applies the current rule set and updates the tracked actor list.
	void ApplyRules();

	// Unregisters all tracked actors and delegates
	void StopTracking();

	// Traces the position for Actors that moved past their threshold.
	void UpdateActorPositions();

	const ObjectTrackingRules::FResolvedRule* MatchRule(const AActor* InActor) const;
	void TrackActor(AActor* InActor, const ObjectTrackingRules::FResolvedRule& InRule);

	FDelegateHandle SpawnedHandle;
	FDelegateHandle DestroyedHandle;
	FDelegateHandle LevelAddedHandle;
	FDelegateHandle LevelRemovedHandle;
	FDelegateHandle PostActorTickHandle;

	TArray<ObjectTrackingRules::FResolvedRule> ActiveRules;

	TMap<uint64, FTrackedActor> TrackedActors;

	uint32 CachedRulesSerial = MAX_uint32;

	// Round-robin resume point into TrackedActors for the per-frame object cap.
	uint32 UpdateCursor = 0;
#endif // UE_TRACE_OBJECT_TRACKING_ENABLED
};
