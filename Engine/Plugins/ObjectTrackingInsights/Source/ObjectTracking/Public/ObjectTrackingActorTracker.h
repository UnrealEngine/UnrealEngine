// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
		float SamplingDistance = 0.0f;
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

	// Registers an Actor for tracking. Its location will be sampled and emitted to the trace automatically when it moves more than SamplingDistance.
	// If no name override is provided, the Actor's GetName is used.
	// Can only be called from the game thread.
	OBJECTTRACKING_API void TrackActor(const AActor* InActor, const float SamplingDistance, const FStringView Category, const TOptional<FStringView> Name = TOptional<FStringView>{});
#endif // UE_TRACE_OBJECT_TRACKING_ENABLED

private:

#if UE_TRACE_OBJECT_TRACKING_ENABLED

	struct FTrackedActor
	{
		TWeakObjectPtr<const AActor> Actor;
		FString Category;
		FVector LastSampledLocation = FVector::ZeroVector;
		float SamplingDistanceSq = 0.0f;

		// Whether the actor was sampled at least once. Determines whether LastSampledLocation is valid or not
		bool bHasSample : 1 = false;

		// Whether this tracked Actor was registered manually by a caller, as opposed to being auto-tracked via matching rules
		bool bManuallyRegistered : 1 = false;
	};

	void OnWorldPostActorTick(UWorld* InWorld, ELevelTick InTickType, float InDeltaSeconds);

	void OnActorSpawned(AActor* InActor);
	void OnActorDestroyed(AActor* InActor);

	void OnLevelAddedToWorld(ULevel* InLevel, UWorld* InWorld);
	void OnPreLevelRemovedFromWorld(ULevel* InLevel, UWorld* InWorld);

	void BindActorHandlers(UWorld* InWorld);
	void UnbindActorHandlers(UWorld* InWorld);

	// Tracks InActor if it matches an active rule and isn't already tracked.
	void ConsiderActor(const AActor* InActor);

	// Stops tracking an Actor.
	void RemoveTrackedActor(uint64 InObjectId);

	// Applies the current rule set and updates the tracked actor list.
	void ApplyRules();

	// Unregisters all tracked actors and delegates
	void StopTracking();

	// Traces the position for Actors that moved past their threshold.
	void UpdateActorPositions();

	const ObjectTrackingRules::FResolvedRule* MatchRule(const AActor* InActor) const;
	TOptional<uint64> TrackActorFromRule(const AActor* InActor, const ObjectTrackingRules::FResolvedRule& InRule);
	TOptional<uint64> TrackActorInternal(const AActor* InActor, const float SamplingDistance, const FStringView Category, const TOptional<FStringView> Name = TOptional<FStringView>{}, const bool bIsExternal = false);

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
