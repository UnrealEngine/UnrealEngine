// Copyright Epic Games, Inc. All Rights Reserved.

#include "PoseSearch/PoseSearchInteractionLibrary.h"
#include "Animation/AnimMontage.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "PoseSearch/AnimNode_PoseSearchHistoryCollector.h"
#include "PoseSearch/MultiAnimAsset.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "PoseSearch/PoseSearchInteractionSubsystem.h"
#include "PoseSearch/PoseSearchInteractionUtils.h"
#include "PoseSearch/PoseSearchSchema.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PoseSearchInteractionLibrary)

FPoseSearchBlueprintResult UPoseSearchInteractionLibrary::MotionMatchInteraction_Pure(TArray<FPoseSearchInteractionAvailability> Availabilities, const UObject* AnimContext, FName PoseHistoryName, bool bValidateResultAgainstAvailabilities)
{
	FPoseSearchBlueprintResult Result;
	MotionMatchInteraction(Result, Availabilities, AnimContext, PoseHistoryName, nullptr, bValidateResultAgainstAvailabilities);
	return Result;
}

FPoseSearchBlueprintResult UPoseSearchInteractionLibrary::MotionMatchInteraction(TArray<FPoseSearchInteractionAvailability> Availabilities, const UObject* AnimContext, FName PoseHistoryName, bool bValidateResultAgainstAvailabilities)
{
	FPoseSearchBlueprintResult Result;
	MotionMatchInteraction(Result, Availabilities, AnimContext, PoseHistoryName, nullptr, bValidateResultAgainstAvailabilities);
	return Result;
}

void UPoseSearchInteractionLibrary::MotionMatchInteraction(FPoseSearchBlueprintResult& Result, const TArrayView<const FPoseSearchInteractionAvailability> Availabilities, const UObject* AnimContext, FName PoseHistoryName, const UE::PoseSearch::IPoseHistory* PoseHistory, bool bValidateResultAgainstAvailabilities)
{
	if (UPoseSearchInteractionSubsystem* InteractionSubsystem = UPoseSearchInteractionSubsystem::GetSubsystem_AnyThread(AnimContext))
	{
		InteractionSubsystem->Query_AnyThread(Availabilities, AnimContext, Result, PoseHistoryName, PoseHistory, bValidateResultAgainstAvailabilities);
	}
	else
	{
		Result = FPoseSearchBlueprintResult();
	}
}

void UPoseSearchInteractionLibrary::MotionMatchInteraction(FPoseSearchBlueprintResult& InOutResult, const TArrayView<const FPoseSearchInteractionAvailability> Availabilities, const UObject* AnimContext, FName PoseHistoryName, const UE::PoseSearch::IPoseHistory* PoseHistory, bool bValidateResultAgainstAvailabilities, bool bKeepInteractionAlive, float BlendTime, float DeltaTime)
{
	using namespace UE::PoseSearch;
	
	if (!Availabilities.IsEmpty())
	{
		CheckInteractionThreadSafety(AnimContext);

		FPoseSearchBlueprintResult SearchResult;
		UPoseSearchInteractionLibrary::MotionMatchInteraction(SearchResult, Availabilities, AnimContext, PoseHistoryName, PoseHistory, bValidateResultAgainstAvailabilities);
		check(SearchResult.ActorRootTransforms.Num() == SearchResult.ActorRootBoneTransforms.Num());

		if (SearchResult.SelectedAnim)
		{
			InOutResult = SearchResult;
			return;
		}
	}

	// performing the regular single character motion matching search in case there's no MM interaction
	if (!InOutResult.bIsInteraction)
	{
		// do nothing
		return;
	}
	
	if (!bKeepInteractionAlive)
	{
		InOutResult = FPoseSearchBlueprintResult();
		return;
	}

	// checking if the kept alive interaction has reached the end of animation
	if (!InOutResult.SelectedDatabase || INDEX_NONE == InOutResult.SelectedDatabase->GetPoseIndex(InOutResult.SelectedAnim.Get(), InOutResult.SelectedTime, InOutResult.bIsMirrored, InOutResult.BlendParameters))
	{
		InOutResult = FPoseSearchBlueprintResult();
		return;
	}

	// letting the interaction animation run until its length minus blend time
	// (to avoid having to blend from a frozen animation that reached its end for the entire duration of the blend)
	const UAnimationAsset* AnimationAssetForRole = InOutResult.GetAnimationAssetForRole();
	if (!AnimationAssetForRole || InOutResult.SelectedTime >= (AnimationAssetForRole->GetPlayLength() - BlendTime))
	{
		InOutResult = FPoseSearchBlueprintResult();
		return;
	}

	// we're keeping alive only the animation part of the search result
	InOutResult.ActorRootTransforms.Reset();
	InOutResult.ActorRootBoneTransforms.Reset();
	InOutResult.AnimContexts.Reset();
	InOutResult.SelectedTime += DeltaTime;
}

void UPoseSearchInteractionLibrary::CalculateFullAlignedTransforms(const FPoseSearchBlueprintResult& Result, float TimeOffset, bool bWarpUsingRootBone, TArray<FTransform>& OutFullAlignedTransforms)
{
	if (!Result.AnimContexts.IsEmpty() && Result.SelectedAnim && Result.SelectedAnim->IsA<UMultiAnimAsset>())
	{
		OutFullAlignedTransforms.SetNum(Result.AnimContexts.Num());
		UE::PoseSearch::CalculateFullAlignedTransforms(Result, Result.SelectedTime, TimeOffset, bWarpUsingRootBone, OutFullAlignedTransforms);
	}
	else
	{
		UE_LOGF(LogPoseSearch, Error, "UPoseSearchInteractionLibrary::CalculateFullAlignedTransforms failed!");
		OutFullAlignedTransforms.Reset();
	}
}

void UPoseSearchInteractionLibrary::CalculateFullAlignedTransform(const FPoseSearchBlueprintResult& Result, float TimeOffset, bool bWarpUsingRootBone, FTransform& OutFullAlignedTransform)
{
	if (Result.AnimContexts.IsValidIndex(Result.RoleIndex) && Result.SelectedAnim && Result.SelectedAnim->IsA<UMultiAnimAsset>())
	{
		TArray<FTransform, TInlineAllocator<UE::PoseSearch::PreallocatedRolesNum>> FullAlignedTransforms;
		FullAlignedTransforms.SetNum(Result.AnimContexts.Num());
		UE::PoseSearch::CalculateFullAlignedTransforms(Result, Result.SelectedTime, TimeOffset, bWarpUsingRootBone, FullAlignedTransforms);
		OutFullAlignedTransform = FullAlignedTransforms[Result.RoleIndex];
	}
	else
	{
		UE_LOGF(LogPoseSearch, Error, "UPoseSearchInteractionLibrary::CalculateFullAlignedTransform failed!");
		OutFullAlignedTransform.SetIdentity();
	}
}

void UPoseSearchInteractionLibrary::CalculateNoAlignedTransform(const FPoseSearchBlueprintResult& Result, float TimeOffset, bool bWarpUsingRootBone, FTransform& OutNoAlignedTransform)
{
	using namespace UE::PoseSearch;

	if (!Result.ActorRootTransforms.IsValidIndex(Result.RoleIndex))
	{
		UE_LOGF(LogPoseSearch, Error, "UPoseSearchInteractionLibrary::CalculateNoAlignedTransform failed!");
		OutNoAlignedTransform.SetIdentity();
		return;
	}

	const UMultiAnimAsset* MultiAnimAsset = Cast<UMultiAnimAsset>(Result.SelectedAnim);
	if (!MultiAnimAsset)
	{
		UE_LOGF(LogPoseSearch, Error, "UPoseSearchInteractionLibrary::CalculateNoAlignedTransform failed!");
		OutNoAlignedTransform.SetIdentity();
		return;
	}

	const UAnimationAsset* AnimationAsset = MultiAnimAsset->GetAnimationAsset(Result.Role);
	if (!AnimationAsset)
	{
		UE_LOGF(LogPoseSearch, Error, "UPoseSearchInteractionLibrary::CalculateNoAlignedTransform failed!");
		OutNoAlignedTransform.SetIdentity();
		return;
	}

	check(Result.ActorRootBoneTransforms.Num() == Result.ActorRootTransforms.Num());

	const FAnimationAssetSampler Sampler(AnimationAsset, FTransform::Identity, Result.BlendParameters);
	const FTransform SelectedTimeRootTransform = Sampler.ExtractRootTransform(Result.SelectedTime);
	const FTransform OffsettedTimeRootTransform = Sampler.ExtractRootTransform(Result.SelectedTime + TimeOffset);

	const FTransform DeltaRootTransform = OffsettedTimeRootTransform.GetRelativeTransform(SelectedTimeRootTransform);
	const FTransform ActorRootTransform = bWarpUsingRootBone ? Result.ActorRootBoneTransforms[Result.RoleIndex] * Result.ActorRootTransforms[Result.RoleIndex] : Result.ActorRootTransforms[Result.RoleIndex];

	OutNoAlignedTransform = DeltaRootTransform * ActorRootTransform;
}

FPoseSearchContinuingProperties UPoseSearchInteractionLibrary::GetMontageContinuingProperties(UAnimInstance* AnimInstance)
{
	FPoseSearchContinuingProperties ContinuingProperties;
	if (const FAnimMontageInstance* AnimMontageInstance = AnimInstance->GetActiveMontageInstance())
	{
		ContinuingProperties.PlayingAsset = AnimMontageInstance->Montage;
		ContinuingProperties.PlayingAssetAccumulatedTime = AnimMontageInstance->DeltaTimeRecord.GetPrevious();
	}
	return ContinuingProperties;
}

void UPoseSearchInteractionLibrary::GetMotionMatchInteractionConstraint(const UObject* AnimContext, FName SocketName, float& OutDesiredReach, FTransform& OutTransform, bool& OutIsValid, bool bCompareOwningActors)
{
	if (UPoseSearchInteractionSubsystem* InteractionSubsystem = UPoseSearchInteractionSubsystem::GetSubsystem_AnyThread(AnimContext))
	{
		OutIsValid = InteractionSubsystem->GetConstraint(AnimContext, SocketName, OutDesiredReach, OutTransform, bCompareOwningActors);
	}
	else
	{
		OutDesiredReach = 0.f;
		OutTransform = FTransform::Identity;
		OutIsValid = false;
	}
}

void UPoseSearchInteractionLibrary::MotionMatchMulti(
	TArray<FPoseSearchMotionMatchMultiQuery> MotionMatchMultiQueries,
	const FName PoseHistoryName,
	const FPoseSearchContinuingProperties ContinuingProperties,
	TArray<FPoseSearchBlueprintResult>& Results)
{
	using namespace UE::PoseSearch;

	Results.Reset();

	FMemMark Mark(FMemStack::Get());

	typedef TSet<FRole, DefaultKeyFuncs<FRole>, TInlineSetAllocator<PreallocatedRolesNum, TMemStackSetAllocator<>>> FRoleSet;
	typedef TSet<const UPoseSearchDatabase*, DefaultKeyFuncs<const UPoseSearchDatabase*>, TInlineSetAllocator<32, TMemStackSetAllocator<>>> FDatabaseSet;
	typedef TSet<const UObject*, DefaultKeyFuncs<const UObject*>, TInlineSetAllocator<32, TMemStackSetAllocator<>>> FAnimContextSet;
	typedef TPair<const UObject*, FRole> FRoledAnimContext;

	FDatabaseSet UniqueDatabases;
	FAnimContextSet UniqueAnimContexts;
	FRoleSet DatabaseRoles;
	FRoleSet UniqueRoles;

	TMap<const UObject*, const FPoseHistory*, TInlineSetAllocator<32, TMemStackSetAllocator<>>> AnimContextToPoseHistory;
	TArray<FRoledAnimContext> RoledAnimContexts;

	struct FSearch
	{
		const UPoseSearchDatabase* Database = nullptr;

		TArray<const IPoseHistory*, TInlineAllocator<PreallocatedRolesNum, TMemStackAllocator<>>> PoseHistories;
		TArray<const UObject*, TInlineAllocator<PreallocatedRolesNum, TMemStackAllocator<>>> AnimContexts;
		TArray<FRole, TInlineAllocator<PreallocatedRolesNum, TMemStackAllocator<>>> Roles;

		FSearchResult Result;
	};

	// analyzing input MotionMatchMultiQueries to compile RoledAnimContexts and AnimContextToPoseHistory for each database.
	// then generating Searches using all the valid permutations for RoledAnimContexts
	TArray<FSearch, TInlineAllocator<16, TMemStackAllocator<>>> Searches;
	for (const FPoseSearchMotionMatchMultiQuery& MotionMatchMultiQuery : MotionMatchMultiQueries)
	{
		RoledAnimContexts.Reset();

		if (!MotionMatchMultiQuery.Database)
		{
			UE_LOGF(LogPoseSearch, Error, "UPoseSearchInteractionLibrary::MotionMatchMulti - null MotionMatchMultiQuery.Database not supported");
			return;
		}

		bool bDatabaseAlreadyInSet = false;
		UniqueDatabases.Add(MotionMatchMultiQuery.Database, &bDatabaseAlreadyInSet);
		if (bDatabaseAlreadyInSet)
		{
			UE_LOGF(LogPoseSearch, Error, "UPoseSearchInteractionLibrary::MotionMatchMulti - found unsupported duplicated database '%ls' in MotionMatchMultiQuery", *MotionMatchMultiQuery.Database->GetName());
			return;
		}

		const TArray<FPoseSearchRoledSkeleton>& RoledSkeletons = MotionMatchMultiQuery.Database->Schema->GetRoledSkeletons();
		for (const FPoseSearchRoledSkeleton& RoledSkeleton : RoledSkeletons)
		{
			DatabaseRoles.Add(RoledSkeleton.Role);
		}

		UniqueAnimContexts.Reset();
		for (const FPoseSearchAnimContextRoles& AnimContextRoles : MotionMatchMultiQuery.AnimContextsRoles)
		{
			if (!AnimContextRoles.AnimContext)
			{
				UE_LOGF(LogPoseSearch, Error, "UPoseSearchInteractionLibrary::MotionMatchMulti - null AnimContextRoles.AnimContext not supported");
				return;
			}

			bool bAnimContextAlreadyInSet = false;
			UniqueAnimContexts.Add(AnimContextRoles.AnimContext, &bAnimContextAlreadyInSet);
			if (bAnimContextAlreadyInSet)
			{
				UE_LOGF(LogPoseSearch, Error, "UPoseSearchInteractionLibrary::MotionMatchMulti - found unsupported duplicated AnimContext '%ls' for database '%ls' in MotionMatchMultiQuery", *AnimContextRoles.AnimContext->GetName(), *MotionMatchMultiQuery.Database->GetName());
				return;
			}

			UAnimInstance* AnimInstance = Cast<UAnimInstance>(AnimContextRoles.AnimContext);
			if (!AnimInstance)
			{
				UE_LOGF(LogPoseSearch, Error, "UPoseSearchInteractionLibrary::MotionMatchMulti - provided AnimContext '%ls' is not an UAnimInstance. We currently support only UAnimInstance(s). UAF support is still WIP", *AnimContextRoles.AnimContext->GetName());
				return;
			}

			if (!AnimInstance->CurrentSkeleton)
			{
				UE_LOGF(LogPoseSearch, Error, "UPoseSearchInteractionLibrary::MotionMatchMulti - AnimInstance '%ls' CurrentSkeleton is null!", *AnimContextRoles.AnimContext->GetName());
				return;
			}

			const FPoseHistory*& PoseHistory = AnimContextToPoseHistory.Add(AnimContextRoles.AnimContext);
			if (!PoseHistory)
			{
				// @todo: improve this approach, perhaps promoting UAnimInstance::GetProxyOnAnyThread from protected to public
				// making sure there're no flying animation tasks when on game thread by calling GetProxyOnAnyThread so it's safe to access animinstance variables etc
				class UFinishFlyingAnimInstanceTasks : public UAnimInstance
				{
				public:
					static void Execute(UAnimInstance* AnimInstance)
					{
						static_cast<UFinishFlyingAnimInstanceTasks*>(AnimInstance)->GetProxyOnAnyThread<FAnimInstanceProxy>();
					}
				};
				UFinishFlyingAnimInstanceTasks::Execute(AnimInstance);

				if (const FAnimNode_PoseSearchHistoryCollector_Base* PoseHistoryNode = UPoseSearchLibrary::FindPoseHistoryNode(PoseHistoryName, AnimInstance))
				{
					PoseHistory = PoseHistoryNode->GetPoseHistoryPtr();
					if (!PoseHistory)
					{
						UE_LOGF(LogPoseSearch, Error, "UPoseSearchInteractionLibrary::MotionMatchMulti - Couldn't find a valid pose history in the pose history node '%ls' for AnimContext '%ls'", *PoseHistoryName.ToString(), *AnimContextRoles.AnimContext->GetName());
						return;
					}
				}
				else
				{
					UE_LOGF(LogPoseSearch, Error, "UPoseSearchInteractionLibrary::MotionMatchMulti - Couldn't find pose history node with name '%ls' for AnimContext '%ls'", *PoseHistoryName.ToString(), *AnimContextRoles.AnimContext->GetName());
					return;
				}
			}

			UniqueRoles.Reset();
			for (const FRole& Role : AnimContextRoles.Roles)
			{
				if (!DatabaseRoles.Contains(Role))
				{
					UE_LOGF(LogPoseSearch, Error, "UPoseSearchInteractionLibrary::MotionMatchMulti - found unsupported Role '%ls' requested by AnimContext '%ls' for database '%ls' in MotionMatchMultiQuery", *Role.ToString(), *AnimContextRoles.AnimContext->GetName(), *MotionMatchMultiQuery.Database->GetName());
					return;
				}

				bool bRoleAlreadyInSet = false;
				UniqueRoles.Add(Role, &bRoleAlreadyInSet);
				if (bRoleAlreadyInSet)
				{
					UE_LOGF(LogPoseSearch, Error, "UPoseSearchInteractionLibrary::MotionMatchMulti - found duplicated Role '%ls' for AnimContext '%ls' for database '%ls' in MotionMatchMultiQuery", *Role.ToString(), *AnimContextRoles.AnimContext->GetName(), *MotionMatchMultiQuery.Database->GetName());
					return;
				}

				RoledAnimContexts.Add({ AnimContextRoles.AnimContext, Role });
			}
		}

		// generating all the valid permutations for RoledAnimContexts to compile all the possible Searches. Using AnimContextToPoseHistory to map contexts to their pose history
		const int32 CombinationCardinality = RoledSkeletons.Num();
		GenerateCombinations(RoledAnimContexts.Num(), CombinationCardinality,
			// Combination is an array of indexes in RoledAnimContexts: 0 <= Combination[i] < RoledAnimContexts.Num()
			[&RoledAnimContexts, &Searches, &MotionMatchMultiQuery, &AnimContextToPoseHistory](const TConstArrayView<int32> Combination)
			{
				// CombinationCardinality represents the number of roles as well as the number interacting AnimContext(s) (ultimately number of Characters involved in the interaction)
				const int32 CombinationCardinality = Combination.Num();

				FRoleSet CombinationRoles;
				FAnimContextSet CombinationAnimContexts;
				for (int32 CombinationIndex = 0; CombinationIndex < CombinationCardinality; ++CombinationIndex)
				{
					const FRoledAnimContext& RoledAnimContext = RoledAnimContexts[Combination[CombinationIndex]];
					CombinationAnimContexts.Add(RoledAnimContext.Key);
					CombinationRoles.Add(RoledAnimContext.Value);
				}

				// do we have all the roles and are all the AnimContext(s) unique?
				// Trying to avoid matching one character with itself covering for multiple roles, or arrin a search without ALL the roles
				if (CombinationAnimContexts.Num() == CombinationCardinality && CombinationRoles.Num() == CombinationCardinality)
				{
					FSearch& Search = Searches.AddDefaulted_GetRef();
					Search.Database = MotionMatchMultiQuery.Database;

					for (int32 CombinationIndex = 0; CombinationIndex < CombinationCardinality; ++CombinationIndex)
					{
						const FRoledAnimContext& RoledAnimContext = RoledAnimContexts[Combination[CombinationIndex]];
						Search.AnimContexts.Add(RoledAnimContext.Key);
						Search.Roles.Add(RoledAnimContext.Value);
						Search.PoseHistories.Add(AnimContextToPoseHistory[RoledAnimContext.Key]);
					}
				}
			});
	}

	if (Searches.IsEmpty())
	{
		UE_LOGF(LogPoseSearch, Warning, "UPoseSearchInteractionLibrary::MotionMatchMulti - no searches to perform? double check your inputs");
		return;
	}

	// performing all MotionMatch Searches in parallel
	ParallelFor(Searches.Num(), [&Searches, &ContinuingProperties](const int32 SearchIndex)
		{
			FSearch& Search = Searches[SearchIndex];
			const TArrayView<const UObject*> AssetsToSearch = MakeArrayView((const UObject**)&Search.Database, 1);
			Search.Result = UPoseSearchLibrary::MotionMatch(Search.AnimContexts, Search.Roles, Search.PoseHistories, AssetsToSearch, ContinuingProperties, FPoseSearchFutureProperties(), FPoseSearchEvent());
		}, ParallelForFlags);

	// sorting the searches:
	// - highest number of roles (interacting characters) first  
	// - best score otherwise (lowest SearchA.Result.PoseCost)
	// - invalid searches last (to avoid invalid searches with more roles to win against valid searches with less roles)
	Searches.StableSort([](const FSearch& SearchA, const FSearch& SearchB)
		{
			const bool IsValidA = SearchA.Result.IsValid();
			const bool IsValidB = SearchB.Result.IsValid();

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

			const int32 NumRolesA = SearchA.Roles.Num();
			const int32 NumRolesB = SearchB.Roles.Num();

			if (NumRolesA > NumRolesB)
			{
				return true;
			}

			if (NumRolesA < NumRolesB)
			{
				return false;
			}

			return SearchA.Result.PoseCost < SearchB.Result.PoseCost;
		});

	// populating Results by allocating AnimContexts starting by the best searches
	// @todo: we should add differnt policies, like minimizing the overall score of the searches, or others..
	FStackAssetSet VisitedAnimContexts;
	for (const FSearch& Search : Searches)
	{
		if (!Search.Result.IsValid())
		{
			// only invalid results from now on, since Searches is sorted. We can break the loop
			break;
		}

		if (VisitedAnimContexts.ContainsAnyOf(Search.AnimContexts))
		{
			// AnimContext has already been assigned to a different interaction. skipping this search
			continue;
		}

		const FSearchIndexAsset* SearchIndexAsset = Search.Result.GetSearchIndexAsset();
		if (!SearchIndexAsset)
		{
			UE_LOGF(LogPoseSearch, Error, "UPoseSearchInteractionLibrary::MotionMatchMulti - null search FSearchIndexAsset");
			continue;
		}

		const UPoseSearchDatabase* Database = Search.Result.Database.Get();
		check(Database);

		const FPoseSearchDatabaseAnimationAssetBase* DatabaseAsset = Database->GetDatabaseAnimationAsset(SearchIndexAsset->GetSourceAssetIdx());
		if (!ensure(DatabaseAsset))
		{
			UE_LOGF(LogPoseSearch, Error, "UPoseSearchInteractionLibrary::MotionMatchMulti - null search FPoseSearchDatabaseAnimationAssetBase");
			continue;
		}

		UMultiAnimAsset* MultiAnimAsset = Cast<UMultiAnimAsset>(DatabaseAsset->GetAnimationAsset());
		if (!ensure(MultiAnimAsset))
		{
			UE_LOGF(LogPoseSearch, Error, "UPoseSearchInteractionLibrary::MotionMatchMulti - null search UMultiAnimAsset");
			continue;
		}

		// populating VisitedAnimContexts to invalidate subsequent searches containing Search.AnimContexts
		VisitedAnimContexts.Append(Search.AnimContexts);

		const int32 NumRoles = MultiAnimAsset->GetNumRoles();

		// adding the first result for this search
		FPoseSearchBlueprintResult& FirstResult = Results.AddDefaulted_GetRef();

		FirstResult.SelectedAnim = MultiAnimAsset;
		FirstResult.SelectedTime = Search.Result.GetAssetTime();
		FirstResult.bIsContinuingPoseSearch = Search.Result.bIsContinuingPoseSearch;
		FirstResult.WantedPlayRate = 1.f;
		FirstResult.bLoop = SearchIndexAsset->IsLooping();
		FirstResult.bIsMirrored = SearchIndexAsset->IsMirrored();
		FirstResult.BlendParameters = SearchIndexAsset->GetBlendParameters();
		FirstResult.SelectedDatabase = Database;
		FirstResult.SearchCost = Search.Result.PoseCost;
		FirstResult.Role = Search.Roles[0];
		FirstResult.bIsInteraction = true;
		FirstResult.ActorRootTransforms.SetNum(NumRoles);
		FirstResult.ActorRootBoneTransforms.SetNum(NumRoles);
		FirstResult.AnimContexts.SetNum(NumRoles);
				
		const FRoleToIndex RoleToIndex = MakeRoleToIndex(Search.Roles);

		for (int32 MultiAnimAssetRoleIndex = 0; MultiAnimAssetRoleIndex < NumRoles; ++MultiAnimAssetRoleIndex)
		{
			const FRole MultiAnimAssetRole = MultiAnimAsset->GetRole(MultiAnimAssetRoleIndex);
			const int32 RoleIndex = RoleToIndex.FindChecked(MultiAnimAssetRole);
			const IPoseHistory* PoseHistory = Search.PoseHistories[RoleIndex];
			check(PoseHistory);

			const USkeleton* Skeleton = GetContextSkeleton(Search.AnimContexts[RoleIndex], false);

			PoseHistory->GetTransformAtTime(0.f, FirstResult.ActorRootTransforms[MultiAnimAssetRoleIndex], Skeleton, ComponentSpaceIndexType, WorldSpaceIndexType);
			PoseHistory->GetTransformAtTime(0.f, FirstResult.ActorRootBoneTransforms[MultiAnimAssetRoleIndex], Skeleton, RootBoneIndexType, ComponentSpaceIndexType);

			FirstResult.AnimContexts[MultiAnimAssetRoleIndex] = Search.AnimContexts[RoleIndex];
		}

		FirstResult.Role = MultiAnimAsset->GetRole(0);
		FirstResult.RoleIndex = 0;

		// adding the other results for the other roles for this search
		for (int32 MultiAnimAssetRoleIndex = 1; MultiAnimAssetRoleIndex < NumRoles; ++MultiAnimAssetRoleIndex)
		{
			FPoseSearchBlueprintResult& OtherResult = Results.AddDefaulted_GetRef();
			OtherResult = FirstResult;
			OtherResult.Role = MultiAnimAsset->GetRole(MultiAnimAssetRoleIndex);
			OtherResult.RoleIndex = MultiAnimAssetRoleIndex;
		}
	}
}