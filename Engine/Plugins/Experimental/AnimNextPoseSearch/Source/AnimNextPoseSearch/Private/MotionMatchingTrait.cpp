// Copyright Epic Games, Inc. All Rights Reserved.

#include "MotionMatchingTrait.h"

#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"
#include "AnimNextAnimGraphSettings.h"
#include "DataInterface/DataInterfaceStructAdapter.h"
#include "Graph/AnimNextGraphInstance.h"
#include "GraphInterfaces/AnimNextNativeDataInterface_AnimSequencePlayer.h"
#include "GraphInterfaces/AnimNextNativeDataInterface_BlendSpacePlayer.h"
#include "IPoseHistory.h"
#include "Module/AnimNextModuleInstance.h"
#include "PoseSearch/MultiAnimAsset.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "PoseSearch/PoseSearchDerivedData.h"
#include "PoseSearch/PoseSearchSchema.h"
#include "TraitInterfaces/IBlendStack.h"
#include "TraitInterfaces/IGraphFactory.h"
#include "TraitInterfaces/ITimeline.h"

#if ENABLE_ANIM_DEBUG
namespace UE::Private
{
	enum EPlayRateState : int8
	{
		Disabled = 0,
		Enabled = 1,
		PoseSearchOnly = 2
	};
} // namespace UE::Private

static int32 GVarAnimNextMotionMatchingPlayRateEnabled = UE::Private::EPlayRateState::Enabled;
static FAutoConsoleVariableRef CVarAnimNextMotionMatchingPlayRateEnabled(
	TEXT("a.AnimNext.MotionMatchingTrait.DebugPlayRateEnabled"),
	GVarAnimNextMotionMatchingPlayRateEnabled,
	TEXT("Toggles if PlayRate is used in motion matching. Same as setting PlayRate to (1,1) when disabled.\n")
	TEXT("0: Completely disable PlayRate usage.\n")
	TEXT("1: Enable all usages of PlayRate.\n")
	TEXT("2: Enable PlayRate in PoseSeach only (Not used in actual playback).\n")
);
#endif // ENABLE_ANIM_DEBUG

namespace UE::AnimNext
{
	AUTO_REGISTER_ANIM_TRAIT(FMotionMatchingTrait)

	#define TRAIT_INTERFACE_ENUMERATOR(GeneratorMacro) \
		GeneratorMacro(IUpdate) \

	// Trait implementation boilerplate
	GENERATE_ANIM_TRAIT_IMPLEMENTATION(FMotionMatchingTrait, TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_EVENT_ENUMERATOR)
	#undef TRAIT_INTERFACE_ENUMERATOR

	void FMotionMatchingTrait::OnBecomeRelevant(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
	{
		IUpdate::OnBecomeRelevant(Context, Binding, TraitState);

		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		check(InstanceData);
	}

	void FMotionMatchingTrait::PreUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
	{
		using namespace UE::PoseSearch;

		IUpdate::PreUpdate(Context, Binding, TraitState);

		TTraitBinding<IBlendStack> BlendStackBinding;
		if (!Binding.GetStackInterface(BlendStackBinding))
		{
			UE_LOG(LogPoseSearch, Error, TEXT("FMotionMatchingTrait::PreUpdate, missing IBlendStack"));
			return;
		}

		TTraitBinding<IPoseHistory> PoseHistoryTrait;
		if (!Binding.GetStackInterface(PoseHistoryTrait))
		{
			UE_LOG(LogPoseSearch, Error, TEXT("FMotionMatchingTrait::PreUpdate, missing IPoseHistory"));
			return;
		}

		TTraitBinding<ITimeline> TimelineTrait;
		if (!Binding.GetStackInterface(TimelineTrait))
		{
			UE_LOG(LogPoseSearch, Error, TEXT("FMotionMatchingTrait::PreUpdate, missing ITimeline"));
			return;
		}

		const UE::PoseSearch::IPoseHistory* PoseHistory = PoseHistoryTrait.GetPoseHistory(Context);
		if (!PoseHistory)
		{
			UE_LOG(LogPoseSearch, Error, TEXT("FMotionMatchingTrait::PreUpdate, missing IPoseHistory"));
			return;
		}

		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
		check(SharedData);

		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		check(InstanceData);
		FMotionMatchingState& MotionMatchingState = InstanceData->MotionMatchingState;
		FPoseSearchInteractionBlueprintResult& MotionMatchingInteractionState = InstanceData->MotionMatchingInteractionState;

		bool bNeedsReset = false;
#if WITH_EDITOR
		if (EAsyncBuildIndexResult::Success != FAsyncPoseSearchDatabasesManagement::RequestAsyncBuildIndex(MotionMatchingState.CurrentSearchResult.Database.Get(), ERequestAsyncBuildFlag::ContinueRequest))
		{
			bNeedsReset = true;
		}
		// in case this node is not updated, and MotionMatchingState.CurrentSearchResult.Database gets modified, we could end up with CurrentSearchResult being out of synch with the updated database, so we need to reset the state
		else if (MotionMatchingState.CurrentSearchResult.IsValid() && MotionMatchingState.CurrentSearchResult.PoseIdx >= MotionMatchingState.CurrentSearchResult.Database->GetSearchIndex().GetNumPoses())
		{
			bNeedsReset = true;
		}
	#endif // WITH_EDITOR

		// If we just became relevant and haven't been initialized yet, then reset motion matching state, otherwise update the asset time using the player node.
		if (bNeedsReset)
		{
			MotionMatchingState.Reset();
			MotionMatchingInteractionState = FPoseSearchInteractionBlueprintResult();

			// @todo: implement me!
			//BlendStackBinding.ResetBlendStack();
		}
		else
		{
			// We adjust the motion matching state asset time to the current player node's asset time. This is done 
			// because the player node may have ticked more or less time than we expected due to variable dt or the 
			// dynamic playback rate adjustment and as such the motion matching state does not update by itself
			const FTimelineState TimelineState = TimelineTrait.GetState(Context);
			float TimelinePosition = TimelineState.GetPosition();

			// @TODO: This is a hack, since we don't have a way to get the normalized timeline of a blendspace yet (pending syncing...?)
			if (const UE::PoseSearch::FSearchIndexAsset* SearchIndexAsset = MotionMatchingState.CurrentSearchResult.GetSearchIndexAsset())
			{
				if (const FPoseSearchDatabaseAnimationAssetBase* DatabaseAnimationAssetBase = MotionMatchingState.CurrentSearchResult.Database->GetDatabaseAnimationAsset<FPoseSearchDatabaseAnimationAssetBase>(*SearchIndexAsset))
				{
					const UObject* AnimationAsset = DatabaseAnimationAssetBase->GetAnimationAsset();
					if (const UBlendSpace* BlendSpace = Cast<UBlendSpace>(AnimationAsset))
					{
						// Convert to normalized time.
						const float TimelineDuration = TimelineState.GetDuration();
						if (TimelineDuration > 0.0f)
						{
                            // NOTE: This doesn't work because AnimNext normalized time does not much database indexing normalized time.
							TimelinePosition /= TimelineState.GetDuration();
						}
					}
				}
			}

			MotionMatchingState.AdjustAssetTime(TimelinePosition);
			MotionMatchingInteractionState.SelectedTime = TimelinePosition;
		}

		const UObject* AnimationAsset = nullptr;
		float AssetTime = 0.f;
		float WantedPlayRate = 1.f;
		bool bLoop = false;
		FVector BlendSpaceParameters = FVector::ZeroVector;

		const UObject* AnimContext = nullptr;
		if (const FAnimNextModuleInstance* ModuleInstance = Context.GetRootGraphInstance().GetModuleInstance())
		{
			AnimContext = ModuleInstance->GetObject();
		}

		const TArray<FPoseSearchInteractionAvailability>& Availabilities = SharedData->GetAvailabilities(Binding);
		if (Availabilities.IsEmpty())
		{
			MotionMatchingInteractionState = FPoseSearchInteractionBlueprintResult();
		}
		else
		{
			// WIP motion matched interactions
			CheckInteractionThreadSafety(AnimContext);

			// we're NOT providing the UMultiAnimAsset here, relying on the interaction subsystem to resolve the ContinuingProperties properly
			FPoseSearchContinuingProperties ContinuingProperties;
			ContinuingProperties.PlayingAsset = MotionMatchingInteractionState.SelectedAnimation; // GetAnimAsset();
			ContinuingProperties.PlayingAssetAccumulatedTime = MotionMatchingInteractionState.SelectedTime;

			MotionMatchingInteractionState = UPoseSearchInteractionLibrary::MotionMatchInteraction(Availabilities, AnimContext, ContinuingProperties, PoseHistory, SharedData->GetbValidateResultAgainstAvailabilities(Binding));
			check(MotionMatchingInteractionState.ActorRootTransforms.Num() == MotionMatchingInteractionState.ActorRootBoneTransforms.Num());
		}

		if (MotionMatchingInteractionState.SelectedAnimation)
		{
			if (!MotionMatchingInteractionState.bIsContinuingPoseSearch)
			{
				if (const UMultiAnimAsset* MultiAnimAsset = Cast<UMultiAnimAsset>(MotionMatchingInteractionState.SelectedAnimation))
				{
					AnimationAsset = MultiAnimAsset->GetAnimationAsset(MotionMatchingInteractionState.Role);
				}
				else if (UAnimationAsset* SingleAnimAsset = Cast<UAnimationAsset>(MotionMatchingInteractionState.SelectedAnimation))
				{
					AnimationAsset = SingleAnimAsset;
				}
			}
			AssetTime = MotionMatchingInteractionState.SelectedTime;
			WantedPlayRate = MotionMatchingInteractionState.WantedPlayRate;
			bLoop = MotionMatchingInteractionState.bLoop;
			BlendSpaceParameters = MotionMatchingInteractionState.BlendParameters;

			MotionMatchingState.Reset();
		}
		else
		{
			const TConstArrayView<TObjectPtr<const UPoseSearchDatabase>> DatabasesToSearch = SharedData->GetDatabases(Binding);
			if (DatabasesToSearch.IsEmpty())
			{
				UE_LOG(LogPoseSearch, Error, TEXT("FMotionMatchingTrait::PreUpdate, No database assets provided for motion matching."));
			}
			else
			{
				const float DeltaTime = TraitState.GetDeltaTime();
				FFloatInterval PoseSearchPlayRate = SharedData->GetPlayRate(Binding);
#if ENABLE_ANIM_DEBUG
				bool bPoseSearchPlayRateEnabled = GVarAnimNextMotionMatchingPlayRateEnabled == UE::Private::EPlayRateState::Enabled || GVarAnimNextMotionMatchingPlayRateEnabled == UE::Private::EPlayRateState::PoseSearchOnly;
				PoseSearchPlayRate = bPoseSearchPlayRateEnabled ? PoseSearchPlayRate : FFloatInterval(1.f, 1.f);
#endif // ENABLE_ANIM_DEBUG

				UPoseSearchLibrary::UpdateMotionMatchingState(
					AnimContext,
					PoseHistory,
					DatabasesToSearch,
					DeltaTime,
					SharedData->GetPoseJumpThresholdTime(Binding),
					SharedData->GetPoseReselectHistory(Binding),
					SharedData->GetbShouldSearch(Binding) ? SharedData->GetSearchThrottleTime(Binding) : UE_BIG_NUMBER,
					PoseSearchPlayRate,
					MotionMatchingState,
					SharedData->GetNextUpdateInterruptMode(Binding),
					SharedData->GetbShouldUseCachedChannelData(Binding)
					// @todo: add debug drawing suport
	//#if ENABLE_ANIM_DEBUG
	//				, CVarAnimNodeMotionMatchingDrawQuery.GetValueOnAnyThread()
	//				, CVarAnimNodeMotionMatchingDrawCurResult.GetValueOnAnyThread()
	//#endif // ENABLE_ANIM_DEBUG
				);
				WantedPlayRate = MotionMatchingState.WantedPlayRate;
			}

			const bool bJumpToPose = MotionMatchingState.CurrentSearchResult.IsValid() && !MotionMatchingState.CurrentSearchResult.bIsContinuingPoseSearch;
			if (bJumpToPose)
			{
				if (const UE::PoseSearch::FSearchIndexAsset* SearchIndexAsset = MotionMatchingState.CurrentSearchResult.GetSearchIndexAsset())
				{
					const UPoseSearchDatabase* Database = MotionMatchingState.CurrentSearchResult.Database.Get();
					if (const FPoseSearchDatabaseAnimationAssetBase* DatabaseAnimationAssetBase = Database->GetDatabaseAnimationAsset<FPoseSearchDatabaseAnimationAssetBase>(*SearchIndexAsset))
					{
						AnimationAsset = DatabaseAnimationAssetBase->GetAnimationAssetForRole(Database->Schema->GetDefaultRole());
						AssetTime = MotionMatchingState.CurrentSearchResult.AssetTime;
						bLoop = SearchIndexAsset->IsLooping();
						BlendSpaceParameters = SearchIndexAsset->GetBlendParameters();
					}
				}
			}
		}

		float DesiredPlayRate = WantedPlayRate;
#if ENABLE_ANIM_DEBUG
		DesiredPlayRate = GVarAnimNextMotionMatchingPlayRateEnabled == UE::Private::EPlayRateState::Enabled ? DesiredPlayRate : 1.0f;
#endif // ENABLE_ANIM_DEBUG

		if (AnimationAsset)
		{
			UE::AnimNext::IBlendStack::FGraphRequest NewGraphRequest;
			NewGraphRequest.BlendArgs = SharedData->BlendArguments;

			const UAnimNextAnimationGraph* AnimationGraph = IGraphFactory::GetGraphFromObjectWithFallback(Context, Binding, AnimationAsset);
			if(AnimationGraph != nullptr)
			{
				// Create a default 'native data interface' payload via which we expect to communicate with the graph 
				FInstancedStruct NewPayload;
				// @TODO: Support asset->playload mapping in a more data-driven way
				if (AnimationAsset->IsA<UBlendSpace>())
				{
					NewPayload.InitializeAs<FAnimNextNativeDataInterface_BlendSpacePlayer>();
					FAnimNextNativeDataInterface_BlendSpacePlayer& NewNativeInterface = NewPayload.GetMutable<FAnimNextNativeDataInterface_BlendSpacePlayer>();
					NewNativeInterface.BlendSpace = Cast<UBlendSpace>(AnimationAsset);
					
					NewNativeInterface.XAxisSamplePoint = BlendSpaceParameters.X;
					NewNativeInterface.YAxisSamplePoint = BlendSpaceParameters.Y;

					NewNativeInterface.PlayRate = DesiredPlayRate;
					NewNativeInterface.StartPosition = MotionMatchingState.CurrentSearchResult.AssetTime;
					NewNativeInterface.bLoop = bLoop;
				}
				else
				{
					NewPayload.InitializeAs<FAnimNextNativeDataInterface_AnimSequencePlayer>();
					FAnimNextNativeDataInterface_AnimSequencePlayer& NewNativeInterface = NewPayload.GetMutable<FAnimNextNativeDataInterface_AnimSequencePlayer>();
					NewNativeInterface.AnimSequence = Cast<UAnimSequence>(AnimationAsset);
					NewNativeInterface.PlayRate = DesiredPlayRate;
					NewNativeInterface.StartPosition = MotionMatchingState.CurrentSearchResult.AssetTime;
					NewNativeInterface.Loop = bLoop;
				}

				NewGraphRequest.GraphPayload.AddNative(MoveTemp(NewPayload));

				IPayloadFactory::GetPayloadForGraphWithFallback(Context, Binding, AnimationAsset, AnimationGraph, NewGraphRequest.GraphPayload);

				NewGraphRequest.AnimationGraph = AnimationGraph;

				BlendStackBinding.PushGraph(Context, MoveTemp(NewGraphRequest));
			}
		}

		// @TODO: This should be automatic and not manually piped per asset type.
		// Sync latest motion matching state to current graph
		IBlendStack::FGraphRequestPtr ActiveGraphRequest;
		BlendStackBinding.GetActiveGraph(Context, ActiveGraphRequest);

		if (ActiveGraphRequest)
		{
			check(ActiveGraphRequest->AnimationGraph);
			for (FStructView& Payload : ActiveGraphRequest->GraphPayload.Get())
			{
				if (FAnimNextNativeDataInterface_AnimSequencePlayer* PlayAnimPayload = Payload.GetPtr<FAnimNextNativeDataInterface_AnimSequencePlayer>())
				{
					PlayAnimPayload->PlayRate = DesiredPlayRate;
					break;
				}
				else if (FAnimNextNativeDataInterface_BlendSpacePlayer* BlendSpacePayload = Payload.GetPtr<FAnimNextNativeDataInterface_BlendSpacePlayer>())
				{
					BlendSpacePayload->PlayRate = DesiredPlayRate;
					if (SharedData->GetbUpdateBlendSpaceInputs(Binding))
					{
						BlendSpacePayload->XAxisSamplePoint = SharedData->GetXAxisSamplePoint(Binding);
						BlendSpacePayload->YAxisSamplePoint = SharedData->GetYAxisSamplePoint(Binding);
					}
					break;
				}
			}
		}
	}
}
