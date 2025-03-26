// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "PoseSearch/PoseSearchContext.h"
#include "PoseSearch/PoseSearchInteractionLibrary.h"
#include "PoseSearch/PoseSearchInteractionValidator.h"
#include "PoseSearchInteractionSubsystem.generated.h"

struct FPoseSearchContinuingProperties;
class UAnimInstance;
class UPoseSearchDatabase;

namespace UE::PoseSearch
{

// Experimental, this feature might be removed without warning, not for production use
struct FInteractionAvailability : public FPoseSearchInteractionAvailability
{
	FInteractionAvailability(const FPoseSearchInteractionAvailability& InAvailability, FName InPoseHistoryName, const IPoseHistory* InPoseHistory)
		: FPoseSearchInteractionAvailability(InAvailability)
		, PoseHistoryName(InPoseHistoryName)
		, PoseHistory(InPoseHistory)
	{
		check(!PoseHistory || PoseHistory->AsWeak().IsValid());
	}

	bool operator==(const FInteractionAvailability& Other) const
	{
		return static_cast<const FPoseSearchInteractionAvailability&>(*this) == static_cast<const FPoseSearchInteractionAvailability&>(Other)
			&& PoseHistoryName == Other.PoseHistoryName
			&& PoseHistory == Other.PoseHistory;
	}

	FString GetPoseHistoryName() const;
	const IPoseHistory* GetPoseHistory(const UObject* AnimContext) const;

private:
	FName PoseHistoryName;
	const IPoseHistory* PoseHistory = nullptr;
};

// Experimental, this feature might be removed without warning, not for production use
typedef TArray<FInteractionAvailability> FInteractionAvailabilities;
// Experimental, this feature might be removed without warning, not for production use
struct FAvailabilitiesMap : protected TMap<TWeakObjectPtr<const UObject>, FInteractionAvailabilities>
{
	using Super = TMap<TWeakObjectPtr<const UObject>, FInteractionAvailabilities>;
	using Super::TConstIterator;

	using Super::CreateConstIterator;
	using Super::IsEmpty;
	using Super::Find;
	using Super::Reset;
	
	void AddAvailabilities(const TArrayView<const FPoseSearchInteractionAvailability> Availabilities, const UObject* AnimContext, FName PoseHistoryName, const IPoseHistory* PoseHistory)
	{
		// @todo: re-enable this logging for editor only builds once the original issue has been fixed
//#if WITH_EDITOR && DO_CHECK
		check(AnimContext);
		const AActor* ContextOwningActor = GetContextOwningActor(AnimContext);
		check(ContextOwningActor);

		for (const TPair<TWeakObjectPtr<const UObject>, FInteractionAvailabilities>& AvailabilitiesMapPair : *this)
		{
			if (const UObject* OtherAnimContext = AvailabilitiesMapPair.Key.Get())
			{
				if (const AActor* OtherContextOwningActor = GetContextOwningActor(OtherAnimContext))
				{
					// same actor but different AnimContext? Do we have multiple AddAvailabilities from different components?
					// It's not currently supported! and if not filtered out it could potentially add interactions within the same actor...
					if (ContextOwningActor == OtherContextOwningActor && AnimContext != OtherAnimContext)
					{
						//UE_LOG(LogPoseSearch, Error, TEXT("FAvailabilitiesMap::AddAvailabilities from different AnimContexts %s, %s sharing the same Actor %s. This is not currently supported!"), *AnimContext->GetName(), *OtherAnimContext->GetName(), *ContextOwningActor->GetName());
						return;
					}
				}
			}
		}
//#endif // WITH_EDITOR && DO_CHECK

		FInteractionAvailabilities& AnimContextAvailabilities = FindOrAdd(AnimContext);
		for (const FPoseSearchInteractionAvailability& Availability : Availabilities)
		{
			if (Availability.Database || Availability.IsTagValid())
			{
				// Avoiding adding trivial duplicates. FInteractionAvailability could not be fully specified to understand if it's an actual duplicate in case the pose
				// history is passed by name or the Availability.Database is null and supposed to be resolved using other availabilities Database(s) with the same Availability.Tag.
				// The duplicated availabilities are excluded when creating the combinations of possible interactions during FAnimContextInfoVisitor when 
				// FRoledAnimContextInfos.AddRoledAnimContextInfos calls FRoledAnimContextInfos.AddUnique
				AnimContextAvailabilities.AddUnique(FInteractionAvailability(Availability, PoseHistoryName, PoseHistory));
			}
		}
	}
};

// Experimental, this feature might be removed without warning, not for production use
typedef TArray<TPair<TWeakObjectPtr<AActor>, TWeakObjectPtr<AActor>>> FDisabledCollisions;

// Experimental, this feature might be removed without warning, not for production use
struct FValidInteractionSearch
{
	FInteractionSearchContextBase SearchContext;
	FDisabledCollisions DisabledCollisions;
};

struct FAnimContextInfos;
struct FTagToDatabases;

} // namespace UE::PoseSearch

// World subsystem accepting the publication of characters (via their AnimInstance(s)) FPoseSearchInteractionAvailability, representing the characters willingness to partecipate in an 
// interaction with other characters from the next frame forward via Query_AnyThread method.
//
// The same method will return the FPoseSearchBlueprintResult from the PREVIOUS Tick processing (categorization of FPoseSearchInteractionAvailability(s) in multiple FInteractionIsland(s)),
// to the requesting character, containing the animation to play at what time, and the assigned role to partecipate in the selected interaction within the assigned 
// FInteractionIsland

// Execution model and threading details:
/////////////////////////////////////////
// 
// - by calling UPoseSearchInteractionLibrary::MotionMatchInteraction_Pure(TArray<FPoseSearchInteractionAvailability> Availabilities, UObject* AnimInstance), characters publish their availabilities
//   to partecipate in interactions to the UPoseSearchInteractionSubsystem
// - UPoseSearchInteractionSubsystem::Tick processes those FPoseSearchInteractionAvailability(s) and creates/updates UE::PoseSearch::FInteractionIsland. For each FInteractionIsland it injects 
//   a tick prerequisite via FInteractionIsland::InjectToActor (that calls AddPrerequisite) to all the Actors in the same island.
//   NoTe: the next frame the execution will be:
//			for each island[k]
//			{
//				for each Actor[k][i]
//				{
//					Tick all the TickActorComponents prerequisites, such as CharacterMovementComponent[k][i] (or Mover) in parallel
//				}
// 
//				Tick Island[k].PreTickFunction (that eventually generates the trajectories with all the updated CMCs or Mover)
//
//				Tick Actor[k][0].SkeletalMeshComponent (or AnimNextComponent, that performs the MotionMatchInteraction queries for all the involved actors via DoSearch_AnyThread)
// 
//				Tick Island[k].PostTickFunction (currently just a threading fence for the execution of all the other SkeletalMeshComponent(s) or AnimNextComponent(s))
// 
//				for each Actor[k][i]
//				{
//					if (i != 0)
//						Tick SkeletalMeshComponent[k][i] (or AnimNextComponent(s) that DoSearch_AnyThread get the cached result calculated by Tick Actor[k][0].SkeletalMeshComponent) in parallel
//				}
//			}
// - next frame UPoseSearchInteractionLibrary::MotionMatchInteraction_Pure(TArray<FPoseSearchInteractionAvailability> Availabilities, UObject* AnimInstance), with the context of all the published 
//   availabilities and created islands, will find the associated FInteractionIsland to the AnimInstance and call FInteractionIsland::DoSearch_AnyThread 
//   (via UPoseSearchInteractionSubsystem::Query_AnyThread) that will perform ALL (YES, ALL, so the bigger the island the slower the execution) the motion matching searches
//   for all the possible Actors / databases / Roles permutations, and populate FInteractionIsland::SearchResults with ALL the results for the island.
//   Ultimately the MotionMatchInteraction_Pure will return the SearchResults associated to the requesting AnimInstance with information about what animation to play
//   at what time with wich Role.

UCLASS(Experimental, Category="Animation|Pose Search")
class POSESEARCH_API UPoseSearchInteractionSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	static UPoseSearchInteractionSubsystem* GetSubsystem_AnyThread(const UObject* AnimInstance);

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// it processes FPoseSearchInteractionAvailability(s) and creates/updates FInteractionIsland
	virtual void Tick(float DeltaSeconds) override;
	
	virtual TStatId GetStatId() const override;

	// publishing FPoseSearchInteractionAvailability(s) for the requesting character (via AnimContext as UAnimInstance or UAnimNextComponent) 
	// and getting the FPoseSearchBlueprintResult from the PREVIOUS Tick update
	// containing the animation to play at what time, and the assigned role to partecipate in the selected interaction.
	// Either a PoseHistoryName or a PoseHistory are required to perform the associated motion matching searches
	// if bValidateResultAgainstAvailabilities is true, the result will be validated against the currently published availabilities,
	// that could differ from the previous frame one for this AnimContext, and discarded if not valid within the context of the new availabilities
	void Query_AnyThread(const TArrayView<const FPoseSearchInteractionAvailability> Availabilities, const UObject* AnimContext, 
		const FPoseSearchContinuingProperties& ContinuingProperties, FPoseSearchBlueprintResult& Result,
		FName PoseHistoryName, const UE::PoseSearch::IPoseHistory* PoseHistory, bool bValidateResultAgainstAvailabilities);

	void GetResult_AnyThread(const UObject* AnimContext, FPoseSearchBlueprintResult& Result, bool bCompareOwningActors = false);

	// returns and array containing all the other AnimContext(s) that the input AnimContext is currently interacting with
	TArray<const UObject*> GetInteractingAnimContextsWith(const UObject* AnimContext) const;

	TConstArrayView<UE::PoseSearch::FInteractionIsland*> GetInteractionIslands() const { return Islands; }

private:
#if ENABLE_ANIM_DEBUG
	friend struct UE::PoseSearch::FInteractionValidator;
#endif // ENABLE_ANIM_DEBUG

	UE::PoseSearch::FInteractionIsland& CreateIsland();
	UE::PoseSearch::FInteractionIsland& GetAvailableIsland();

	void DestroyIsland(int32 Index);
	void DestroyAllIslands();
	void RegenerateAllIslands(TConstArrayView<UE::PoseSearch::FInteractionSearchContext> SearchContexts);

#if DO_CHECK
	bool ValidateAllIslands() const;
#endif // DO_CHECK

	void PopulateContinuingProperties(float DeltaSeconds, TArrayView<UE::PoseSearch::FInteractionSearchContext> SearchContexts) const;
	UE::PoseSearch::FInteractionIsland* FindIsland(const UObject* AnimContext, bool bCompareOwningActors = false);
	
#if ENABLE_DRAW_DEBUG && ENABLE_ANIM_DEBUG
	void DebugDrawIslands() const;
	const UE::PoseSearch::FInteractionAvailabilities* FindAvailabilities(const UObject* AnimContext) const;
#endif // ENABLE_DRAW_DEBUG && ENABLE_ANIM_DEBUG
	
#if ENABLE_ANIM_DEBUG
	void DebugLogTickDependencies() const;
#endif // ENABLE_ANIM_DEBUG

	bool IsThereAnyAvailability() const;
	void AddAvailabilities(const TArrayView<const FPoseSearchInteractionAvailability> Availabilities, const UObject* AnimContext, FName PoseHistoryName, const UE::PoseSearch::IPoseHistory* PoseHistory);
	void ResetAvailabilities();
	void GenerateAnimContextInfosAndTagToDatabases(UE::PoseSearch::FAnimContextInfos& AnimContextInfos, UE::PoseSearch::FTagToDatabases& TagToDatabases) const;
	void GenerateSearchContexts(UE::PoseSearch::FInteractionSearchContexts& SearchContexts) const;

	void UpdateValidInteractionSearches();
	static void OnInteractionStart(UE::PoseSearch::FValidInteractionSearch& ValidInteractionSearch);
	static void OnInteractionContinuing(UE::PoseSearch::FValidInteractionSearch& ValidInteractionSearch);
	static void OnInteractionEnd(UE::PoseSearch::FValidInteractionSearch& ValidInteractionSearch);

	// @todo: use a thread local storage data structure to make publishing availabilities lockless to avoid the need of AvailabilitiesMapMutex
	// it could contain duplicated avaialbilities
	UE::PoseSearch::FAvailabilitiesMap AvailabilitiesMap;
	FCriticalSection AvailabilitiesMapMutex;

	// array of groups of characters that needs to be anaylzed together for possible interactions
	TArray<UE::PoseSearch::FInteractionIsland*> Islands;

	TArray<UE::PoseSearch::FValidInteractionSearch> ValidInteractionSearches;
};
