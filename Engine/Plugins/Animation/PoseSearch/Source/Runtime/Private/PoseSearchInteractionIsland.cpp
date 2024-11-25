// Copyright Epic Games, Inc. All Rights Reserved.

#include "PoseSearch/PoseSearchInteractionIsland.h"
#include "Animation/AnimClassInterface.h"
#include "Animation/AnimInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "PoseSearch/PoseSearchInteractionLibrary.h"
#include "DrawDebugHelpers.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "PoseSearch/AnimNode_PoseSearchHistoryCollector.h"
#include "PoseSearch/MultiAnimAsset.h"
#include "PoseSearch/PoseSearchLibrary.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "PoseSearch/PoseSearchSchema.h"

namespace UE::PoseSearch
{

#if ENABLE_DRAW_DEBUG && ENABLE_ANIM_DEBUG
static bool GVarPoseSearchInteractionShowIslands = false;
static FAutoConsoleVariableRef CVarPoseSearchInteractionShowIslands(TEXT("a.PoseSearchInteraction.ShowIslands"), GVarPoseSearchInteractionShowIslands, TEXT("Show Pose Search Interaction Islands"));
#endif // ENABLE_DRAW_DEBUG && ENABLE_ANIM_DEBUG

static int32 GVarPoseSearchInteractionIslandResultPolicy = 1;
static FAutoConsoleVariableRef CVarPoseSearchInteractionIslandResultPolicy(TEXT("a.PoseSearchInteraction.IslandResultPolicy"), GVarPoseSearchInteractionIslandResultPolicy, TEXT("0: only best result is valid\n1: assign from best to worst result"));

// Utils functions
///////////////////////////////////////////////////////////
static FInteractionSearchResult InitSearchResult(const FSearchResult& SearchResult, const FInteractionSearchContext& SearchContext, int32 SearchIndex)
{
	FInteractionSearchResult InteractionSearchResult;
	static_cast<FSearchResult&>(InteractionSearchResult) = SearchResult;
	InteractionSearchResult.SearchIndex = SearchIndex;

	const int32 AnimContextsNum = SearchContext.AnimContexts.Num();
	InteractionSearchResult.ActorRootTransforms.SetNum(AnimContextsNum);
	InteractionSearchResult.ActorRootBoneTransforms.SetNum(AnimContextsNum);

	for (int32 AnimContextIndex = 0; AnimContextIndex < AnimContextsNum; ++AnimContextIndex)
	{
		if (const UObject* AnimContext = SearchContext.AnimContexts[AnimContextIndex].Get())
		{
			if (const UAnimInstance* AnimInstance = Cast<UAnimInstance>(AnimContext))
			{
				if (const FAnimNode_PoseSearchHistoryCollector_Base* HistoryCollector = SearchContext.HistoryCollectors[AnimContextIndex])
				{
					const USkeleton* Skeleton = AnimInstance->GetRequiredBonesOnAnyThread().GetSkeletonAsset();
					check(Skeleton);
					HistoryCollector->GetPoseHistory().GetTransformAtTime(0.f, InteractionSearchResult.ActorRootBoneTransforms[AnimContextIndex], Skeleton, RootBoneIndexType, ComponentSpaceIndexType);

					// @todo: should we use the pose history ActorRootTransforms?
					//HistoryCollector->GetPoseHistory().GetTransformAtTime(0.f, InteractionSearchResult.ActorRootTransforms[AnimContextIndex], Skeleton, ComponentSpaceIndexType, WorldSpaceIndexType);
					InteractionSearchResult.ActorRootTransforms[AnimContextIndex] = AnimInstance->GetSkelMeshComponent()->GetComponentTransform();
				}
				else
				{
					InteractionSearchResult.ActorRootBoneTransforms[AnimContextIndex] = FTransform::Identity;
					InteractionSearchResult.ActorRootTransforms[AnimContextIndex] = AnimInstance->GetSkelMeshComponent()->GetComponentTransform();
				}
			}
			else
			{
				unimplemented();
				InteractionSearchResult.ActorRootTransforms[AnimContextIndex] = FTransform::Identity;
				InteractionSearchResult.ActorRootBoneTransforms[AnimContextIndex] = FTransform::Identity;
			}
		}
		else
		{
			InteractionSearchResult.ActorRootTransforms[AnimContextIndex] = FTransform::Identity;
			InteractionSearchResult.ActorRootBoneTransforms[AnimContextIndex] = FTransform::Identity;
		}
	}

	return InteractionSearchResult;
}

typedef TSet<const UObject*, DefaultKeyFuncs<const UObject*>, TInlineSetAllocator<64, TMemStackSetAllocator<>>> FVisitedAnimContexts;

static bool IsPoseSearchResultUsable(int32 SearchIndex, TConstArrayView<FSearchResult> PoseSearchResults, TConstArrayView<FInteractionSearchContext> SearchContexts, const FVisitedAnimContexts& VisitedAnimContexts)
{
	if (!PoseSearchResults[SearchIndex].IsValid())
	{
		return false;
	}

	for (const TWeakObjectPtr<const UObject>& SearchAnimContext : SearchContexts[SearchIndex].AnimContexts)
	{
		if (const UObject* ValidSearchAnimContext = SearchAnimContext.Get())
		{
			if (VisitedAnimContexts.Find(ValidSearchAnimContext))
			{
				return false;
			}
		}
		else
		{
			return false;
		}
	}

	return true;
}

static void InitSearchResults(TArray<FInteractionSearchResult>& SearchResults, TConstArrayView<FSearchResult> PoseSearchResults, TConstArrayView<FInteractionSearchContext> SearchContexts)
{
	SearchResults.Reset();

	if (!PoseSearchResults.IsEmpty())
	{
		TArray<int32, TMemStackAllocator<>> SortedPoseSearchResults;
		SortedPoseSearchResults.SetNum(PoseSearchResults.Num());
		for (int32 Index = 0; Index < PoseSearchResults.Num(); ++Index)
		{
			SortedPoseSearchResults[Index] = Index;
		}

		SortedPoseSearchResults.StableSort([&SearchContexts, &PoseSearchResults](int32 IndexA, int32 IndexB)
			{
				const bool IsValidA = PoseSearchResults[IndexA].IsValid();
				const bool IsValidB = PoseSearchResults[IndexB].IsValid();

				if (IsValidA && !IsValidB)
				{
					return true;
				}

				if (!IsValidA && IsValidB)
				{
					return false;
				}

				if (!IsValidA && !IsValidB)
				{
					return true;
				}

				const int32 NumRolesA = SearchContexts[IndexA].Roles.Num();
				const int32 NumRolesB = SearchContexts[IndexB].Roles.Num();

				if (NumRolesA > NumRolesB)
				{
					return true;
				}

				if (NumRolesA < NumRolesB)
				{
					return false;
				}

				return PoseSearchResults[IndexA].PoseCost < PoseSearchResults[IndexB].PoseCost;
			});

		if (GVarPoseSearchInteractionIslandResultPolicy == 0)
		{
			// only best, valid with the highest cardinality in roles, result is valid
			const int32 BestSearchIndex = SortedPoseSearchResults[0];
			if (PoseSearchResults[BestSearchIndex].IsValid())
			{
				SearchResults.SetNum(1, EAllowShrinking::No);
				SearchResults[0] = InitSearchResult(PoseSearchResults[BestSearchIndex], SearchContexts[BestSearchIndex], BestSearchIndex);
			}
		}
		else
		{
			// assign from best to worst result
			FVisitedAnimContexts VisitedAnimContexts;
			for (int32 SearchIndex : SortedPoseSearchResults)
			{
				if (IsPoseSearchResultUsable(SearchIndex, PoseSearchResults, SearchContexts, VisitedAnimContexts))
				{
					SearchResults.Add(InitSearchResult(PoseSearchResults[SearchIndex], SearchContexts[SearchIndex], SearchIndex));
					
					for (const TWeakObjectPtr<const UObject>& SearchAnimContext : SearchContexts[SearchIndex].AnimContexts)
					{
						check(SearchAnimContext.Get());
						VisitedAnimContexts.Add(SearchAnimContext.Get());
					}
				}
			}
		}
	}
}

// FInteractionSearchContext
///////////////////////////////////////////////////////////
bool FInteractionSearchContext::IsEquivalent(const FInteractionSearchContext& Other) const
{
	if (Database != Other.Database)
	{
		return false;
	}

	const int32 Num = AnimContexts.Num();
	if (Num != Other.AnimContexts.Num())
	{
		return false;
	}

	int32 CommonRoledAnimContexts = 0;
	for (int32 IndexThis = 0; IndexThis < Num; ++IndexThis)
	{
		for (int32 IndexOther = 0; IndexOther < Num; ++IndexOther)
		{
			if (AnimContexts[IndexThis] == Other.AnimContexts[IndexOther] &&
				HistoryCollectors[IndexThis] == Other.HistoryCollectors[IndexOther] &&
				Roles[IndexThis] == Other.Roles[IndexOther])
			{
				++CommonRoledAnimContexts;
			}
		}
	}

	// using >= in case there are duplicated AnimContexts in this or Other (this->IsValid() should be false!)
	if (CommonRoledAnimContexts >= Num)
	{
		return true;
	}

	return false;
}

#if DO_CHECK
bool FInteractionSearchContext::CheckForConsistency() const
{
	if (Database == nullptr)
	{
		return false;
	}

	const int32 Num = AnimContexts.Num();
	if (Num < 1)
	{
		return false;
	}

	if (Num != HistoryCollectors.Num())
	{
		return false;
	}

	if (Num != Roles.Num())
	{
		return false;
	}

	for (int32 IndexA = 0; IndexA < Num; ++IndexA)
	{
		if (AnimContexts[IndexA] == nullptr)
		{
			return false;
		}

		for (int32 IndexB = IndexA + 1; IndexB < Num; ++IndexB)
		{
			if (AnimContexts[IndexA] == AnimContexts[IndexB])
			{
				return false;
			}
		}
	}

	for (int32 IndexA = 0; IndexA < Num; ++IndexA)
	{
		for (int32 IndexB = IndexA + 1; IndexB < Num; ++IndexB)
		{
			if (Roles[IndexA] == Roles[IndexB])
			{
				return false;
			}
		}
	}

	for (int32 IndexA = 0; IndexA < Num; ++IndexA)
	{
		if (HistoryCollectors[IndexA] == nullptr)
		{
			return false;
		}

		for (int32 IndexB = IndexA + 1; IndexB < Num; ++IndexB)
		{
			if (HistoryCollectors[IndexA] == HistoryCollectors[IndexB])
			{
				return false;
			}
		}
	}

	return true;
}

void FInteractionSearchContext::TestHistoryCollectorsThreadingAccess() const
{
	for (int32 Index = 0; Index < AnimContexts.Num(); ++Index)
	{
		const UAnimInstance* AnimInstance = Cast<UAnimInstance>(AnimContexts[Index].Get());
		const FAnimNode_PoseSearchHistoryCollector_Base* HistoryCollector = HistoryCollectors[Index];
		
		if (AnimInstance && HistoryCollector)
		{
			const USkeleton* Skeleton = AnimInstance->GetRequiredBonesOnAnyThread().GetSkeletonAsset();
			check(Skeleton);

			FTransform ActorRootBoneTransform;
			HistoryCollector->GetPoseHistory().GetTransformAtTime(0.f, ActorRootBoneTransform, Skeleton, RootBoneIndexType, ComponentSpaceIndexType);
		}
	}
}
#endif // DO_CHECK

// FInteractionSearchResult
///////////////////////////////////////////////////////////
bool FInteractionSearchResult::operator==(const FInteractionSearchResult& Other) const
{
	// not checking SearchIndex, nor ActorRootTransforms, nor ActorRootBoneTransforms for equality
	return static_cast<const FSearchResult&>(*this) == static_cast<const FSearchResult&>(Other);
}

// FIslandPreTickFunction
///////////////////////////////////////////////////////////
void FInteractionIsland::FPreTickFunction::ExecuteTick(float DeltaTime, enum ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent)
{
	// Called before any skeletal mesh component tick, when there aren't animation jobs flying. No need to FScopeLock Lock(&Mutex);
	// generating trajectories before running any of the skeletal mesh component ticks
	for (const FInteractionSearchContext& SearchContext : Island->SearchContexts)
	{
		for (int32 Index = 0; Index < SearchContext.AnimContexts.Num(); ++Index)
		{
			if (const UObject* AnimContext = SearchContext.AnimContexts[Index].Get())
			{
				if (const UAnimInstance* AnimInstance = Cast<UAnimInstance>(AnimContext))
				{
					// since FInteractionIsland has a tick dependency with the USkeletalMeshComponent it's safe modify the FAnimNode_PoseSearchHistoryCollector_Base
					FAnimNode_PoseSearchHistoryCollector_Base* HistoryCollector = const_cast<FAnimNode_PoseSearchHistoryCollector_Base*>(SearchContext.HistoryCollectors[Index]);
					check(HistoryCollector);
					HistoryCollector->GenerateTrajectory(AnimInstance);
				}
				else
				{
					unimplemented();
				}
			}
		}
	}
}

// FPostTickFunction
///////////////////////////////////////////////////////////
void FInteractionIsland::FPostTickFunction::ExecuteTick(float DeltaTime, enum ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent)
{
	// do nothing
}

// FInteractionIsland
///////////////////////////////////////////////////////////
FInteractionIsland::FInteractionIsland(ULevel* Level)
{
	PreTickFunction.bCanEverTick = true;
	PreTickFunction.bStartWithTickEnabled = true;
	PreTickFunction.TickGroup = ETickingGroup::TG_PrePhysics;
	PreTickFunction.Island = this;
	PreTickFunction.SetTickFunctionEnable(true);
	PreTickFunction.RegisterTickFunction(Level);

	PostTickFunction.bCanEverTick = true;
	PostTickFunction.bStartWithTickEnabled = true;
	PostTickFunction.TickGroup = ETickingGroup::TG_PrePhysics;
	PostTickFunction.SetTickFunctionEnable(true);
	PostTickFunction.RegisterTickFunction(Level);
}

FInteractionIsland::~FInteractionIsland()
{
	PreTickFunction.UnRegisterTickFunction();
	PostTickFunction.UnRegisterTickFunction();

	Uninject();
}

void FInteractionIsland::DebugDraw(const FColor& Color) const
{
	// called only by UPoseSearchInteractionSubsystem::Tick so no need to lock SearchResultsMutex to protect the read of SearchContexts
#if ENABLE_DRAW_DEBUG && ENABLE_ANIM_DEBUG
	check(IsInGameThread());

	if (GVarPoseSearchInteractionShowIslands)
	{
		for (const FInteractionSearchContext& SearchContext : SearchContexts)
		{
			for (int32 Index = 0; Index < SearchContext.AnimContexts.Num(); ++Index)
			{
				if (const UObject* AnimContext = SearchContext.AnimContexts[Index].Get())
				{
					if (const UAnimInstance* AnimInstance = Cast<UAnimInstance>(AnimContext))
					{
						const FVector Position = AnimInstance->GetSkelMeshComponent()->GetComponentLocation();
						const float BroadPhaseRadius = SearchContext.BroadPhaseRadiuses[Index];
						DrawDebugCircle(AnimInstance->GetWorld(), Position, BroadPhaseRadius, 40, Color, false, 0.f, SDPG_Foreground, 0.f, FVector::XAxisVector, FVector::YAxisVector, false);
					}
					else
					{
						unimplemented();
					}
				}
			}
		}
	}
#endif // ENABLE_DRAW_DEBUG && ENABLE_ANIM_DEBUG
}

UActorComponent* FInteractionIsland::FindPreTickComponent(const AActor* Actor)
{
	if (UActorComponent* CharacterMovementComponent = Actor->GetComponentByClass<UCharacterMovementComponent>())
	{
		return CharacterMovementComponent;
	}
	
	FName Tag = "MotionMatchingInteractionPre";
	if (UActorComponent* PreTickComponent = Actor->FindComponentByTag<UActorComponent>(Tag))
	{
		return PreTickComponent;
	}

	UE_LOG(LogPoseSearch, Error, TEXT("FInteractionIsland::FindPreTickComponent requires AActor %s to have a UCharacterMovementComponent, or a component tagged as 'MotionMatchingInteractionPre' to work!"), *Actor->GetName());
	return nullptr;
}

UActorComponent* FInteractionIsland::FindPostTickComponent(const AActor* Actor)
{
	if (UActorComponent* SkeletalMeshComponent = Actor->GetComponentByClass<USkeletalMeshComponent>())
	{
		return SkeletalMeshComponent;
	}

	FName Tag = "MotionMatchingInteractionPost";
	if (UActorComponent* PostTickComponent = Actor->FindComponentByTag<UActorComponent>(Tag))
	{
		return PostTickComponent;

	}

	UE_LOG(LogPoseSearch, Error, TEXT("FInteractionIsland::FindPostTickComponent requires AActor %s to have a USkeletalMeshComponent, or a component tagged as 'MotionMatchingInteractionPost' to work!"), *Actor->GetName());
	return nullptr;
}

void FInteractionIsland::InjectToActor(const UObject* AnimContext)
{
	check(IsInGameThread());

	// Called by UPoseSearchInteractionSubsystem::Tick when there aren't animation jobs flying. No need to FScopeLock Lock(&Mutex);
	if (AnimContext)
	{
		if (const UAnimInstance* AnimInstance = Cast<UAnimInstance>(AnimContext))
		{
			AActor* Actor = AnimInstance->GetOwningActor();

			if (UActorComponent* PreTickComponent = FindPreTickComponent(Actor))
			{
				if (UActorComponent* PostTickComponent = FindPostTickComponent(Actor))
				{
					const bool bIsFirstInjectedActor = IsUninjected();

					//	tick order: 
					//		PreTickComponents (UCharacterMovementComponent, or UCharacterMoverComponent) ->
					//			Island.PreTickFunction ->
					//				first injected actor PostTickComponent (USkeletalMeshComponent, or WIP UAnimNextComponent) ->
					//					Island.PostTickFunction ->
					//						other PostTickComponent(s)
					PreTickComponents.AddUnique(PreTickComponent);
					PostTickComponents.AddUnique(PostTickComponent);

					// making sure that if we add a unique PreTickComponent, we add as well a unique PostTickComponent
					// (so we can remove them later on in a consistent fashion)
					check(PreTickComponents.Num() == PostTickComponents.Num());

					PreTickFunction.AddPrerequisite(Actor, PreTickComponent->PrimaryComponentTick);
					PostTickComponent->PrimaryComponentTick.AddPrerequisite(Actor, PreTickFunction);

					if (bIsFirstInjectedActor)
					{
						PostTickFunction.AddPrerequisite(Actor, PostTickComponent->PrimaryComponentTick);
					}
					else
					{
						PostTickComponent->PrimaryComponentTick.AddPrerequisite(Actor, PostTickFunction);
					}
				}
			}
		}
		else
		{
			unimplemented();
		}
	}
}

void FInteractionIsland::AddSearchContext(const FInteractionSearchContext& SearchContext)
{
#if DO_CHECK
	check(SearchContext.CheckForConsistency());
	check(IsInGameThread());

	for (const FInteractionSearchContext& ContainedSearchContext : SearchContexts)
	{
		check(!ContainedSearchContext.IsEquivalent(SearchContext));
	}
#endif // DO_CHECK
	SearchContexts.Add(SearchContext);
}

void FInteractionIsland::Uninject()
{
	// Called by UPoseSearchInteractionSubsystem::Tick when there aren't animation jobs flying. No need to FScopeLock Lock(&Mutex);
	check(IsInGameThread());

	check(PreTickComponents.Num() == PostTickComponents.Num());

	for (int32 ActorIndex = 0; ActorIndex < PreTickComponents.Num(); ++ActorIndex)
	{
		UActorComponent* PreTickComponent = PreTickComponents[ActorIndex].Get();
		UActorComponent* PostTickComponent = PostTickComponents[ActorIndex].Get();

		if (PreTickComponent)
		{
			check(PostTickComponent);

			AActor* Actor = PreTickComponent->GetOwner();
			check(Actor);

			PreTickFunction.RemovePrerequisite(Actor, PreTickComponent->PrimaryComponentTick);
			PostTickComponent->PrimaryComponentTick.RemovePrerequisite(Actor, PreTickFunction);

			const bool bIsFirstInjectedActor = ActorIndex == 0;
			if (bIsFirstInjectedActor)
			{
				PostTickFunction.RemovePrerequisite(Actor, PostTickComponent->PrimaryComponentTick);
			}
			else
			{
				PostTickComponent->PrimaryComponentTick.RemovePrerequisite(Actor, PostTickFunction);
			}
		}
		else
		{
			check(!PostTickComponent);
		}
	}

	PreTickComponents.Reset();
	PostTickComponents.Reset();

	SearchContexts.Reset();
	SearchResults.Reset();
	bSearchPerfomed = false;
}

bool FInteractionIsland::IsUninjected() const
{
	return PostTickComponents.IsEmpty();
}

const AActor* FInteractionIsland::GetMainActor() const
{
	if (!IsUninjected())
	{
		if (const UActorComponent* ActorComponent = PostTickComponents[0].Get())
		{
			return ActorComponent->GetOwner();
		}
	}
	return nullptr;
}

bool FInteractionIsland::CanPerformSearch(const UObject* AnimContext) const
{
	check(AnimContext);

	const UAnimInstance* AnimInstance = Cast<UAnimInstance>(AnimContext);
	if (!AnimInstance)
	{
		// @todo: implement AnimNext support (AnimContext is not an UAnimInstance)
		unimplemented();
		return false;
	}

	const AActor* MainActor = GetMainActor();
	if (!MainActor)
	{
		UE_LOG(LogPoseSearch, Error, TEXT("FInteractionIsland::CanPerformSearch invalid MainActor during the search!"));
		return false;
	}

	const AActor* Actor = AnimInstance->GetOwningActor();
	check(Actor);

	if (Actor != MainActor)
	{
		UE_LOG(LogPoseSearch, Error, TEXT("FInteractionIsland::CanPerformSearch search NOT performed by the MainActor!"));
		return false;
	}
	
	return true;
}

bool FInteractionIsland::DoSearch_AnyThread(UObject* AnimContext, const FPoseSearchContinuingProperties& ContinuingProperties, FPoseSearchInteractionBlueprintResult& Result)
{
	check(AnimContext);

	bool bDoPerfomSearch = false;
	{
		// thread safety note!
		// goal:	avoiding deadlock between SearchResultsMutex lock and waiting for UAnimInstance::HandleExistingParallelEvaluationTask.
		// why:		UPoseSearchLibrary::MotionMatch could call via AnimContext GetProxyOnAnyThread<FAnimInstanceProxy>() that, if on GameThread, 
		//			could call UAnimInstance::HandleExistingParallelEvaluationTask 
		// fix:		avoid UPoseSearchLibrary::MotionMatch calls wrapped by any lock, at the cost of eventually (by design should be NEVER) performing the searches twice
		//			By design we should inject ticks dependencies (added by FInteractionIsland::InjectToActor via AddTickPrerequisiteComponent), so concurrently 
		//			fly of FInteractionIsland within the same island that requires searches is forbidden
		FScopeLock Lock(&SearchResultsMutex);
		bDoPerfomSearch = !bSearchPerfomed;

		if (bDoPerfomSearch)
		{
			if (!CanPerformSearch(AnimContext))
			{
				// search failed, because AnimContext is not the context from the main actor. continuing the search would lead to threading issues,
				// since the threading model expect the main actor to perform the search! (this happens when recompiling animation blue prints..)
				bSearchPerfomed = true;
				InitSearchResults(SearchResults, TConstArrayView<FSearchResult>(), TConstArrayView<FInteractionSearchContext>());

				Result = FPoseSearchInteractionBlueprintResult();
				return false;
			}
		}
		else
		{
			return GetResult_AnyThread(AnimContext, Result);
		}
	}

	if (bDoPerfomSearch)
	{
		FMemMark Mark(FMemStack::Get());

		TArray<const UObject*, TInlineAllocator<PreallocatedRolesNum, TMemStackAllocator<>>> AnimContexts;
		TArray<const IPoseHistory*, TInlineAllocator<PreallocatedRolesNum, TMemStackAllocator<>>> PoseHistories;
		TArray<FSearchResult, TMemStackAllocator<>> PoseSearchResults;

		// SearchContexts are modified only by UPoseSearchInteractionSubsystem::Tick and constant otherwise, so it's safe to access them in a threaded enviroment without locks
		PoseSearchResults.SetNum(SearchContexts.Num());

		for (int32 SearchIndex = 0; SearchIndex < SearchContexts.Num(); ++SearchIndex)
		{
			const FInteractionSearchContext& SearchContext = SearchContexts[SearchIndex];
			const UPoseSearchDatabase* Database = SearchContext.Database.Get();
			if (!Database)
			{
				UE_LOG(LogPoseSearch, Error, TEXT("FInteractionIsland::DoSearch_AnyThread invalid context database"));
				return false;
			}

			if (!Database->Schema)
			{
				UE_LOG(LogPoseSearch, Error, TEXT("FInteractionIsland::DoSearch_AnyThread invalid schema for context database %s"), *Database->GetName());
				return false;
			}

			AnimContexts.Reset();
			for (const TWeakObjectPtr<const UObject>& AnimContextPtr : SearchContext.AnimContexts)
			{
				const UObject* SearchContextAnimContext = AnimContextPtr.Get();
				if (!SearchContextAnimContext)
				{
					UE_LOG(LogPoseSearch, Error, TEXT("FInteractionIsland::DoSearch_AnyThread null anim context"));
					return false;
				}

				AnimContexts.Add(SearchContextAnimContext);
			}

			PoseHistories.Reset();
			for (const FAnimNode_PoseSearchHistoryCollector_Base* HistoryCollector : SearchContext.HistoryCollectors)
			{
				PoseHistories.Add(&HistoryCollector->GetPoseHistory());
			}

			const UObject* AssetsToSearch[] = { Database };
			FPoseSearchFutureProperties PoseSearchFutureProperties;

			FPoseSearchContinuingProperties ContinuingPropertiesToUse = SearchContext.ContinuingProperties;

			// @todo: implemennt this carefully, since it'll cause thread safety concerns depending on which actors is calling the query first 
			// and if their animations get integrated by different play rates
			
			//if (ContinuingProperties.PlayingAsset)
			//{
			//	if (const UMultiAnimAsset* MultiAnimAsset = Cast<UMultiAnimAsset>(ContinuingProperties.PlayingAsset))
			//	{
			//		// @todo: if they are compatible... etcetc MultiAnimAsset->GetNumRoles
			//		ContinuingPropertiesToUse = ContinuingProperties;
			//	}
			//	else if (const UMultiAnimAsset* SearchContextMultiAnimAsset = Cast<UMultiAnimAsset>(SearchContext.ContinuingProperties.PlayingAsset))
			//	{
			//		for (int32 RoleIndex = 0; RoleIndex < SearchContextMultiAnimAsset->GetNumRoles(); ++RoleIndex)
			//		{
			//			if (SearchContextMultiAnimAsset->GetAnimationAsset(SearchContextMultiAnimAsset->GetRole(RoleIndex)) == ContinuingProperties.PlayingAsset)
			//			{
			//				ContinuingPropertiesToUse.PlayingAssetAccumulatedTime = ContinuingProperties.PlayingAssetAccumulatedTime;
			//				break;
			//			}
			//		}
			//	}
			//	else if (!SearchContext.ContinuingProperties.PlayingAsset)
			//	{
			//		// @todo: should we scan all the database iterating over the UMultiAnimAsset to look for ContinuingProperties.PlayingAsset?
			//	}
			//	else
			//	{
			//	}
			//}

			// @todo: we could perform multiple UPoseSearchLibrary::MotionMatch in parallel!
			const FSearchResult PoseSearchResult = UPoseSearchLibrary::MotionMatch(AnimContexts, SearchContext.Roles,
				PoseHistories, AssetsToSearch, ContinuingPropertiesToUse, PoseSearchFutureProperties);

			if (PoseSearchResult.PoseCost < SearchContext.MaxCost)
			{
				PoseSearchResults[SearchIndex] = PoseSearchResult;
			}
		}
		
		// locking to update SearchResults and bSearchPerfomed
		FScopeLock Lock(&SearchResultsMutex);

		if (!bSearchPerfomed)
		{
			InitSearchResults(SearchResults, PoseSearchResults, SearchContexts);

			bSearchPerfomed = true;
		}
		else
		{
			UE_LOG(LogPoseSearch, Warning, TEXT("FInteractionIsland::DoSearch_AnyThread performance warning: performed duplicated search :("));
				
#if DO_CHECK
			TArray<FInteractionSearchResult> CompareSearchResults;
			InitSearchResults(CompareSearchResults, PoseSearchResults, SearchContexts);

			if (CompareSearchResults != SearchResults)
			{
				UE_LOG(LogPoseSearch, Error, TEXT("FInteractionIsland::DoSearch_AnyThread duplicated search differs from original one. Searches are NOT deterministic!"));
			}
#endif // DO_CHECK
		}
	
		// calling this funtion within this scope since we already locked SearchResultsMutex
		return GetResult_AnyThread(AnimContext, Result);
	}

	checkNoEntry();
	Result = FPoseSearchInteractionBlueprintResult();
	return false;
}

bool FInteractionIsland::GetResult_AnyThread(UObject* AnimContext, FPoseSearchInteractionBlueprintResult& Result)
{
	check(AnimContext);

	// locking to read SearchResults
	FScopeLock Lock(&SearchResultsMutex);

	// looking for AnimContext in SearchResults to fill up Result
	for (const FInteractionSearchResult& SearchResult : SearchResults)
	{
		const FInteractionSearchContext& SearchContext = SearchContexts[SearchResult.SearchIndex];
		for (int32 AnimContextIndex = 0; AnimContextIndex < SearchContext.AnimContexts.Num(); ++AnimContextIndex)
		{
			if (SearchContext.AnimContexts[AnimContextIndex].Get() == AnimContext)
			{
				const UPoseSearchDatabase* Database = SearchResult.Database.Get();
				check(Database);

				const FSearchIndexAsset* SearchIndexAsset = SearchResult.GetSearchIndexAsset();
				check(SearchIndexAsset);

				const FPoseSearchDatabaseAnimationAssetBase* DatabaseAnimationAssetBase = Database->GetDatabaseAnimationAsset<FPoseSearchDatabaseAnimationAssetBase>(*SearchIndexAsset);
				check(DatabaseAnimationAssetBase);

				const FRole Role = SearchContext.Roles[AnimContextIndex];

				Result.SelectedAnimation = DatabaseAnimationAssetBase->GetAnimationAsset();
				Result.SelectedTime = SearchResult.AssetTime;
				Result.bIsContinuingPoseSearch = SearchResult.bIsContinuingPoseSearch;
				Result.bLoop = SearchIndexAsset->IsLooping();
				Result.bIsMirrored = SearchIndexAsset->IsMirrored();
				Result.BlendParameters = SearchIndexAsset->GetBlendParameters();
				Result.SelectedDatabase = Database;
				Result.SearchCost = SearchResult.PoseCost;
				Result.Role = Role;

				//Result.bIsFromContinuingPlaying = SearchResult.bIsContinuingPoseSearch;

				// figuring out the WantedPlayRate
				Result.WantedPlayRate = 1.f;
				//if (Future.Animation && Future.IntervalTime > 0.f)
				//{
				//	if (const UPoseSearchFeatureChannel_PermutationTime* PermutationTimeChannel = Database->Schema->FindFirstChannelOfType<UPoseSearchFeatureChannel_PermutationTime>())
				//	{
				//		const FSearchIndex& SearchIndex = Database->GetSearchIndex();
				//		if (!SearchIndex.IsValuesEmpty())
				//		{
				//			TConstArrayView<float> ResultData = Database->GetSearchIndex().GetPoseValues(SearchResult.PoseIdx);
				//			const float ActualIntervalTime = PermutationTimeChannel->GetPermutationTime(ResultData);
				//			ProviderResult.WantedPlayRate = ActualIntervalTime / Future.IntervalTime;
				//		}
				//	}
				//}

				if (const UMultiAnimAsset* MultiAnimAsset = Cast<UMultiAnimAsset>(Result.SelectedAnimation))
				{
					const int32 NumRoles = MultiAnimAsset->GetNumRoles();
					Result.ActorRootTransforms.SetNum(NumRoles);
					Result.ActorRootBoneTransforms.SetNum(NumRoles);

					const FRoleToIndex InteractionSearchContextRoleToIndex = MakeRoleToIndex(SearchContext.Roles);

					for (int32 MultiAnimAssetRoleIndex = 0; MultiAnimAssetRoleIndex < NumRoles; ++MultiAnimAssetRoleIndex)
					{
						if (const int32* InteractionSearchContextRoleIndex = InteractionSearchContextRoleToIndex.Find(MultiAnimAsset->GetRole(MultiAnimAssetRoleIndex)))
						{
							Result.ActorRootTransforms[MultiAnimAssetRoleIndex] = SearchResult.ActorRootTransforms[*InteractionSearchContextRoleIndex];
							Result.ActorRootBoneTransforms[MultiAnimAssetRoleIndex] = SearchResult.ActorRootBoneTransforms[*InteractionSearchContextRoleIndex];
						}
					}
				}

				// we found our AnimContext: we can stop searching
				return true;
			}
		}
	}

	Result = FPoseSearchInteractionBlueprintResult();
	return false;
}

const FInteractionSearchResult* FInteractionIsland::FindSearchResult(const FInteractionSearchContext& SearchContext) const
{
	// called only by UPoseSearchInteractionSubsystem::Tick via UPoseSearchInteractionSubsystem::PopulateContinuingProperties so no need to lock SearchResultsMutex to protect the read of SearchResults
	check(IsInGameThread());

	// searching for InSearchContext in all the SearchContexts referenced by valid active SearchResults
	for (const FInteractionSearchResult& SearchResult : SearchResults)
	{
		const FInteractionSearchContext& LocalSearchContext = SearchContexts[SearchResult.SearchIndex];
		if (LocalSearchContext.Database == SearchContext.Database &&
			LocalSearchContext.AnimContexts == SearchContext.AnimContexts &&
			LocalSearchContext.Roles == SearchContext.Roles)
		{
			return &SearchResult;
		}
	}
	return nullptr;
}

} // namespace UE::PoseSearch
