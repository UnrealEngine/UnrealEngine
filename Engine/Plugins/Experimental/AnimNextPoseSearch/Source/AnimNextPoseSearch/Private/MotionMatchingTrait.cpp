// Copyright Epic Games, Inc. All Rights Reserved.

#include "MotionMatchingTrait.h"
#include "Animation/AnimSequence.h"
#include "DataInterface/DataInterfaceStructAdapter.h"
#include "IPoseHistory.h"
#include "PlayAnim/PlayAnimRequest.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "TraitInterfaces/IBlendStack.h"

namespace UE::AnimNext
{
	AUTO_REGISTER_ANIM_TRAIT(FMotionMatchingTrait)

	#define TRAIT_INTERFACE_ENUMERATOR(GeneratorMacro) \
		GeneratorMacro(IUpdate) \

	// Trait implementation boilerplate
	GENERATE_ANIM_TRAIT_IMPLEMENTATION(FMotionMatchingTrait, TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_EVENT_ENUMERATOR)
	#undef TRAIT_INTERFACE_ENUMERATOR

	void FMotionMatchingTrait::PreUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
	{
		using namespace UE::PoseSearch;

		IUpdate::PreUpdate(Context, Binding, TraitState);

		TTraitBinding<IBlendStack> BlendStackBinding;
		if (!Binding.GetStackInterface(BlendStackBinding))
		{
			// @todo: LOG badness
			return;
		}

		TTraitBinding<IPoseHistory> PoseHistoryTrait;
		if (!Binding.GetStackInterface(PoseHistoryTrait))
		{
			// @todo: LOG badness
			return;
		}

		const UE::PoseSearch::IPoseHistory* PoseHistory = PoseHistoryTrait.GetPoseHistory(Context);
		if (!PoseHistory)
		{
			// @todo: LOG badness
			return;
		}

		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
		check(SharedData);

		//FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		//check(InstanceData);

		TArray<const UObject*> AssetsToSearch;
		if (const UObject* DataBaseToSearch = SharedData->GetDatabase(Binding))
		{
			AssetsToSearch.Add(DataBaseToSearch);
		}

		if (AssetsToSearch.IsEmpty())
		{
			// @todo: LOG badness
			return;
		}

		IBlendStack::FGraphRequestPtr ActiveGraphRequest;
		BlendStackBinding.GetActiveGraph(Context, ActiveGraphRequest);

		FPoseSearchContinuingProperties ContinuingProperties;
		if (ActiveGraphRequest)
		{
			check(ActiveGraphRequest->AnimationGraph);

			for (const FInstancedStruct& Payload : ActiveGraphRequest->Payloads)
			{
				if (const FAnimNextPlayAnimPayload* PlayAnimPayload = Payload.GetPtr<FAnimNextPlayAnimPayload>())
				{
					ContinuingProperties.PlayingAsset = PlayAnimPayload->AnimationObject;

					// it'd be nice to be able to have the value from the boud payload instead of having to ask to the ITimeline
					// ContinuingProperties.PlayingAssetAccumulatedTime = PlayAnimPayload->StartPosition;
					
					TTraitBinding<ITimeline> TimelineTrait;
					if (Binding.GetStackInterface(TimelineTrait))
					{
						const FTimelineProgress TimelineProgress = TimelineTrait.GetProgress(Context);
						ContinuingProperties.PlayingAssetAccumulatedTime = TimelineProgress.GetPosition();
					}

					break;
				}
			}
		}

		const UObject* AnimContext = nullptr;
		if (const FAnimNextModuleInstance* ModuleInstance = Context.GetRootGraphInstance().GetModuleInstance())
		{
			AnimContext = ModuleInstance->Object;
		}

		const TArrayView<const UObject*> AnimContexts = MakeArrayView(&AnimContext, 1);
		const TArrayView<const FRole> Roles = MakeArrayView(&DefaultRole, 1);
		const TArrayView<const UE::PoseSearch::IPoseHistory*> PoseHistories = MakeArrayView(&PoseHistory, 1);
		const FPoseSearchFutureProperties FutureProperties;

		const FSearchResult SearchResult = UPoseSearchLibrary::MotionMatch(AnimContexts, Roles, PoseHistories,  AssetsToSearch, ContinuingProperties, FutureProperties);
		if (!SearchResult.bIsContinuingPoseSearch)
		{
			if (const UE::PoseSearch::FSearchIndexAsset* SearchIndexAsset = SearchResult.GetSearchIndexAsset())
			{
				if (const FPoseSearchDatabaseAnimationAssetBase* DatabaseAnimationAssetBase = SearchResult.Database->GetDatabaseAnimationAsset<FPoseSearchDatabaseAnimationAssetBase>(*SearchIndexAsset))
				{
					if (UAnimSequence* AnimSequence = Cast<UAnimSequence>(DatabaseAnimationAssetBase->GetAnimationAsset()))
					{
						UE::AnimNext::IBlendStack::FGraphRequest NewGraphRequest;
						NewGraphRequest.BlendArgs = SharedData->BlendArguments;
						NewGraphRequest.AnimationGraph = SharedData->AnimationGraph;

						FInstancedStruct& NewPayload = NewGraphRequest.Payloads.AddDefaulted_GetRef();
						NewPayload.InitializeAs<FAnimNextPlayAnimPayload>();
						FAnimNextPlayAnimPayload& NewPlayAnimPayload = NewPayload.GetMutable<FAnimNextPlayAnimPayload>();
						NewPlayAnimPayload.AnimationObject = AnimSequence;
						NewPlayAnimPayload.PlayRate = 1.f;
						NewPlayAnimPayload.StartPosition = SearchResult.AssetTime;
						NewPlayAnimPayload.IsLooping = SearchIndexAsset->IsLooping();

						BlendStackBinding.PushGraph(Context, MoveTemp(NewGraphRequest));
					}
				}
			}
		}
	}
}
