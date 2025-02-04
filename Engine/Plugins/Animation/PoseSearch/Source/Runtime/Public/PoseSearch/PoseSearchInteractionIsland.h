// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PoseSearch/PoseSearchInteractionValidator.h"
#include "PoseSearch/PoseSearchLibrary.h"

struct FPoseSearchInteractionBlueprintResult;
struct FPoseSearchContinuingProperties;
class UCharacterMovementComponent;
class UMultiAnimAsset;
class UPoseSearchInteractionSubsystem;

namespace UE::PoseSearch
{
struct FInteractionIsland;
struct IInteractionIslandDependency;

// Experimental, this feature might be removed without warning, not for production use
struct FInteractionSearchContextBase
{
	TArray<TWeakObjectPtr<const UObject>, TInlineAllocator<PreallocatedRolesNum>> AnimContexts;
	TArray<const UE::PoseSearch::IPoseHistory*, TInlineAllocator<PreallocatedRolesNum>> PoseHistories;
	TArray<UE::PoseSearch::FRole, TInlineAllocator<PreallocatedRolesNum>> Roles;

	TWeakObjectPtr<const UPoseSearchDatabase> Database;
	bool bDisableCollisions = false;

	bool IsValid() const { return !AnimContexts.IsEmpty(); }
	bool IsEquivalent(const FInteractionSearchContextBase& Other) const;

#if ENABLE_VISUAL_LOG
	void VLogContext(const FColor& Color) const;
#endif // ENABLE_VISUAL_LOG

#if DO_CHECK
	// method that queries the HistoryCollectors. the PoseHistory will complain if accessed in a non thread safe manner!
	void TestHistoryCollectorsThreadingAccess() const;
	bool CheckForConsistency() const;
#endif // DO_CHECK
};

// Experimental, this feature might be removed without warning, not for production use
struct FInteractionSearchContext : FInteractionSearchContextBase
{
	// TWeakObjectPtr version of FPoseSearchContinuingProperties to be GC friendly
	TWeakObjectPtr<const UObject> PlayingAsset = nullptr;
	float PlayingAssetAccumulatedTime = 0.f;
	EPoseSearchInterruptMode InterruptMode = EPoseSearchInterruptMode::DoNotInterrupt;

	FPoseSearchContinuingProperties GetContinuingProperties() const
	{
		FPoseSearchContinuingProperties ContinuingProperties;
		ContinuingProperties.PlayingAsset = PlayingAsset.Get();
		ContinuingProperties.PlayingAssetAccumulatedTime = PlayingAssetAccumulatedTime;
		ContinuingProperties.InterruptMode = InterruptMode;
		return ContinuingProperties;
	}
};
// Experimental, this feature might be removed without warning, not for production use
typedef TArray<FInteractionSearchContext, TInlineAllocator<PreallocatedSearchesNum, TMemStackAllocator<>>> FInteractionSearchContexts;

// Experimental, this feature might be removed without warning, not for production use
struct FInteractionSearchResult : public FSearchResult
{
	int32 SearchIndex = INDEX_NONE;

	// cached actors root transforms for all the roles in SelectedAnimation (as UMultiAnimAsset),
	// so we don't have to query the pose history to gather it when it's not thread safe to do so
	TArray<FTransform, TInlineAllocator<PreallocatedRolesNum>> ActorRootTransforms;

	// cached actors root bone transforms for all the roles in SelectedAnimation (as UMultiAnimAsset),
	// so we don't have to query the pose history to gather it when it's not thread safe to do so
	TArray<FTransform, TInlineAllocator<PreallocatedRolesNum>> ActorRootBoneTransforms;

	bool operator==(const FInteractionSearchResult& Other) const;
};

// Experimental, this feature might be removed without warning, not for production use
// FInteractionIsland contains ticks functions injected between the interacting actors PreTickComponent (UCharacterMovementComponent, or UCharacterMoverComponent)
// and PostTickComponent (USkeletalMeshComponent, or WIP UAnimNextComponent)
// to create a execution threading fence to be able to perform motion matching searches between the involved characters in a thread safe manner.
// Look at UPoseSearchInteractionSubsystem "Execution model and threading details" for additional information
struct FInteractionIsland
{
	UE_NONCOPYABLE(FInteractionIsland);
	
	FInteractionIsland(ULevel* Level, UPoseSearchInteractionSubsystem* Subsystem);
	~FInteractionIsland();

	bool DoSearch_AnyThread(const UObject* AnimContext, const FPoseSearchContinuingProperties& ContinuingProperties, FPoseSearchInteractionBlueprintResult& Result);

	const TArray<TWeakObjectPtr<UActorComponent>>& GetPreTickComponents() const { return PreTickComponents; }
	const TArray<TWeakObjectPtr<UActorComponent>>& GetPostTickComponents() const { return PostTickComponents; }
	const TArray<TWeakObjectPtr<const UObject>>& GetIslandAnimContexts() const { return IslandAnimContexts; }
	const TArray<FInteractionSearchContext>& GetSearchContexts() const { return SearchContexts; }
	const TArray<FInteractionSearchResult>& GetSearchResults() const { return SearchResults; }

	const FInteractionSearchResult* FindSearchResult(const FInteractionSearchContext& SearchContext) const;

	bool IsInitialized() const;
	void AddSearchContext(const FInteractionSearchContext& SearchContext);
	void Uninitialize(bool bValidateTickDependencies);

	bool HasTickDependencies() const;
	void InjectToActor(const UObject* AnimContext, bool bAddTickDependencies);

private:
	void AddTickDependencies(UActorComponent* InPreTickComponent, UActorComponent* InPostTickComponent, bool bInIsMainActor);
	void RemoveTickDependencies(bool bValidateTickDependencies);
	IInteractionIslandDependency* FindCustomDependency(UActorComponent* InTickComponent) const;

	bool GetResult_AnyThread(const UObject* AnimContext, FPoseSearchInteractionBlueprintResult& Result);
	const UObject* GetMainAnimContext() const;
	const AActor* GetMainActor() const;
	bool CanPerformSearch(const UObject* AnimContext) const;

#if ENABLE_ANIM_DEBUG
	void LogTickDependencies() const;
#endif // ENABLE_ANIM_DEBUG
	
	struct FPreTickFunction : public FTickFunction
	{
		virtual void ExecuteTick(float DeltaTime, enum ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent) override;
		virtual FString DiagnosticMessage() override { return TEXT("UE::PoseSearch::FInteractionIsland::FPreTickFunction"); }
		FInteractionIsland* Island = nullptr;
	};
	FPreTickFunction PreTickFunction;

	struct FPostTickFunction : public FTickFunction
	{
		virtual void ExecuteTick(float DeltaTime, enum ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent) override;
		virtual FString DiagnosticMessage() override { return TEXT("UE::PoseSearch::FInteractionIsland::FPostTickFunction"); }
		FInteractionIsland* Island = nullptr;
	};
	FPostTickFunction PostTickFunction;
	bool bHasTickDependencies = false;

	TArray<TWeakObjectPtr<UActorComponent>> PreTickComponents;
	TArray<TWeakObjectPtr<UActorComponent>> PostTickComponents;
	// all the AnimContext in this island. Each SearchContexts will contain a subset of IslandAnimContexts 
	TArray<TWeakObjectPtr<const UObject>> IslandAnimContexts;

	// there's one FSearchContext for each search we need to perform (including all the possible roles permutations). Added by UPoseSearchInteractionSubsystem::Tick
	// islands don't get deallocated, so this array once warmed up will not hit the allocator and waste cycles
	TArray<FInteractionSearchContext> SearchContexts;

	// SearchResults contains only the best results, and it has not necessarly the same cardinality as SearchContexts. usually SearchResults.Num() < SearchContexts.Num()
	// islands don't get deallocated, so this array once warmed up will not hit the allocator and waste cycles
	TArray<FInteractionSearchResult> SearchResults;
	bool bSearchPerfomed = false;

	UPoseSearchInteractionSubsystem* InteractionSubsystem = nullptr;

#if UE_POSE_SEARCH_ENABLE_ISLAND_CRITICAL_SECTION
	FCriticalSection SearchResultsMutex;
#endif // UE_POSE_SEARCH_ENABLE_ISLAND_CRITICAL_SECTION

#if ENABLE_ANIM_DEBUG
	// used to analyze thread safety
	friend struct UE::PoseSearch::FInteractionValidator;
	FThreadSafeCounter InteractionIslandThreadSafeCounter = 0;
	FThreadSafeCounter TickFunctionsThreadSafeCounter = 0;
	bool bPreTickFunctionExecuted = false;
	bool bPostTickFunctionExecuted = false;
#endif // ENABLE_ANIM_DEBUG
};

// Experimental, this feature might be removed without warning, not for production use
// Allows systems other than regular actor components to hook into interaction island dependencies 
struct IInteractionIslandDependency : public IModularFeature
{
	POSESEARCH_API static inline FName FeatureName = "IInteractionIslandDependency";

	virtual ~IInteractionIslandDependency() = default;

	virtual bool CanMakeDependency(const UObject* InIslandObject, const UObject* InObject) const = 0;
	virtual void AddPrerequisite(UObject* InIslandObject, FTickFunction& InIslandTickFunction, UObject* InObject) const = 0;
	virtual void AddSubsequent(UObject* InIslandObject, FTickFunction& InIslandTickFunction, UObject* InObject) const = 0;
	virtual void RemovePrerequisite(UObject* InIslandObject, FTickFunction& InIslandTickFunction, UObject* InObject) const = 0;
	virtual void RemoveSubsequent(UObject* InIslandObject, FTickFunction& InIslandTickFunction, UObject* InObject) const = 0;
};

} // namespace UE::PoseSearch
