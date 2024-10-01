// Copyright Epic Games, Inc. All Rights Reserved.

#include "PoseSearch/PoseSearchInteractionSubsystem.h"
#include "PoseSearch/PoseSearchInteractionIsland.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "PoseSearch/PoseSearchRole.h"
#include "PoseSearch/PoseSearchSchema.h"
#include "VisualLogger/VisualLogger.h"

namespace UE::PoseSearch
{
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

		TSet<const UObject*, DefaultKeyFuncs<const UObject*>, TInlineSetAllocator<UE::PoseSearch::PreallocatedRolesNum>> AnimContexts;
		TArray<int32, TInlineAllocator<PreallocatedSearchesNum>> SearchContextsIndices;
	};

	struct FRoledAnimContext
	{
		const UObject* AnimContext = nullptr;
		UE::PoseSearch::FRole Role = UE::PoseSearch::DefaultRole;
		const FAnimNode_PoseSearchHistoryCollector_Base* HistoryCollector = nullptr;
		float BroadPhaseRadius = 0.f;
		float MaxCost = MAX_flt;
	};

	// @todo: inherit from a TSet if it gets too slow 
	// sorted array of FRoledAnimContext(s). Sorted by UAnimContext to prevent "alternating" tuples between different frames like
	// ([AnimContextA, RoleA], [AnimContextB, RoleB]) vs ([AnimContextB, RoleB], [AnimContextA, RoleA]) 
	// that ultimately represent the same search, but endign up with different SearchIDs
	struct FRoledAnimContexts
	{
		void AddRoledAnimContext(const UObject* AnimContext, UE::PoseSearch::FRole Role, const FAnimNode_PoseSearchHistoryCollector_Base* HistoryCollector, float BroadPhaseRadius, float MaxCost)
		{
			check(AnimContext && HistoryCollector);

			for (FRoledAnimContext& RoledAnimContext : RoledAnimContexts)
			{
				if (RoledAnimContext.AnimContext == AnimContext && RoledAnimContext.HistoryCollector == HistoryCollector && RoledAnimContext.Role == Role)
				{
					// we already found the FRoledAnimContexts. Updating the BroadPhaseRadius and MaxCost accordingly
					RoledAnimContext.BroadPhaseRadius = FMath::Max(RoledAnimContext.BroadPhaseRadius, BroadPhaseRadius);
					
					// MaxCost is valid only if greater than zero
					if (MaxCost > 0.f)
					{
						RoledAnimContext.MaxCost = FMath::Min(RoledAnimContext.MaxCost, MaxCost);
					}
					return;
				}
			}

			// we couldn't find the FRoledAnimContexts. Let's add a new one
			FRoledAnimContext& NewRoledAnimContext = RoledAnimContexts.AddDefaulted_GetRef();
			NewRoledAnimContext.AnimContext = AnimContext;
			NewRoledAnimContext.HistoryCollector = HistoryCollector;
			NewRoledAnimContext.Role = Role;
			NewRoledAnimContext.BroadPhaseRadius = BroadPhaseRadius;
			if (MaxCost > 0.f)
			{
				NewRoledAnimContext.MaxCost = MaxCost;
			}

			// @todo: use a better datastructure to keep things FRoledAnimContext(s) sorted? Or use insertion sort?
			RoledAnimContexts.Sort([](const FRoledAnimContext& A, const FRoledAnimContext& B)
			{
				// we're sorting by AnimContext address in memory, since searches neeed to be consistent 
				// between frames on the same machine, not between replicated machines
				return B.AnimContext < A.AnimContext;
			});
		}

		TArrayView<const FRoledAnimContext> GetDataView() const
		{
			return MakeArrayView(RoledAnimContexts.GetData(), RoledAnimContexts.Num());
		}

	private:
		TArray<FRoledAnimContext, TInlineAllocator<UE::PoseSearch::PreallocatedRolesNum, TMemStackAllocator<>>> RoledAnimContexts;
	};

	typedef TMap<const UPoseSearchDatabase*, FRoledAnimContexts, TInlineSetAllocator<PreallocatedSearchesNum, UE::PoseSearch::TMemStackSetAllocator<>>> FDatabaseToRoledAnimContexts;
	typedef TPair<const UPoseSearchDatabase*, FRoledAnimContexts> FDatabaseToRoledAnimContextsPair;

	static void ProcessAvailabilityRequestsMap(const FAvailabilityRequestsMap& AvailabilityRequestsMap, UWorld* SubsystemWorld, FDatabaseToRoledAnimContexts& DatabaseToRoledAnimContexts)
	{
		for (FAvailabilityRequestsMap::TConstIterator Iter = AvailabilityRequestsMap.CreateConstIterator(); Iter; ++Iter)
		{
			// making sure the weak pointer is still valid
			UObject* AnimContext = Iter->Key.Get();
			if (!AnimContext)
			{
				UE_LOG(LogPoseSearch, Log, TEXT("ProcessAvailabilityRequestsMap null anim context. The associated character got removed from the world"));
				continue;
			}

			if (!AnimContext->GetWorld())
			{
				UE_LOG(LogPoseSearch, Error, TEXT("ProcessAvailabilityRequestsMap AnimContext %s is not in a world!"), *AnimContext->GetName());
				continue;
			}

			if (SubsystemWorld != AnimContext->GetWorld())
			{
				UE_LOG(LogPoseSearch, Error, TEXT("ProcessAvailabilityRequestsMap AnimContext %s is from World %s, and supposed to be in World @s!"), *AnimContext->GetName(), *AnimContext->GetWorld()->GetName(), *SubsystemWorld->GetName());
				continue;
			}

			for (const FInteractionAvailabilityEx& AvailabilityRequest : Iter->Value)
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
						RoledAnimContexts.AddRoledAnimContext(AnimContext, RoledSkeleton.Role, HistoryCollector, AvailabilityRequest.BroadPhaseRadius, AvailabilityRequest.MaxCost);
					}
				}
				else
				{
					for (const UE::PoseSearch::FRole& Role : AvailabilityRequest.RolesFilter)
					{
						if (AvailabilityRequest.Database->Schema->GetRoledSkeleton(Role))
						{
							RoledAnimContexts.AddRoledAnimContext(AnimContext, Role, HistoryCollector, AvailabilityRequest.BroadPhaseRadius, AvailabilityRequest.MaxCost);
						}
						else
						{
							UE_LOG(LogPoseSearch, Warning, TEXT("ProcessAvailabilityRequestsMap unsupported Role %s for Database %s"), *Role.ToString(), *AvailabilityRequest.Database->GetName());
						}
					}
				}
			}
		}
	}

	template <typename DataType, typename EvaluateCombinationType>
	static void GeneratePermutationsRecursive(const TArrayView<DataType> Data, int32 DataIndex, TArrayView<int32> Combination, int32 CombinationIndex, EvaluateCombinationType EvaluateCombination)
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
	static void GeneratePermutations(const TArrayView<DataType> Data, int32 CombinationCardinality, EvaluateCombinationType EvaluateCombination)
	{
		TArray<int32, TInlineAllocator<UE::PoseSearch::PreallocatedRolesNum>> Combination;
		Combination.SetNum(CombinationCardinality);
		GeneratePermutationsRecursive(Data, 0, Combination, 0, EvaluateCombination);
	}
}

FCriticalSection UPoseSearchInteractionSubsystem::RetrieveSubsystemMutex;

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

bool UPoseSearchInteractionSubsystem::ValidateAllIslands() const
{
#if DO_CHECK
	using namespace UE::PoseSearch;

	TSet<TWeakObjectPtr<UActorComponent>> PreTickComponents;
	TSet<TWeakObjectPtr<UActorComponent>> PostTickComponents;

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
	}
#endif // DO_CHECK
	return true;
}

void UPoseSearchInteractionSubsystem::PopulateContinuingProperties(UE::PoseSearch::FInteractionSearchContext& SearchContext, float DeltaSeconds) const
{
	using namespace UE::PoseSearch;

	check(IsInGameThread());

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
			FScopeLock Lock(&RetrieveSubsystemMutex);

			// don't create a subsystem from any thread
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
	Super::Initialize(Collection);
}

void UPoseSearchInteractionSubsystem::Deinitialize()
{
	DestroyAllIslands();

	Super::Deinitialize();
}

static FVector GetContextLocation(const UObject* AnimContext)
{
	if (const UAnimInstance* AnimInstance = Cast<UAnimInstance>(AnimContext))
	{
		return AnimInstance->GetOwningActor()->GetActorLocation();
	}

	unimplemented();
	return FVector::ZeroVector;
}

void UPoseSearchInteractionSubsystem::Tick(float DeltaSeconds)
{
	using namespace UE::PoseSearch;

	Super::Tick(DeltaSeconds);

	if (AvailabilityRequestsMap.IsEmpty() && Islands.IsEmpty())
	{
		// nothing to do. early out
		return;
	}

	check(IsInGameThread());
	check(GetWorld());

	// FScopeLock Lock(&AvailabilityRequestsMapMutex); is not necessary since UPoseSearchInteractionSubsystem gets ticked outside the parallel animation jobs
	FMemMark Mark(FMemStack::Get());
	
	// processing the AvailabilityRequestsMap to fill up a map of Databases pointing to an array of all the AnimContexts with related roles
	FDatabaseToRoledAnimContexts DatabaseToRoledAnimContexts;
	ProcessAvailabilityRequestsMap(AvailabilityRequestsMap, GetWorld(), DatabaseToRoledAnimContexts);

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

	TSet<const UObject*, DefaultKeyFuncs<const UObject*>, TInlineSetAllocator<UE::PoseSearch::PreallocatedRolesNum>> AnimContexts;
	TSet<UE::PoseSearch::FRole, DefaultKeyFuncs<UE::PoseSearch::FRole>, TInlineSetAllocator<UE::PoseSearch::PreallocatedRolesNum>> CoveredRoles;
	TArray<FInteractionSearchContext, TInlineAllocator<PreallocatedSearchesNum, TMemStackAllocator<>>> SearchContexts;
	for (const FDatabaseToRoledAnimContextsPair& DatabaseToRoledAnimContextsPair : DatabaseToRoledAnimContexts)
	{
		const UPoseSearchDatabase* Database = DatabaseToRoledAnimContextsPair.Key;
		const TArray<FPoseSearchRoledSkeleton>& RoledSkeletons = Database->Schema->GetRoledSkeletons();
		const int32 CombinationCardinality = RoledSkeletons.Num();
		
		// @todo: naive implementation: optimize this code!
		GeneratePermutations(DatabaseToRoledAnimContextsPair.Value.GetDataView(), CombinationCardinality, 
			[&AnimContexts, &CoveredRoles, Database, &RoledSkeletons, &SearchContexts](const TArrayView<const FRoledAnimContext> RoledAnimContexts, const TArrayView<int32> Combination)
			{
				// checking if this combination is valid for the Database:
				AnimContexts.Reset();
				CoveredRoles.Reset();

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

				// @todo: naive implementation: optimize this code!
				// checking if all the actors are within BroadPhaseRadius to each other
				for (int32 CombinationIndexA = 0; CombinationIndexA < Combination.Num(); ++CombinationIndexA)
				{
					const FRoledAnimContext& RoledAnimContextA = RoledAnimContexts[Combination[CombinationIndexA]];
					const FVector ActorLocationA = GetContextLocation(RoledAnimContextA.AnimContext);

					for (int32 CombinationIndexB = 0; CombinationIndexB < Combination.Num(); ++CombinationIndexB)
					{
						if (CombinationIndexA != CombinationIndexB)
						{
							const FRoledAnimContext& RoledAnimContextB = RoledAnimContexts[Combination[CombinationIndexB]];
							const FVector ActorLocationB = GetContextLocation(RoledAnimContextB.AnimContext);

							const FVector DeltaLocation = ActorLocationA - ActorLocationB;
							if (DeltaLocation.Length() > RoledAnimContextA.BroadPhaseRadius)
							{
								return false;
							}
						}
					}
				}

				FInteractionSearchContext& SearchContext = SearchContexts.AddDefaulted_GetRef();
				SearchContext.Database = Database;
				SearchContext.AnimContexts.Reserve(Combination.Num());
				SearchContext.HistoryCollectors.Reserve(Combination.Num());
				SearchContext.Roles.Reserve(Combination.Num());
				
#if ENABLE_DRAW_DEBUG
				SearchContext.BroadPhaseRadiuses.Reserve(Combination.Num());
#endif //ENABLE_DRAW_DEBUG

				for (int32 CombinationIndex = 0; CombinationIndex < Combination.Num(); ++CombinationIndex)
				{
					const FRoledAnimContext& RoledAnimContext = RoledAnimContexts[Combination[CombinationIndex]];
					SearchContext.AnimContexts.Add(RoledAnimContext.AnimContext);
					SearchContext.HistoryCollectors.Add(RoledAnimContext.HistoryCollector);
					SearchContext.Roles.Add(RoledAnimContext.Role);
#if ENABLE_DRAW_DEBUG
					SearchContext.BroadPhaseRadiuses.Add(RoledAnimContext.BroadPhaseRadius);
#endif //ENABLE_DRAW_DEBUG

					// search is valid only if cost result is lower than any AvailabilityRequest.MaxCost (copied in RoledAnimContext.MaxCost)
					SearchContext.MaxCost = FMath::Min(SearchContext.MaxCost, RoledAnimContext.MaxCost);
				}

				return true;
			});
	}
	
	// for each valid SearchContexts we try to figure out the continuing pose properties from the current Islands
	for (FInteractionSearchContext& SearchContext : SearchContexts)
	{
		PopulateContinuingProperties(SearchContext, DeltaSeconds);
	}

	// grouping SearchContexts in different Islands
	TArray<FInteractionSearchContextGroup, TInlineAllocator<PreallocatedSearchesNum, TMemStackAllocator<>>> SearchContextGroups;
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

#if ENABLE_DRAW_DEBUG
	DebugDraw();
#endif //ENABLE_DRAW_DEBUG

	UninjectAllIslands();

	for (const FInteractionSearchContextGroup& SearchContextGroup : SearchContextGroups)
	{
		UE::PoseSearch::FInteractionIsland& Island = GetAvailableIsland();

		for (const UObject* AnimContext : SearchContextGroup.AnimContexts)
		{
			Island.InjectToActor(AnimContext);
		}

		for (int32 SearchContextsIndex : SearchContextGroup.SearchContextsIndices)
		{
			Island.AddSearchContext(SearchContexts[SearchContextsIndex]);
		}
	}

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
	using namespace UE::PoseSearch;

	Result = FPoseSearchInteractionBlueprintResult();

	if (AnimContext)
	{
		// if we find AnimContext in an island, we perform ALL the Island motion matching searches.
		// thread safety is ensured by the lock on Island->SearchResultsMutex in DoSearch_AnyThread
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
}

void UPoseSearchInteractionSubsystem::DebugDraw() const
{
	using namespace UE::PoseSearch;

#if ENABLE_DRAW_DEBUG
	static const FColor Colors[] = { FColor::Red, FColor::Green, FColor::Blue, FColor::Yellow, FColor::Black };
	static const int32 NumColors = sizeof(Colors) / sizeof(Colors[0]);
	int32 CurrentColorIndex = 0;

	for (const FInteractionIsland* Island : Islands)
	{
		if (!Island->IsUninjected())
		{
			Island->DebugDraw(Colors[CurrentColorIndex]);
			CurrentColorIndex = (CurrentColorIndex + 1) % NumColors;
		}
	}

#endif //ENABLE_DRAW_DEBUG

#if ENABLE_VISUAL_LOG
	TStringBuilder<512> StringBuilder;

	for (FAvailabilityRequestsMap::TConstIterator Iter = AvailabilityRequestsMap.CreateConstIterator(); Iter; ++Iter)
	{
		// making sure the weak pointer is still valid
		if (UObject* AnimContext = Iter->Key.Get())
		{
			// looking for valid results for this AnimContext
			const UPoseSearchDatabase* ResultDatabase = nullptr;
			UE::PoseSearch::FRole ResultRole;
			for (const FInteractionIsland* Island : Islands)
			{
				if (!Island->IsUninjected())
				{
					for (const FInteractionSearchResult& SearchResult : Island->GetSearchResults())
					{
						const FInteractionSearchContext& SearchContext = Island->GetSearchContexts()[SearchResult.SearchIndex];
						for (int32 AnimInstanceIndex = 0; AnimInstanceIndex < SearchContext.AnimContexts.Num(); ++AnimInstanceIndex)
						{
							if (SearchContext.AnimContexts[AnimInstanceIndex].Get() == AnimContext)
							{
								ResultDatabase = SearchResult.Database.Get();
								check(ResultDatabase);
								ResultRole = SearchContext.Roles[AnimInstanceIndex];
								break;
							}
						}

						if (ResultDatabase)
						{
							break;
						}
					}
				}

				if (ResultDatabase)
				{
					break;
				}
			}

			StringBuilder.Reset();
			for (const FInteractionAvailabilityEx& AvailabilityRequest : Iter->Value)
			{
				StringBuilder.Append(GetNameSafe(AvailabilityRequest.Database));
				StringBuilder.Append(" / ");
				StringBuilder.Append(AvailabilityRequest.GetPoseHistoryName());
				StringBuilder.Append(" [");
				bool bAddComma = false;

				if (AvailabilityRequest.RolesFilter.IsEmpty())
				{
					// adding ALL the possible roles from the database:
					if (AvailabilityRequest.Database && AvailabilityRequest.Database->Schema)
					{
						for (const FPoseSearchRoledSkeleton& RoledSkeleton : AvailabilityRequest.Database->Schema->GetRoledSkeletons())
						{
							if (bAddComma)
							{
								StringBuilder.Append(",");
							}
							else
							{
								bAddComma = true;
							}

							if (AvailabilityRequest.Database == ResultDatabase && RoledSkeleton.Role == ResultRole)
							{
								StringBuilder.Append("(*)");
							}

							StringBuilder.Append(RoledSkeleton.Role.ToString());
						}
					}
				}
				else
				{
					for (const FName& Role : AvailabilityRequest.RolesFilter)
					{
						if (bAddComma)
						{
							StringBuilder.Append(",");
						}
						else
						{
							bAddComma = true;
						}

						if (AvailabilityRequest.Database == ResultDatabase && Role == ResultRole)
						{
							StringBuilder.Append("(*)");
						}

						StringBuilder.Append(Role.ToString());
					}
				}

				StringBuilder.Append("]");
				StringBuilder.Append("\n");
			}
			
			// @todo: waiting for visual logger fix to display strings :/
			const FVector StringOffset(0.f, 0.f, 0.001f);
			const FVector ActorLocation = GetContextLocation(AnimContext);
			UE_VLOG_SEGMENT(AnimContext, "PoseSearchInteraction", Display, ActorLocation, ActorLocation + StringOffset, FColor::Transparent, TEXT("%s"), StringBuilder.ToString());
		}
	}
#endif // ENABLE_VISUAL_LOG
}