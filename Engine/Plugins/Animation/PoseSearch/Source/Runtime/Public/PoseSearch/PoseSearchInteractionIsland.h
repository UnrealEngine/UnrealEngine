// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PoseSearch/PoseSearchLibrary.h"

struct FPoseSearchInteractionBlueprintResult;
struct FPoseSearchContinuingProperties;
class UCharacterMovementComponent;
class UMultiAnimAsset;

namespace UE::PoseSearch
{
struct FInteractionIsland;

// Experimental, this feature might be removed without warning, not for production use
struct FInteractionSearchContext
{
	// @todo: since AnimContexts, HistoryCollectors, Roles, and BroadPhaseRadiuses have the same cardinality,
	// add an array of structs instead of many arrays
	TArray<TWeakObjectPtr<const UObject>, TInlineAllocator<PreallocatedRolesNum>> AnimContexts;
	// @todo: perhaps use the animnode of the pose history collector instead
	TArray<const FAnimNode_PoseSearchHistoryCollector_Base*, TInlineAllocator<PreallocatedRolesNum>> HistoryCollectors;
	TArray<UE::PoseSearch::FRole, TInlineAllocator<PreallocatedRolesNum>> Roles;

#if ENABLE_DRAW_DEBUG
	TArray<float> BroadPhaseRadiuses;
#endif // ENABLE_DRAW_DEBUG

	float MaxCost = MAX_flt;

	TWeakObjectPtr<const UPoseSearchDatabase> Database;
	FPoseSearchContinuingProperties ContinuingProperties;

	bool IsValid() const { return !AnimContexts.IsEmpty(); }
	bool IsEquivalent(const FInteractionSearchContext& Other) const;
	bool GetActorTransforms(TArrayView<FTransform> ActorTransforms, const UMultiAnimAsset* MultiAnimAsset) const;

#if DO_CHECK
	bool CheckForConsistency() const;
#endif // DO_CHECK
};

// Experimental, this feature might be removed without warning, not for production use
struct FInteractionSearchResult : public FSearchResult
{
	int32 SearchIndex = INDEX_NONE;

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
	
	FInteractionIsland(ULevel* Level);
	~FInteractionIsland();

	bool DoSearch_AnyThread(UObject* AnimContext, const FPoseSearchContinuingProperties& ContinuingProperties, FPoseSearchInteractionBlueprintResult& Result);
	UE::PoseSearch::FInteractionSearchContext FindSearchContext_AnyThread(UObject* AnimContext);

	const TArray<TWeakObjectPtr<UActorComponent>>& GetPreTickComponents() const { return PreTickComponents; }
	const TArray<TWeakObjectPtr<UActorComponent>>& GetPostTickComponents() const { return PostTickComponents; }
	const TArray<FInteractionSearchContext>& GetSearchContexts() const { return SearchContexts; }
	const TArray<FInteractionSearchResult>& GetSearchResults() const { return SearchResults; }

	bool IsUninjected() const;
	void InjectToActor(const UObject* AnimContext);
	void Uninject();

	static UActorComponent* FindPreTickComponent(const AActor* Actor);
	static UActorComponent* FindPostTickComponent(const AActor* Actor);

	const FInteractionSearchResult* FindSearchResult(const FInteractionSearchContext& SearchContext) const;
	void AddSearchContext(const FInteractionSearchContext& SearchContext);

	void DebugDraw(const FColor& Color = FColor::Red) const;

private:
	bool GetResult_AnyThread(UObject* AnimContext, FPoseSearchInteractionBlueprintResult& Result);

	struct FPreTickFunction : public FTickFunction
	{
		virtual void ExecuteTick(float DeltaTime, enum ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent) override;
		virtual FString DiagnosticMessage() override { return TEXT("FPreTickFunction"); }
		FInteractionIsland* Island = nullptr;
	};
	FPreTickFunction PreTickFunction;

	struct FPostTickFunction : public FTickFunction
	{
		virtual void ExecuteTick(float DeltaTime, enum ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent) override;
		virtual FString DiagnosticMessage() override { return TEXT("FPostTickFunction"); }
	};
	FPostTickFunction PostTickFunction;

	TArray<TWeakObjectPtr<UActorComponent>> PreTickComponents;
	TArray<TWeakObjectPtr<UActorComponent>> PostTickComponents;
	
	// there's one FSearchContext for each search we need to perform (including all the possible roles permutations). Added by UPoseSearchInteractionSubsystem::Tick
	TArray<FInteractionSearchContext> SearchContexts;

	// SearchResults contains only the best results, and it has not necessarly the same cardinality as SearchContexts. usually SearchResults.Num() < SearchContexts.Num()
	TArray<FInteractionSearchResult> SearchResults;
	bool bSearchPerfomed = false;

	FCriticalSection SearchResultsMutex;
};

} // namespace UE::PoseSearch
