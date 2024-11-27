// Copyright Epic Games, Inc. All Rights Reserved.

#include "PoseSearch/PoseSearchInteractionSubsystem.h"
#include "PoseSearch/PoseSearchInteractionIsland.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "PoseSearch/PoseSearchRole.h"
#include "PoseSearch/PoseSearchSchema.h"
#include "VisualLogger/VisualLogger.h"

namespace UE::PoseSearch
{
#if ENABLE_DRAW_DEBUG && ENABLE_ANIM_DEBUG
static bool GVarPoseSearchInteractionShowIslands = false;
static FAutoConsoleVariableRef CVarPoseSearchInteractionShowIslands(TEXT("a.PoseSearchInteraction.ShowIslands"), GVarPoseSearchInteractionShowIslands, TEXT("Show Pose Search Interaction Islands"));
#endif // ENABLE_DRAW_DEBUG && ENABLE_ANIM_DEBUG

static FVector GetContextLocation(const UObject* AnimContext)
{
	if (const UAnimInstance* AnimInstance = Cast<UAnimInstance>(AnimContext))
	{
		return AnimInstance->GetSkelMeshComponent()->GetComponentLocation();
	}

	unimplemented();
	return FVector::ZeroVector;
}

FString FInteractionAvailabilityEx::GetPoseHistoryName() const
{
	if (HistoryCollector)
	{
		return "HistoryProvider";
	}
	return PoseHistoryName.ToString();
}
	
const FAnimNode_PoseSearchHistoryCollector_Base* FInteractionAvailabilityEx::GetHistoryCollector(const UObject* AnimContext) const
{
	if (HistoryCollector)
	{
		return HistoryCollector;
	}
		
	if (const UAnimInstance* AnimInstance = Cast<UAnimInstance>(AnimContext))
	{
		return UPoseSearchLibrary::FindPoseHistoryNode(PoseHistoryName, AnimInstance);
	}

	unimplemented();
	return nullptr;
}

struct FInteractionSearchContextGroup
{
	bool Contains(const FInteractionSearchContext& SearchContext) const
	{
		for (const TWeakObjectPtr<const UObject>& AnimContext : SearchContext.AnimContexts)
		{
			if (AnimContexts.Find(AnimContext.Get()))
			{
				return true;
			}
		}
		return false;
	}

	void Add(const FInteractionSearchContext& SearchContext, int32 SearchContextIndex)
	{
		for (const TWeakObjectPtr<const UObject>& AnimContext : SearchContext.AnimContexts)
		{
			if (AnimContext.Get())
			{
				AnimContexts.Add(AnimContext.Get());
			}
		}

		SearchContextsIndices.Add(SearchContextIndex);
	}

	void Merge(const FInteractionSearchContextGroup& SearchContextGroup)
	{
		for (const UObject* AnimContext : SearchContextGroup.AnimContexts)
		{
			check(AnimContext);
			AnimContexts.Add(AnimContext);
		}

		for (int32 SearchContextsIndex : SearchContextGroup.SearchContextsIndices)
		{
			SearchContextsIndices.Add(SearchContextsIndex);
		}
	}

	TSet<const UObject*, DefaultKeyFuncs<const UObject*>, TInlineSetAllocator<16, TMemStackSetAllocator<>>> AnimContexts;
	TArray<int32, TInlineAllocator<16, TMemStackAllocator<>>> SearchContextsIndices;
};

typedef TArray<FInteractionSearchContextGroup, TInlineAllocator<PreallocatedSearchesNum, TMemStackAllocator<>>> FInteractionSearchContextGroups;

struct FRoledAnimContext
{
	FRoledAnimContext(const UObject* InAnimContext, const FRole InRole, const FAnimNode_PoseSearchHistoryCollector_Base* HistoryCollector)
		: AnimContext(InAnimContext)
		, Role(InRole)
		, HistoryCollector(HistoryCollector)
	{
		check(AnimContext && HistoryCollector);
	}

	bool operator==(const FRoledAnimContext& Other) const = default;

	const UObject* AnimContext = nullptr;
	FRole Role = DefaultRole;
	const FAnimNode_PoseSearchHistoryCollector_Base* HistoryCollector = nullptr;
};

typedef TArray<FRoledAnimContext, TInlineAllocator<PreallocatedRolesNum, TMemStackAllocator<>>> FRoledAnimContexts;
typedef	TArray<const UObject*, TInlineAllocator<256, TMemStackAllocator<>>> FSortedAnimContexts;

static void GenerateSortedAnimContexts(const FAvailabilityRequestsMap& AvailabilityRequestsMap, const UWorld* SubsystemWorld, FSortedAnimContexts& SortedAnimContexts)
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_UPoseSearchInteractionSubsystem_GenerateSortedAnimContexts);

	check(SubsystemWorld);

	SortedAnimContexts.Reset(AvailabilityRequestsMap.Num());

	for (FAvailabilityRequestsMap::TConstIterator Iter = AvailabilityRequestsMap.CreateConstIterator(); Iter; ++Iter)
	{
		// making sure the weak pointer is still valid
		const UObject* AnimContext = Iter->Key.Get();
		if (!AnimContext)
		{
			UE_LOG(LogPoseSearch, Log, TEXT("ProcessAvailabilityRequestsMap null anim context. The associated character got removed from the world"));
		}
		else if (!AnimContext->GetWorld())
		{
			UE_LOG(LogPoseSearch, Error, TEXT("ProcessAvailabilityRequestsMap AnimContext %s is not in a world!"), *AnimContext->GetName());
		}
		else if (SubsystemWorld != AnimContext->GetWorld())
		{
			UE_LOG(LogPoseSearch, Error, TEXT("ProcessAvailabilityRequestsMap AnimContext %s is from World %s, and supposed to be in World @s!"), *AnimContext->GetName(), *AnimContext->GetWorld()->GetName(), *SubsystemWorld->GetName());
		}
		else
		{
			SortedAnimContexts.Add(AnimContext);
		}
	}
	SortedAnimContexts.Sort([](const UObject& AnimContextA, const UObject& AnimContextB)
		{
			// @todo: do we need to sort this reliably for networking?
			return &AnimContextA < &AnimContextB;
		});
}

struct FAnimContextInfo
{
	FVector Location;
	float MaxBroadPhaseRadiusSquared;
	TArray<int32, TInlineAllocator<8, TMemStackAllocator<>>> LinkedAnimContextIndex;
};

typedef TArray<FAnimContextInfo, TMemStackAllocator<>> FAnimContextInfos;

static void GenerateAnimContextInfos(const FAvailabilityRequestsMap& AvailabilityRequestsMap, const FSortedAnimContexts& SortedAnimContexts, FAnimContextInfos& AnimContextInfos)
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_UPoseSearchInteractionSubsystem_GenerateAnimContextInfos);

	const int32 NumSortedAnimContexts = SortedAnimContexts.Num();
	AnimContextInfos.SetNum(NumSortedAnimContexts);
	for (int32 AnimContextIndex = 0; AnimContextIndex < NumSortedAnimContexts; ++AnimContextIndex)
	{
		const UObject* AnimContext = SortedAnimContexts[AnimContextIndex];
		check(AnimContext);

		float MaxBroadPhaseRadius = 0.f;
		for (const FInteractionAvailabilityEx& AvailabilityRequest : AvailabilityRequestsMap[AnimContext])
		{
			MaxBroadPhaseRadius = FMath::Max(MaxBroadPhaseRadius, AvailabilityRequest.BroadPhaseRadius);
		}

		AnimContextInfos[AnimContextIndex].MaxBroadPhaseRadiusSquared = MaxBroadPhaseRadius * MaxBroadPhaseRadius;
		AnimContextInfos[AnimContextIndex].Location = GetContextLocation(AnimContext);
	}

	// solving the broad phase using the AnimContextInfos
	for (int32 AnimContextIndexA = 0; AnimContextIndexA < NumSortedAnimContexts; ++AnimContextIndexA)
	{
		for (int32 AnimContextIndexB = AnimContextIndexA + 1; AnimContextIndexB < NumSortedAnimContexts; ++AnimContextIndexB)
		{
			const FVector DeltaLocation = AnimContextInfos[AnimContextIndexA].Location - AnimContextInfos[AnimContextIndexB].Location;
			const float MaxBroadPhaseRadiusSquared = FMath::Max(AnimContextInfos[AnimContextIndexA].MaxBroadPhaseRadiusSquared, AnimContextInfos[AnimContextIndexB].MaxBroadPhaseRadiusSquared);
			if (DeltaLocation.SquaredLength() <= MaxBroadPhaseRadiusSquared)
			{
				// AnimContext can potentially interact with AnimContextB: linking AnimContext to AnimContextB and vice versa
				AnimContextInfos[AnimContextIndexA].LinkedAnimContextIndex.Add(AnimContextIndexB);
				AnimContextInfos[AnimContextIndexB].LinkedAnimContextIndex.Add(AnimContextIndexA);
			}
		}
	}
}

struct FAnimContextInfoVisitor
{
	FAnimContextInfoVisitor(
		const FSortedAnimContexts& InSortedAnimContexts,
		const FAnimContextInfos& InAnimContextInfos,
		TFunctionRef<void(const UObject*)> OnNewAnimContextFound,
		TFunctionRef<void()> OnDoneGroupingAnimContexts)
		: SortedAnimContexts(InSortedAnimContexts)
		, AnimContextInfos(InAnimContextInfos)
	{
		const int32 NumSortedAnimContexts = AnimContextInfos.Num();
		for (int32 AnimContextIndex = 0; AnimContextIndex < NumSortedAnimContexts; ++AnimContextIndex)
		{
			if (!AnimContextInfos[AnimContextIndex].LinkedAnimContextIndex.IsEmpty() && !VisitedIndexes.Find(AnimContextIndex))
			{
				// starting the evaluation of a new set of grouped AnimContext(s)

				// processing the AvailabilityRequestsMap of the current AnimContextArray to fill up a map of Databases pointing to an array of all the AnimContexts with related roles
				VisitRecursively(AnimContextIndex, OnNewAnimContextFound);

				OnDoneGroupingAnimContexts();
			}
		}
	}

private:
	void VisitRecursively(int32 AnimContextIndex, TFunctionRef<void(const UObject*)> OnNewAnimContextFound)
	{
		check(!AnimContextInfos[AnimContextIndex].LinkedAnimContextIndex.IsEmpty());

		bool bIsAlreadyInSet;
		VisitedIndexes.FindOrAdd(AnimContextIndex, &bIsAlreadyInSet);

		if (!bIsAlreadyInSet)
		{
			OnNewAnimContextFound(SortedAnimContexts[AnimContextIndex]);

			for (int32 LinkedAnimContextIndex : AnimContextInfos[AnimContextIndex].LinkedAnimContextIndex)
			{
				VisitRecursively(LinkedAnimContextIndex, OnNewAnimContextFound);
			}
		}
	}

	const FSortedAnimContexts& SortedAnimContexts;
	const FAnimContextInfos& AnimContextInfos;

	typedef TSet<int32, DefaultKeyFuncs<int32>, TInlineSetAllocator<32, TMemStackSetAllocator<>>> FVisitedIndexes;
	FVisitedIndexes VisitedIndexes;
};

template <typename DataType, typename EvaluateCombinationType>
static void GeneratePermutationsRecursive(const TConstArrayView<DataType> Data, int32 DataIndex, TArrayView<int32> Combination, int32 CombinationIndex, EvaluateCombinationType EvaluateCombination)
{
	if (CombinationIndex == Combination.Num())
	{ 
		EvaluateCombination(Data, Combination);
	}
	else if (DataIndex < Data.Num())
	{
		Combination[CombinationIndex] = DataIndex;
		GeneratePermutationsRecursive(Data, DataIndex + 1, Combination, CombinationIndex + 1, EvaluateCombination);
		GeneratePermutationsRecursive(Data, DataIndex + 1, Combination, CombinationIndex, EvaluateCombination);
	}
} 

template <typename DataType, typename EvaluateCombinationType>
static void GeneratePermutations(const TConstArrayView<DataType> Data, int32 CombinationCardinality, EvaluateCombinationType EvaluateCombination)
{
	TArray<int32, TInlineAllocator<PreallocatedRolesNum>> Combination;
	Combination.SetNum(CombinationCardinality);
	GeneratePermutationsRecursive(Data, 0, Combination, 0, EvaluateCombination);
}

typedef TArray<FInteractionSearchContext, TInlineAllocator<PreallocatedSearchesNum, TMemStackAllocator<>>> FInteractionSearchContexts;

static void GenerateSearchContexts(const FAvailabilityRequestsMap& AvailabilityRequestsMap, const FSortedAnimContexts& SortedAnimContexts, const FAnimContextInfos& AnimContextInfos, FInteractionSearchContexts& SearchContexts)
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_UPoseSearchInteractionSubsystem_GenerateSearchContexts);

	typedef TMap<const UPoseSearchDatabase*, FRoledAnimContexts, TInlineSetAllocator<PreallocatedSearchesNum, TMemStackSetAllocator<>>> FDatabaseToRoledAnimContexts;
	typedef TPair<const UPoseSearchDatabase*, FRoledAnimContexts> FDatabaseToRoledAnimContextsPair;
	FDatabaseToRoledAnimContexts DatabaseToRoledAnimContexts;

	// visiting ALL the AnimContexts from SortedAnimContexts with their cached information hold in AnimContextInfos to figure our potential interactions
	FAnimContextInfoVisitor AnimContextInfoVisitor(SortedAnimContexts, AnimContextInfos,
		// OnNewAnimContextFound: called when the FAnimContextInfoVisitor finds a new AnimContext that can be grouped in the current group of possibly interacting AnimContext(s)
		[&AvailabilityRequestsMap, &DatabaseToRoledAnimContexts](const UObject* AnimContext)
		{
			// analyzing all the AvailabilityRequest(s) associated with this AnimContext and eventually generate the associated FRoledAnimContexts,
			// inserted in a per database sorted data structure (DatabaseToRoledAnimContexts)
			for (const FInteractionAvailabilityEx& AvailabilityRequest : AvailabilityRequestsMap[AnimContext])
			{
				if (!AvailabilityRequest.Database)
				{
					UE_LOG(LogPoseSearch, Log, TEXT("ProcessAvailabilityRequestsMap null AvailabilityRequest.Database"));
					continue;
				}

				if (!AvailabilityRequest.Database->Schema)
				{
					UE_LOG(LogPoseSearch, Error, TEXT("ProcessAvailabilityRequestsMap null Schema for Database %s"), *AvailabilityRequest.Database->GetName());
					continue;
				}

				const FAnimNode_PoseSearchHistoryCollector_Base* HistoryCollector = AvailabilityRequest.GetHistoryCollector(AnimContext);
				if (!HistoryCollector)
				{
					UE_LOG(LogPoseSearch, Error, TEXT("ProcessAvailabilityRequestsMap couldn't find PoseHistory %s for AnimContext %s"), *AvailabilityRequest.GetPoseHistoryName(), *AnimContext->GetName());
					continue;
				}

				FRoledAnimContexts& RoledAnimContexts = DatabaseToRoledAnimContexts.FindOrAdd(AvailabilityRequest.Database);
				if (AvailabilityRequest.RolesFilter.IsEmpty())
				{
					// adding ALL the possible roles from the database:
					for (const FPoseSearchRoledSkeleton& RoledSkeleton : AvailabilityRequest.Database->Schema->GetRoledSkeletons())
					{
						RoledAnimContexts.AddUnique(FRoledAnimContext(AnimContext, RoledSkeleton.Role, HistoryCollector));
					}
				}
				else
				{
					for (const FRole& Role : AvailabilityRequest.RolesFilter)
					{
						if (AvailabilityRequest.Database->Schema->GetRoledSkeleton(Role))
						{
							RoledAnimContexts.AddUnique(FRoledAnimContext(AnimContext, Role, HistoryCollector));
						}
						else
						{
							UE_LOG(LogPoseSearch, Warning, TEXT("ProcessAvailabilityRequestsMap unsupported Role %s for Database %s"), *Role.ToString(), *AvailabilityRequest.Database->GetName());
						}
					}
				}
			}
		},
		// OnDoneGroupingAnimContexts: called when the FAnimContextInfoVisitor reaches the end of a group of possibly interacting AnimContext(s)
		[&DatabaseToRoledAnimContexts, &SearchContexts]()
		{
			// for each database now we try to create all the possible permutations of the roled anim instances
			// for example, given a database set up with assets for 2 characters interactions with roles RoleA and RoleB
			// and 2 anim instances, all of them willing to partecipate in the 2 characters interaction with both roles RoleA and RoleB:
			// CharA could be taking RoleA and RoleB,
			// CharB could be taking RoleA and RoleB,
			// we generate all the permutations from the array of options:
			// CharA/RoleA, CharA/RoleB, CharB/RoleA, CharB/RoleB
			//
			// and we prune the invalid tuples:
			//
			// CharA/RoleA - CharA/RoleB -> invalid because of same CharA
			// CharA/RoleA - CharB/RoleA -> invalid because of same RoleA
			// CharA/RoleA - CharB/RoleB -> VALID!
			//
			// CharA/RoleB - CharB/RoleA -> VALID!
			// CharA/RoleB - CharB/RoleB -> invalid because of same RoleB
			//
			// CharB/RoleA - CharB/RoleB -> invalid because of same CharB

			for (const FDatabaseToRoledAnimContextsPair& DatabaseToRoledAnimContextsPair : DatabaseToRoledAnimContexts)
			{
				const UPoseSearchDatabase* Database = DatabaseToRoledAnimContextsPair.Key;
				const TArray<FPoseSearchRoledSkeleton>& RoledSkeletons = Database->Schema->GetRoledSkeletons();
				const int32 CombinationCardinality = RoledSkeletons.Num();
				const TConstArrayView<FRoledAnimContext> RoledAnimContextsView = MakeArrayView(DatabaseToRoledAnimContextsPair.Value.GetData(), DatabaseToRoledAnimContextsPair.Value.Num());

				GeneratePermutations(RoledAnimContextsView, CombinationCardinality,
					[Database, &RoledSkeletons, &SearchContexts](const TConstArrayView<FRoledAnimContext> RoledAnimContexts, const TConstArrayView<int32> Combination)
					{
						// checking if this combination is valid for the Database:
						TSet<const UObject*, DefaultKeyFuncs<const UObject*>, TInlineSetAllocator<PreallocatedRolesNum, TMemStackSetAllocator<>>> AnimContexts;
						TSet<FRole, DefaultKeyFuncs<FRole>, TInlineSetAllocator<PreallocatedRolesNum, TMemStackSetAllocator<>>> CoveredRoles;

						for (int32 CombinationIndex = 0; CombinationIndex < Combination.Num(); ++CombinationIndex)
						{
							const FRoledAnimContext& RoledAnimContext = RoledAnimContexts[Combination[CombinationIndex]];

							bool bIsAlreadyInSet = false;
							AnimContexts.Add(RoledAnimContext.AnimContext, &bIsAlreadyInSet);

							// is there any duplicated AnimContext?
							if (bIsAlreadyInSet)
							{
								return false;
							}

							CoveredRoles.Add(RoledAnimContext.Role);
						}

						// does it cover all the roles?
						for (const FPoseSearchRoledSkeleton& RoledSkeleton : RoledSkeletons)
						{
							if (!CoveredRoles.Find(RoledSkeleton.Role))
							{
								return false;
							}
						}

						FInteractionSearchContext& SearchContext = SearchContexts.AddDefaulted_GetRef();
						SearchContext.Database = Database;
						SearchContext.AnimContexts.Reserve(Combination.Num());
						SearchContext.HistoryCollectors.Reserve(Combination.Num());
						SearchContext.Roles.Reserve(Combination.Num());

						for (int32 CombinationIndex = 0; CombinationIndex < Combination.Num(); ++CombinationIndex)
						{
							const FRoledAnimContext& RoledAnimContext = RoledAnimContexts[Combination[CombinationIndex]];
							SearchContext.AnimContexts.Add(RoledAnimContext.AnimContext);
							SearchContext.HistoryCollectors.Add(RoledAnimContext.HistoryCollector);
							SearchContext.Roles.Add(RoledAnimContext.Role);
						}

						return true;
					});
			}

			// done using DatabaseToRoledAnimContexts. clearing up for the next group of AnimContext(s)
			DatabaseToRoledAnimContexts.Reset();
		});
}

static void GenerateInteractionSearchContextGroups(const FInteractionSearchContexts& SearchContexts, FInteractionSearchContextGroups& SearchContextGroups)
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_UPoseSearchInteractionSubsystem_GenerateInteractionSearchContextGroups);

	for (int32 SearchContextIndex = 0; SearchContextIndex < SearchContexts.Num(); ++SearchContextIndex)
	{
		const FInteractionSearchContext& SearchContext = SearchContexts[SearchContextIndex];

		int32 MainSearchContextGroupIndex = INDEX_NONE;
		for (int32 SearchContextGroupIndex = 0; SearchContextGroupIndex < SearchContextGroups.Num();)
		{
			if (SearchContextGroups[SearchContextGroupIndex].Contains(SearchContext))
			{
				if (MainSearchContextGroupIndex == INDEX_NONE)
				{
					MainSearchContextGroupIndex = SearchContextGroupIndex;
					SearchContextGroups[MainSearchContextGroupIndex].Add(SearchContext, SearchContextIndex);
					++SearchContextGroupIndex;
				}
				else
				{
					SearchContextGroups[MainSearchContextGroupIndex].Merge(SearchContextGroups[SearchContextGroupIndex]);
					SearchContextGroups.RemoveAt(SearchContextGroupIndex);
				}
			}
			else
			{
				++SearchContextGroupIndex;
			}
		}
		if (MainSearchContextGroupIndex == INDEX_NONE)
		{
			SearchContextGroups.AddDefaulted_GetRef().Add(SearchContext, SearchContextIndex);
		}
	}
}

} // namespace UE::PoseSearch

#if UE_POSE_SEARCH_ENABLE_INTERACTION_SUBSYSTEM_CRITICAL_SECTION
FCriticalSection UPoseSearchInteractionSubsystem::RetrieveSubsystemMutex;
#endif // UE_POSE_SEARCH_ENABLE_INTERACTION_SUBSYSTEM_CRITICAL_SECTION

UE::PoseSearch::FInteractionIsland& UPoseSearchInteractionSubsystem::CreateIsland()
{
	return *Islands.Add_GetRef(new UE::PoseSearch::FInteractionIsland(ToRawPtr(GetWorld()->PersistentLevel)));
}

void UPoseSearchInteractionSubsystem::DestroyIsland(int32 Index)
{
	delete Islands[Index];
	Islands.RemoveAt(Index);
}

UE::PoseSearch::FInteractionIsland& UPoseSearchInteractionSubsystem::GetAvailableIsland()
{
	using namespace UE::PoseSearch;

	for (FInteractionIsland* Island : Islands)
	{
		if (Island->IsUninjected())
		{
			return *Island;
		}
	}

	return CreateIsland();
}

void UPoseSearchInteractionSubsystem::DestroyAllIslands()
{
	for (int32 IslandIndex = Islands.Num() - 1; IslandIndex >= 0; --IslandIndex)
	{
		DestroyIsland(IslandIndex);
	}
}

void UPoseSearchInteractionSubsystem::UninjectAllIslands()
{
	using namespace UE::PoseSearch;

	check(IsInGameThread());

	for (FInteractionIsland* Island : Islands)
	{
		Island->Uninject();
	}
}

void UPoseSearchInteractionSubsystem::RegenerateAllIslands(TConstArrayView<UE::PoseSearch::FInteractionSearchContextGroup> SearchContextGroups, TConstArrayView<UE::PoseSearch::FInteractionSearchContext> SearchContexts)
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_UPoseSearchInteractionSubsystem_RegenerateAllIslands);

	using namespace UE::PoseSearch;

	UninjectAllIslands();

	for (const FInteractionSearchContextGroup& SearchContextGroup : SearchContextGroups)
	{
		FInteractionIsland& Island = GetAvailableIsland();

		for (const UObject* AnimContext : SearchContextGroup.AnimContexts)
		{
			Island.InjectToActor(AnimContext);
		}

		for (int32 SearchContextsIndex : SearchContextGroup.SearchContextsIndices)
		{
			Island.AddSearchContext(SearchContexts[SearchContextsIndex]);
		}
	}
}

#if DO_CHECK
bool UPoseSearchInteractionSubsystem::ValidateAllIslands() const
{
	using namespace UE::PoseSearch;

	TSet<TWeakObjectPtr<UActorComponent>> PreTickComponents;
	TSet<TWeakObjectPtr<UActorComponent>> PostTickComponents;

	typedef TSet<const UObject*> FIslandAnimContexts;
	TArray<FIslandAnimContexts> IslandsAnimContexts;

	const int32 NumIslands = Islands.Num();
	IslandsAnimContexts.Reserve(NumIslands);

	bool bAlreadyInSet = false;
	for (const FInteractionIsland* Island : Islands)
	{
		for (const TWeakObjectPtr<UActorComponent>& PreTickComponent : Island->GetPreTickComponents())
		{
			PreTickComponents.Add(PreTickComponent, &bAlreadyInSet);
			if (bAlreadyInSet)
			{
				return false;
			}
		}

		for (const TWeakObjectPtr<UActorComponent>& PostTickComponent : Island->GetPostTickComponents())
		{
			PostTickComponents.Add(PostTickComponent, &bAlreadyInSet);
			if (bAlreadyInSet)
			{
				return false;
			}
		}

		FIslandAnimContexts& IslandAnimContexts = IslandsAnimContexts.AddDefaulted_GetRef();
		for (const FInteractionSearchContext& SearchContext : Island->GetSearchContexts())
		{
			for (const TWeakObjectPtr<const UObject>& AnimContextPtr : SearchContext.AnimContexts)
			{
				if (const UObject* AnimContext = AnimContextPtr.Get())
				{
					IslandAnimContexts.Add(AnimContext);
				}
			}
		}
	}

	for (int32 IslandIndex = 0; IslandIndex < NumIslands; ++IslandIndex)
	{
		for (const UObject* AnimContext : IslandsAnimContexts[IslandIndex])
		{
			for (int32 OtherIslandIndex = 0; OtherIslandIndex < NumIslands; ++OtherIslandIndex)
			{
				if (IslandIndex != OtherIslandIndex)
				{
					if (IslandsAnimContexts[OtherIslandIndex].Find(AnimContext))
					{
						// AnimContext is shared between multiple islands. it'd cause multi threadind issues!
						return false;
					}
				}
			}
		}				
	}

	return true;
}
#endif // DO_CHECK

void UPoseSearchInteractionSubsystem::PopulateContinuingProperties(float DeltaSeconds, TArrayView<UE::PoseSearch::FInteractionSearchContext> SearchContexts) const
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_UPoseSearchInteractionSubsystem_PopulateContinuingProperties);

	using namespace UE::PoseSearch;

	check(IsInGameThread());

	for (FInteractionSearchContext& SearchContext : SearchContexts)
	{
		// searching this SearchContext in all the islands to initialize its continuing pose
		for (const FInteractionIsland* Island : Islands)
		{
			if (const FSearchResult* SearchResult = Island->FindSearchResult(SearchContext))
			{
				// is still valid...
				if (SearchResult->IsValid())
				{
					if (const UE::PoseSearch::FSearchIndexAsset* SearchIndexAsset = SearchResult->GetSearchIndexAsset())
					{
						if (const FPoseSearchDatabaseAnimationAssetBase* DatabaseAsset = SearchResult->Database->GetDatabaseAnimationAsset<FPoseSearchDatabaseAnimationAssetBase>(*SearchIndexAsset))
						{
							SearchContext.ContinuingProperties.PlayingAsset = DatabaseAsset->GetAnimationAsset();
							SearchContext.ContinuingProperties.PlayingAssetAccumulatedTime = SearchResult->AssetTime + DeltaSeconds;
						}
					}
				}
				break;
			}
		}
	}
}

UE::PoseSearch::FInteractionIsland* UPoseSearchInteractionSubsystem::FindIsland(const UObject* AnimContext)
{
	using namespace UE::PoseSearch;

	if (AnimContext)
	{
		if (const UAnimInstance* AnimInstance = Cast<UAnimInstance>(AnimContext))
		{
			if (AActor* Actor = AnimInstance->GetOwningActor())
			{
				if (UActorComponent* PostTickComponent = FInteractionIsland::FindPostTickComponent(Actor))
				{
					for (FInteractionIsland* Island : Islands)
					{
						for (const TWeakObjectPtr<UActorComponent>& IslandPostTickComponent : Island->GetPostTickComponents())
						{
							if (IslandPostTickComponent.Get() == PostTickComponent)
							{
								return Island;
							}
						}
					}
				}
			}
		}
		else
		{
			unimplemented();
		}
	}
	return nullptr;
}

UPoseSearchInteractionSubsystem* UPoseSearchInteractionSubsystem::GetSubsystem_AnyThread(const UObject* AnimContext)
{
	if (AnimContext)
	{
		if (UWorld* World = AnimContext->GetWorld())
		{
#if UE_POSE_SEARCH_ENABLE_INTERACTION_SUBSYSTEM_CRITICAL_SECTION
			FScopeLock Lock(&RetrieveSubsystemMutex);
#endif // UE_POSE_SEARCH_ENABLE_INTERACTION_SUBSYSTEM_CRITICAL_SECTION

			// We expect the subsystem to be already created from the GameThread.
			// We don't create the subsystem from any thread
			if (World->HasSubsystem<UPoseSearchInteractionSubsystem>())
			{
				return World->GetSubsystem<UPoseSearchInteractionSubsystem>();
			}
		}
	}
	return nullptr;
}

void UPoseSearchInteractionSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	check(IsInGameThread());
	Super::Initialize(Collection);
}

void UPoseSearchInteractionSubsystem::Deinitialize()
{
	DestroyAllIslands();

	Super::Deinitialize();
}

void UPoseSearchInteractionSubsystem::Tick(float DeltaSeconds)
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_UPoseSearchInteractionSubsystem_Tick);

	using namespace UE::PoseSearch;

	Super::Tick(DeltaSeconds);

	if (AvailabilityRequestsMap.IsEmpty() && Islands.IsEmpty())
	{
		// nothing to do. early out
		return;
	}

	check(IsInGameThread());

	// FScopeLock Lock(&AvailabilityRequestsMapMutex); is not necessary since UPoseSearchInteractionSubsystem gets ticked outside the parallel animation jobs
	FMemMark Mark(FMemStack::Get());

	// collecting and sorting all the AnimContext(s) from the AvailabilityRequestsMap, to have a stable and deterministic island creation
	FSortedAnimContexts SortedAnimContexts;
	GenerateSortedAnimContexts(AvailabilityRequestsMap, GetWorld(), SortedAnimContexts);

	// caching AnimContext(s) locations, max broad phase radiuses (squared) and collect relations of possible interactions between AnimContext(s)
	// (stored in FAnimContextInfo::LinkedAnimContextIndex) as fast broad phase evaluation refined later on during FInteractionSearchContexts generation
	FAnimContextInfos AnimContextInfos;
	GenerateAnimContextInfos(AvailabilityRequestsMap, SortedAnimContexts, AnimContextInfos);

	// generating all the possible interaction tuples of AnimContext(s) with roles and pose histories (defined in FInteractionSearchContext)
	FInteractionSearchContexts SearchContexts;
	GenerateSearchContexts(AvailabilityRequestsMap, SortedAnimContexts, AnimContextInfos, SearchContexts);

	// populating the continuing pose properties for the SearchContexts from the current Islands
	PopulateContinuingProperties(DeltaSeconds, SearchContexts);
	
	// generating groups of AnimContext(s) from the SearchContexts to be able to generate islands later on
	FInteractionSearchContextGroups SearchContextGroups;
	GenerateInteractionSearchContextGroups(SearchContexts, SearchContextGroups);

#if ENABLE_DRAW_DEBUG && ENABLE_ANIM_DEBUG
	DebugDraw();
#endif // ENABLE_DRAW_DEBUG && ENABLE_ANIM_DEBUG

	RegenerateAllIslands(SearchContextGroups, SearchContexts);

	// clearing up AvailabilityRequestsMap for the next frame
	AvailabilityRequestsMap.Reset();

	check(ValidateAllIslands());
}

TStatId UPoseSearchInteractionSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UPoseSearchInteractionSubsystem, STATGROUP_Tickables);
}

void UPoseSearchInteractionSubsystem::Query_AnyThread(const TArrayView<const FPoseSearchInteractionAvailability> Availabilities, UObject* AnimContext, 
	const FPoseSearchContinuingProperties& ContinuingProperties, FPoseSearchInteractionBlueprintResult& Result,
	FName PoseHistoryName, const FAnimNode_PoseSearchHistoryCollector_Base* HistoryCollector, bool bValidateResultAgainstAvailabilities)
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_UPoseSearchInteractionSubsystem_Query_AnyThread);

	using namespace UE::PoseSearch;

	Result = FPoseSearchInteractionBlueprintResult();

	// if we find AnimContext in an island, we perform ALL the Island motion matching searches.
	if (FInteractionIsland* Island = FindIsland(AnimContext))
	{
		Island->DoSearch_AnyThread(AnimContext, ContinuingProperties, Result);

		if (bValidateResultAgainstAvailabilities && Result.SelectedAnimation)
		{
			bool bResultValidated = false;

			for (const FPoseSearchInteractionAvailability& Availability : Availabilities)
			{
				if (Availability.Database == Result.SelectedDatabase &&
					(Availability.RolesFilter.IsEmpty() || Availability.RolesFilter.Contains(Result.Role)))
				{
					bResultValidated = true;
					break;
				}
			}

			if (!bResultValidated)
			{
				Result = FPoseSearchInteractionBlueprintResult();
			}
		}
	}

	// queuing the availabilities for the next frame Query_AnyThread
	if (!Availabilities.IsEmpty())
	{
		FScopeLock Lock(&AvailabilityRequestsMapMutex);

		TArray<FInteractionAvailabilityEx>& AvailabilityRequests = AvailabilityRequestsMap.FindOrAdd(AnimContext);
		for (const FPoseSearchInteractionAvailability& Availability : Availabilities)
		{
			if (Availability.Database)
			{
				AvailabilityRequests.Emplace(Availability, PoseHistoryName, HistoryCollector);
			}
		}
	}
}

#if ENABLE_DRAW_DEBUG && ENABLE_ANIM_DEBUG
void UPoseSearchInteractionSubsystem::DebugDraw() const
{
	using namespace UE::PoseSearch;

	check(IsInGameThread());

	if (!GVarPoseSearchInteractionShowIslands)
	{
		return;
	}

	static const FColor Colors[] =
	{
		FColor::White,
		FColor::Black,
		FColor::Red,
		FColor::Green,
		FColor::Blue,
		FColor::Yellow,
		FColor::Cyan,
		FColor::Magenta,
		FColor::Orange,
		FColor::Purple,
		FColor::Turquoise,
		FColor::Silver,
		FColor::Emerald
	};
	static const int32 NumColors = sizeof(Colors) / sizeof(Colors[0]);
	int32 CurrentColorIndex = 0;

	for (const FInteractionIsland* Island : Islands)
	{
		if (!Island->IsUninjected())
		{
			const FColor& Color = Colors[CurrentColorIndex];

			for (const FInteractionSearchContext& SearchContext : Island->GetSearchContexts())
			{
				for (int32 Index = 0; Index < SearchContext.AnimContexts.Num(); ++Index)
				{
					if (const UObject* AnimContext = SearchContext.AnimContexts[Index].Get())
					{
						if (const TArray<FInteractionAvailabilityEx>* AvailabilityRequests = AvailabilityRequestsMap.Find(AnimContext))
						{
							float MaxBroadPhaseRadius = 0.f;
							for (const FInteractionAvailabilityEx& AvailabilityRequest : *AvailabilityRequests)
							{
								MaxBroadPhaseRadius = FMath::Max(MaxBroadPhaseRadius, AvailabilityRequest.BroadPhaseRadius);
							}

							if (MaxBroadPhaseRadius > UE_SMALL_NUMBER)
							{
								const FVector Position = GetContextLocation(AnimContext);
								DrawDebugCircle(GetWorld(), Position, MaxBroadPhaseRadius, 40, Color, false, 0.f, SDPG_Foreground, 0.f, FVector::XAxisVector, FVector::YAxisVector, false);
							}
						}
					}
				}
			}

			CurrentColorIndex = (CurrentColorIndex + 1) % NumColors;
		}
	}
}
#endif // ENABLE_DRAW_DEBUG && ENABLE_ANIM_DEBUG
