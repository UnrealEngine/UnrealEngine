// Copyright Epic Games, Inc. All Rights Reserved.

#include "MotionMatchingTrait.h"
#include "Animation/AnimRootMotionProvider.h"
#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"
#include "AnimNextAnimGraphSettings.h"
#include "Component/AnimNextComponent.h"
#include "DataInterface/DataInterfaceStructAdapter.h"
#include "EvaluationVM/EvaluationVM.h"
#include "Graph/AnimNextGraphInstance.h"
#include "GraphInterfaces/AnimNextNativeDataInterface_AnimSequencePlayer.h"
#include "GraphInterfaces/AnimNextNativeDataInterface_BlendSpacePlayer.h"
#include "GraphInterfaces/AnimNextNativeDataInterface_SynchronizeUsingGroups.h"
#include "IPoseHistory.h"
#include "Module/AnimNextModuleInstance.h"
#include "Module/RigUnit_AnimNextModuleEvents.h"
#include "PoseSearch/MultiAnimAsset.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "PoseSearch/PoseSearchDerivedData.h"
#include "PoseSearch/PoseSearchInteractionUtils.h"
#include "PoseSearch/PoseSearchSchema.h"
#include "TraitInterfaces/IBlendStack.h"
#include "TraitInterfaces/IGraphFactory.h"
#include "TraitInterfaces/ITimeline.h"
#include "VisualLogger/VisualLogger.h"
#include "TraitCore/NodeInstance.h"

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

static bool GVarAnimNextMotionMatchingUseTimelineRealTime = false;
static FAutoConsoleVariableRef CVarAnimNextMotionMatchingUseTimelineRealTime(
	TEXT("a.AnimNext.MotionMatchingTrait.UseTimelineRealTime"),
	GVarAnimNextMotionMatchingUseTimelineRealTime,
	TEXT("Debug code to use the real time from the timeline rather the reconstructed normalized time for blend spaces to update the continuing pose")
);
#endif // ENABLE_ANIM_DEBUG

namespace UE::AnimNext
{
	AUTO_REGISTER_ANIM_TRAIT(FMotionMatchingTrait)

#define TRAIT_INTERFACE_ENUMERATOR(GeneratorMacro) \
		GeneratorMacro(IUpdate) \
		GeneratorMacro(IEvaluate) \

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

		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();

#if WITH_EDITOR
		if (InstanceData->bIsPostEvaluateBeingCalled)
		{
			InstanceData->bIsPostEvaluateBeingCalled = false;
		}
		else
		{
			UE_LOG(LogPoseSearch, Error, TEXT("FMotionMatchingTrait::PreUpdate, PostEvaluate has not being called last frame! Some trait in the TraitStack didn't propagate correctly the PostEvaluate!"));
		}
#endif // WITH_EDITOR

		TTraitBinding<IBlendStack> BlendStackBinding;
		if (!Binding.GetStackInterface(BlendStackBinding))
		{
			UE_LOG(LogPoseSearch, Error, TEXT("FMotionMatchingTrait::PreUpdate, missing IBlendStack"));
			return;
		}

		TTraitBinding<IPoseHistory> PoseHistoryTrait;
		if (!Context.GetScopedInterface<IPoseHistory>(PoseHistoryTrait))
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

		FMotionMatchingState& MotionMatchingState = InstanceData->MotionMatchingState;
		FPoseSearchBlueprintResult& MotionMatchingInteractionState = InstanceData->MotionMatchingInteractionState;

		const TArray<FPoseSearchInteractionAvailability>& Availabilities = SharedData->GetAvailabilities(Binding);
		if (Availabilities.IsEmpty())
		{
			MotionMatchingInteractionState = FPoseSearchBlueprintResult();
		}
		else
		{
			// WIP motion matched interactions
			CheckInteractionThreadSafety(AnimContext);

			// We adjust the MotionMatchingInteractionState time to the current player node's asset time. This is done 
			// because the player node may have ticked more or less time than we expected due to variable dt or the 
			// dynamic playback rate adjustment and as such the MotionMatchingInteractionState does not update by itself
			const FTimelineState TimelineState = TimelineTrait.GetState(Context);
			float TimelinePosition = TimelineState.GetPosition();

			// @TODO: This is a hack, since we don't have a way to get the normalized timeline of a blendspace yet (pending syncing...?)
			if (const UE::PoseSearch::FSearchIndexAsset* SearchIndexAsset = MotionMatchingState.CurrentSearchResult.GetSearchIndexAsset())
			{
				if (const UMultiAnimAsset* MultiAnimAsset = Cast<UMultiAnimAsset>(MotionMatchingInteractionState.SelectedAnim))
				{
					if (Cast<UBlendSpace>(MultiAnimAsset->GetAnimationAsset(MotionMatchingState.CurrentSearchResult.Database->Schema->GetDefaultRole())))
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

			// we're NOT providing the UMultiAnimAsset here, relying on the interaction subsystem to resolve the ContinuingProperties properly
			FPoseSearchContinuingProperties ContinuingProperties;
			ContinuingProperties.PlayingAsset = MotionMatchingInteractionState.SelectedAnim.Get(); // GetAnimAsset();
			ContinuingProperties.PlayingAssetAccumulatedTime = TimelinePosition;

			UPoseSearchInteractionLibrary::MotionMatchInteraction(MotionMatchingInteractionState, Availabilities, AnimContext, ContinuingProperties, FName(), PoseHistory, SharedData->GetbValidateResultAgainstAvailabilities(Binding));
			check(MotionMatchingInteractionState.ActorRootTransforms.Num() == MotionMatchingInteractionState.ActorRootBoneTransforms.Num());
		}

		if (MotionMatchingInteractionState.SelectedAnim != nullptr)
		{
			if (!MotionMatchingInteractionState.bIsContinuingPoseSearch)
			{
				if (const UMultiAnimAsset* MultiAnimAsset = Cast<UMultiAnimAsset>(MotionMatchingInteractionState.SelectedAnim))
				{
					AnimationAsset = MultiAnimAsset->GetAnimationAsset(MotionMatchingInteractionState.Role);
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
			// synchronizing with GetAccumulatedTime or resetting MotionMatchingState, and conditionally resetting FAnimNode_BlendStack_Standalone
			// @todo: implement this MotionMatchingState.Reset() condition for parity to FAnimNode_MotionMatching::UpdateAssetPlayer
			//if (bResetOnBecomingRelevant && UpdateCounter.HasEverBeenUpdated() && !UpdateCounter.WasSynchronizedCounter(Context.AnimInstanceProxy->GetUpdateCounter()))
			//{
			//	// If we just became relevant and haven't been initialized yet, then reset motion matching state, otherwise update the asset time using the player node.
			//	MotionMatchingState.Reset();
			//	FAnimNode_BlendStack_Standalone::Reset();
			//}
			//else 
			if (MotionMatchingState.CurrentSearchResult.Database == nullptr || MotionMatchingState.CurrentSearchResult.Database->Schema == nullptr)
			{
			}

#if WITH_EDITOR
			else if (EAsyncBuildIndexResult::Success != FAsyncPoseSearchDatabasesManagement::RequestAsyncBuildIndex(MotionMatchingState.CurrentSearchResult.Database.Get(), ERequestAsyncBuildFlag::ContinueRequest))
			{
				// MotionMatchingState.CurrentSearchResult.Database is indexing, and it's not safe to use its previous index properties cached in MotionMatchingState
				MotionMatchingState.Reset();
			}
			// in case this node is not updated, and MotionMatchingState.CurrentSearchResult.Database gets modified, we could end up with CurrentSearchResult being out of synch with the updated database, so we need to reset the state
			else if (MotionMatchingState.CurrentSearchResult.IsValid() && MotionMatchingState.CurrentSearchResult.PoseIdx >= MotionMatchingState.CurrentSearchResult.Database->GetSearchIndex().GetNumPoses())
			{
				// in case this node is not updated, and MotionMatchingState.CurrentSearchResult.Database gets modified, we could end up with
				// CurrentSearchResult being out of synch with the updated database, so we need to reset the state
				MotionMatchingState.Reset();
			}
#endif // WITH_EDITOR
			// @todo: implement this MotionMatchingState.Reset() condition for parity to FAnimNode_MotionMatching::UpdateAssetPlayer
			//else if (GetAnimAsset() != MotionMatchingState.CurrentSearchResult.GetCurrentResultAnimationAsset())
			//{
			//	// MotionMatchingState and blendstack are not in synch! MotionMatchingState thinks it's playing MotionMatchingState.CurrentSearchResult.GetCurrentResultAnimationAsset()
			//	// and blendstack thinks it's playing GetAnimAsset(). The two could have gone out of synch becasue or external blendstack requests, and so we reset the MotionMatchingState
			//	MotionMatchingState.Reset();
			//}
			else
			{
				// We adjust the MotionMatchingState asset time to the current player node's asset time. This is done 
				// because the player node may have ticked more or less time than we expected due to variable dt or the 
				// dynamic playback rate adjustment and as such the MotionMatchingState does not update by itself
				const FTimelineState TimelineState = TimelineTrait.GetState(Context);
				const float TimelineRealTime = TimelineState.GetPosition();
				float TimelineNormalizedTime = -1.f;

				bool bUseTimelineRealTime = false;
#if ENABLE_ANIM_DEBUG
				bUseTimelineRealTime = GVarAnimNextMotionMatchingUseTimelineRealTime;
#endif // ENABLE_ANIM_DEBUG

				if (bUseTimelineRealTime)
				{
					MotionMatchingState.CurrentSearchResult.UpdateWithRealTime(TimelineRealTime);
				}
				else
				{
					TimelineNormalizedTime = TimelineRealTime;

					// @todo: This is a hack, since we don't have a way to get the normalized timeline of a blendspace yet (pending syncing...?)
					if (const UE::PoseSearch::FSearchIndexAsset* SearchIndexAsset = MotionMatchingState.CurrentSearchResult.GetSearchIndexAsset())
					{
						if (const FPoseSearchDatabaseAnimationAssetBase* DatabaseAnimationAssetBase = MotionMatchingState.CurrentSearchResult.Database->GetDatabaseAnimationAsset<FPoseSearchDatabaseAnimationAssetBase>(*SearchIndexAsset))
						{
							if (Cast<UBlendSpace>(DatabaseAnimationAssetBase->GetAnimationAssetForRole(MotionMatchingState.CurrentSearchResult.Database->Schema->GetDefaultRole())))
							{
								// Convert to normalized time.
								const float TimelineDuration = TimelineState.GetDuration();
								if (TimelineDuration > 0.0f)
								{
									// NOTE: This doesn't work because AnimNext normalized time does not much database indexing normalized time.
									TimelineNormalizedTime /= TimelineDuration;
								}
							}
						}
					}

					MotionMatchingState.CurrentSearchResult.UpdateWithNormalizedTime(TimelineNormalizedTime);
				}

#if ENABLE_VISUAL_LOG
				if (FVisualLogger::IsRecording())
				{
					//const float AfterNormalize = TimelinePosition;
					const float AfterMotionMatchingStateStuff = MotionMatchingState.CurrentSearchResult.AssetTime;
					const FName AnimName = TimelineState.GetDebugName();
					const float Duration = TimelineState.GetDuration();
					static const TCHAR* LogName = TEXT("FMotionMatchingTrait");
					UE_VLOG(Context.GetHostObject(), LogName, Verbose, TEXT("TimelineRealTime: %f"), TimelineRealTime);
					UE_VLOG(Context.GetHostObject(), LogName, Verbose, TEXT("TimelineNormalizedTime: %f"), TimelineNormalizedTime);
					UE_VLOG(Context.GetHostObject(), LogName, Verbose, TEXT("AfterMotionMatchingStateStuff: %f"), AfterMotionMatchingStateStuff);
					UE_VLOG(Context.GetHostObject(), LogName, Verbose, TEXT("AnimName: %s"), *AnimName.ToString());
					UE_VLOG(Context.GetHostObject(), LogName, Verbose, TEXT("Duration: %f"), Duration);
				}
#endif
			}

			const TConstArrayView<TObjectPtr<const UPoseSearchDatabase>> DatabasesToSearch = SharedData->GetDatabases(Binding);
			if (DatabasesToSearch.IsEmpty())
			{
				// if we have availabilities, it's ok to have a FMotionMatchingTrait set up purely for interactions, without any other database to search! 
				if (Availabilities.IsEmpty())
				{
					UE_LOG(LogPoseSearch, Error, TEXT("FMotionMatchingTrait::PreUpdate, No database assets provided for motion matching."));
				}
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

			const UPoseSearchDatabase* Database = MotionMatchingState.CurrentSearchResult.Database.Get();
#if WITH_EDITOR
			// we need to validate if Database is not reindexing because of any possible throttling of the search!
			if (EAsyncBuildIndexResult::Success == FAsyncPoseSearchDatabasesManagement::RequestAsyncBuildIndex(Database, ERequestAsyncBuildFlag::ContinueRequest))
#endif // WITH_EDITOR
			{
				const bool bJumpToPose = MotionMatchingState.CurrentSearchResult.IsValid() && !MotionMatchingState.CurrentSearchResult.bIsContinuingPoseSearch;
				if (bJumpToPose)
				{
					if (const UE::PoseSearch::FSearchIndexAsset* SearchIndexAsset = MotionMatchingState.CurrentSearchResult.GetSearchIndexAsset())
					{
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
		}

		float DesiredPlayRate = WantedPlayRate;
#if ENABLE_ANIM_DEBUG
		DesiredPlayRate = GVarAnimNextMotionMatchingPlayRateEnabled == UE::Private::EPlayRateState::Enabled ? DesiredPlayRate : 1.0f;
#endif // ENABLE_ANIM_DEBUG

		if (AnimationAsset)
		{
			const bool bTrySkipBlendsForBlendSpaces = SharedData->GetbTrySkipBlendsForBlendSpaces(Binding);
			const bool bIsBlendSpace = AnimationAsset->IsA<UBlendSpace>();
			bool bSkipBlend = false;
			if (bIsBlendSpace && bTrySkipBlendsForBlendSpaces)
			{
				IBlendStack::FGraphRequestPtr ActiveGraphRequest;
				BlendStackBinding.GetActiveGraph(Context, ActiveGraphRequest);
				if (ActiveGraphRequest && (ActiveGraphRequest->FactoryObject == AnimationAsset))
				{
					check(ActiveGraphRequest->AnimationGraph);
					for (FStructView& Payload : ActiveGraphRequest->GraphPayload.Get())
					{
						if (FAnimNextNativeDataInterface_BlendSpacePlayer* BlendSpacePayload = Payload.GetPtr<FAnimNextNativeDataInterface_BlendSpacePlayer>())
						{
							const float MaxDeltaAssetTimeToTrySkipBlendsForBlendSpaces = SharedData->GetMaxDeltaAssetTimeToTrySkipBlendsForBlendSpaces(Binding);
							if (FMath::Abs(BlendSpacePayload->StartPosition - AssetTime) < MaxDeltaAssetTimeToTrySkipBlendsForBlendSpaces)
							{
								// If we're still on the same blend space, and we're updating blend space inputs dynamically, then DON'T BLEND.
								bSkipBlend = true;

								BlendSpacePayload->PlayRate = DesiredPlayRate;

								BlendSpacePayload->XAxisSamplePoint = BlendSpaceParameters.X;
								BlendSpacePayload->YAxisSamplePoint = BlendSpaceParameters.Y;
							}
							break;
						}
					}
				}
			}

			if (!bSkipBlend)
			{
				UE::AnimNext::IBlendStack::FGraphRequest NewGraphRequest;
				NewGraphRequest.BlendArgs = SharedData->BlendArguments;

				// Create a default 'native data interface' payload via which we expect to communicate with the graph 
				FAnimNextDataInterfacePayload GraphPayload;
				FInstancedStruct AssetPlayerPayload;
				// @TODO: Support asset->playload mapping in a more data-driven way
				if (bIsBlendSpace)
				{
					// Tell blendspace samples to synchronize among themselves, but not with anything else.
					FInstancedStruct SyncGroupPayload;
					auto& NativeInterface = SyncGroupPayload.InitializeAs<FAnimNextNativeDataInterface_SynchronizeUsingGroups>();
					NativeInterface.GroupName = NAME_None;
					NativeInterface.GroupRole = EAnimGroupSynchronizationRole::AlwaysFollower;
					NativeInterface.SyncMode = SharedData->GetSyncMode(Binding);
					NativeInterface.MatchSyncPoint = true;
					GraphPayload.AddNative(MoveTemp(SyncGroupPayload));

					FAnimNextNativeDataInterface_BlendSpacePlayer& NewNativeInterface = AssetPlayerPayload.InitializeAs<FAnimNextNativeDataInterface_BlendSpacePlayer>();
					NewNativeInterface.BlendSpace = Cast<UBlendSpace>(AnimationAsset);

					NewNativeInterface.XAxisSamplePoint = BlendSpaceParameters.X;
					NewNativeInterface.YAxisSamplePoint = BlendSpaceParameters.Y;

					NewNativeInterface.PlayRate = DesiredPlayRate;
					NewNativeInterface.StartPosition = AssetTime;
					NewNativeInterface.Loop = bLoop;
				}
				else
				{
					FAnimNextNativeDataInterface_AnimSequencePlayer& NewNativeInterface = AssetPlayerPayload.InitializeAs<FAnimNextNativeDataInterface_AnimSequencePlayer>();
					NewNativeInterface.AnimSequence = Cast<UAnimSequence>(AnimationAsset);
					NewNativeInterface.PlayRate = DesiredPlayRate;
					NewNativeInterface.StartPosition = AssetTime;
					NewNativeInterface.Loop = bLoop;
				}

				GraphPayload.AddNative(MoveTemp(AssetPlayerPayload));

				const UAnimNextAnimationGraph* AnimationGraph = IGraphFactory::GetGraphFromObjectWithFallback(Context, Binding, AnimationAsset, GraphPayload);
				if (AnimationGraph != nullptr)
				{
					NewGraphRequest.GraphPayload = MoveTemp(GraphPayload);
					NewGraphRequest.AnimationGraph = AnimationGraph;
					NewGraphRequest.FactoryObject = AnimationAsset;
					BlendStackBinding.PushGraph(Context, MoveTemp(NewGraphRequest));
				}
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
					
					// always updating the blend paramters if bUpdateBlendSpaceInputs
					if (SharedData->GetbUpdateBlendSpaceInputs(Binding))
					{
						BlendSpacePayload->XAxisSamplePoint = SharedData->GetXAxisSamplePoint(Binding);
						BlendSpacePayload->YAxisSamplePoint = SharedData->GetYAxisSamplePoint(Binding);
					}
					break;
				}
			}
		}

		PublishResults(Binding);

		// Motion Matching must finish updating before smoothers, otherwise we may request a blend after the smoother is done normalizing weights.
		IUpdate::PreUpdate(Context, Binding, TraitState);
	}

	void FMotionMatchingTrait::PublishResults(const TTraitBinding<IUpdate>& Binding) const
	{
		using namespace UE::PoseSearch;

		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		const FMotionMatchingState& MotionMatchingState = InstanceData->MotionMatchingState;
		const FPoseSearchBlueprintResult& MotionMatchingInteractionState = InstanceData->MotionMatchingInteractionState;

		FName ResultOutputVariableName = SharedData->GetMotionMatchingResultVariableName(Binding);
		if (ResultOutputVariableName == NAME_None)
		{
			return;
		}

		FPoseSearchBlueprintResult Result;

		const bool bIsMotionMatchingInteractionStateValid = MotionMatchingInteractionState.SelectedAnim != nullptr;
		const UPoseSearchDatabase* CurrentResultDatabase = bIsMotionMatchingInteractionStateValid ? MotionMatchingInteractionState.SelectedDatabase.Get() : MotionMatchingState.CurrentSearchResult.Database.Get();
		if (CurrentResultDatabase == nullptr || CurrentResultDatabase->Schema == nullptr)
		{
			// @todo: should we log a warning?
		}

#if WITH_EDITOR
		else if (EAsyncBuildIndexResult::Success != FAsyncPoseSearchDatabasesManagement::RequestAsyncBuildIndex(CurrentResultDatabase, ERequestAsyncBuildFlag::ContinueRequest))
		{
			UE_LOG(LogPoseSearch, Warning, TEXT("FMotionMatchingTrait::PreUpdate called while '%s' is indexing. returning an invalid result.."), *CurrentResultDatabase->GetName());
		}
		// in case this node is not updated, and MotionMatchingState.CurrentSearchResult.Database gets modified, we could end up with CurrentSearchResult being out of synch with the updated database, so we need to reset the state
		else if (!bIsMotionMatchingInteractionStateValid && MotionMatchingState.CurrentSearchResult.IsValid() && MotionMatchingState.CurrentSearchResult.PoseIdx >= MotionMatchingState.CurrentSearchResult.Database->GetSearchIndex().GetNumPoses())
		{
			UE_LOG(LogPoseSearch, Warning, TEXT("FMotionMatchingTrait::PreUpdate inconsistency between MotionMatchingState and '%s', probably because of stale MotionMatchingState after database got reindexed. returning an invalid result.."), *CurrentResultDatabase->GetName());
		}
#endif // WITH_EDITOR
		else if (bIsMotionMatchingInteractionStateValid)
		{
			Result = MotionMatchingInteractionState;
		}
		else if (const FSearchIndexAsset* SearchIndexAsset = MotionMatchingState.CurrentSearchResult.GetSearchIndexAsset())
		{
			if (const FPoseSearchDatabaseAnimationAssetBase* DatabaseAsset = CurrentResultDatabase->GetDatabaseAnimationAsset<FPoseSearchDatabaseAnimationAssetBase>(*SearchIndexAsset))
			{
				Result.SelectedAnim = DatabaseAsset->GetAnimationAsset();
				Result.SelectedTime = MotionMatchingState.CurrentSearchResult.AssetTime;
				Result.bIsContinuingPoseSearch = MotionMatchingState.CurrentSearchResult.bIsContinuingPoseSearch;
				Result.bLoop = SearchIndexAsset->IsLooping();
				Result.bIsMirrored = SearchIndexAsset->IsMirrored();
				Result.BlendParameters = SearchIndexAsset->GetBlendParameters();
				Result.SelectedDatabase = CurrentResultDatabase;
				Result.WantedPlayRate = MotionMatchingState.WantedPlayRate;
				Result.SearchCost = MotionMatchingState.CurrentSearchResult.PoseCost;
			}
		}

		FAnimNextModuleInstance* ModuleInstance = Binding.GetTraitPtr().GetNodeInstance()->GetOwner().GetModuleInstance();
		check(ModuleInstance);

		const FAnimNextModuleHandle ResultModuleHandle = SharedData->GetMotionMatchingResultModuleHandle(Binding);
		if (ResultModuleHandle.ModuleHandle.IsValid())
		{
			ModuleInstance->QueueTaskOnOtherModule(
				ResultModuleHandle.ModuleHandle,
				FRigUnit_AnimNextPrePhysicsEvent::DefaultEventName,
				[Result, ResultOutputVariableName](const UE::AnimNext::FModuleTaskContext& TaskContext)
				{
					FAnimNextModuleInstance* OtherModuleInstance = TaskContext.GetModuleInstance();
					if (OtherModuleInstance)
					{
						OtherModuleInstance->SetVariable(ResultOutputVariableName, Result);
					}
				},
				UE::AnimNext::ETaskRunLocation::Before);
		}
		else
		{
			ModuleInstance->SetVariable(ResultOutputVariableName, Result);
		}
	}

	void FMotionMatchingTrait::PostEvaluate(FEvaluateTraversalContext& Context, const TTraitBinding<IEvaluate>& Binding) const
	{
		using namespace UE::PoseSearch;

		IEvaluate::PostEvaluate(Context, Binding);

		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();

#if WITH_EDITOR
		if (InstanceData->bIsPostEvaluateBeingCalled)
		{
			UE_LOG(LogPoseSearch, Error, TEXT("FMotionMatchingTrait::PostEvaluate, PostEvaluate called without calling PreUpdate on this frame! Some trait in the TraitStack doesn't propagate correctly the PreUpdate!"));
		}
		else
		{
			InstanceData->bIsPostEvaluateBeingCalled = true;
		}
#endif // WITH_EDITOR

		// if it's not a multi character interaction we can skip the warping logic entirely
		if (InstanceData->MotionMatchingInteractionState.SelectedAnim == nullptr)
		{
			return;
		}

		const FPoseSearchBlueprintResult& CurrentResult = InstanceData->MotionMatchingInteractionState;
		if (const UMultiAnimAsset* MultiAnimAsset = Cast<UMultiAnimAsset>(CurrentResult.SelectedAnim))
		{
			const int32 CurrentResultRoleIndex = GetRoleIndex(MultiAnimAsset, CurrentResult.Role);
			if (CurrentResultRoleIndex != INDEX_NONE)
			{
				// @todo: WIP hacky, non thread safe (unless proper tick dependencies are in place) way to retrieve the mesh transform until we find a better way
				if (const FAnimNextModuleInstance* ModuleInstance = Context.GetRootGraphInstance().GetModuleInstance())
				{
					if (const UAnimNextComponent* AnimNextComponent = Cast<UAnimNextComponent>(ModuleInstance->GetObject()))
					{
						const AActor* Actor = AnimNextComponent->GetOwner();
						check(Actor);
						if (const USkeletalMeshComponent* SkeletalMeshComponent = Actor->GetComponentByClass<USkeletalMeshComponent>())
						{
							const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
							check(SharedData);
		
							FAnimNextMotionMatchingTask Task;
							Task.ComponentTransform = SkeletalMeshComponent->GetComponentTransform();
							Task.InstanceData = InstanceData;
							Task.CurrentResultRoleIndex = CurrentResultRoleIndex;
							Task.bWarpUsingRootBone = SharedData->GetbWarpUsingRootBone(Binding);
							Task.WarpingRotationRatio = SharedData->GetWarpingRotationRatio(Binding);
							Task.WarpingTranslationRatio = SharedData->GetWarpingTranslationRatio(Binding);
#if ENABLE_ANIM_DEBUG
							// Debug Object for VisualLogger
							Task.HostObject = Context.GetHostObject();
#endif // ENABLE_ANIM_DEBUG 

							Context.AppendTask(Task);
						}
					}
				}
			}
		}
	}
} // UE::AnimNext

void FAnimNextMotionMatchingTask::Execute(UE::AnimNext::FEvaluationVM& VM) const
{
	using namespace UE::AnimNext;
	using namespace UE::PoseSearch;

	check(CurrentResultRoleIndex != INDEX_NONE);

	const UE::Anim::IAnimRootMotionProvider* RootMotionProvider = UE::Anim::IAnimRootMotionProvider::Get();
	if (!RootMotionProvider)
	{
		UE_LOG(LogPoseSearch, Error, TEXT("FAnimNextMotionMatchingTask::Execute, missing RootMotionProvider"));
		return;
	}
	
	const TUniquePtr<FKeyframeState>* Keyframe = VM.PeekValue<TUniquePtr<FKeyframeState>>(KEYFRAME_STACK_NAME, 0);
	if (!Keyframe)
	{
		return;
	}

	const FPoseSearchBlueprintResult& CurrentResult = InstanceData->MotionMatchingInteractionState;
	const UMultiAnimAsset* MultiAnimAsset = Cast<UMultiAnimAsset>(CurrentResult.SelectedAnim);
	if (!MultiAnimAsset)
	{
		return;
	}

	const int32 NumRoles = MultiAnimAsset->GetNumRoles();
	if (CurrentResult.ActorRootTransforms.Num() != NumRoles)
	{
		// warping is supported only for UMultiAnimAsset(s)
		return;
	}

	FTransform RootMotionDelta = FTransform::Identity;
	if (!RootMotionProvider->ExtractRootMotion(Keyframe->Get()->Attributes, RootMotionDelta))
	{
		return;
	}
			
	TArray<FTransform, TInlineAllocator<PreallocatedRolesNum>> FullAlignedTransforms;
	FullAlignedTransforms.SetNum(NumRoles);

	CalculateFullAlignedTransforms(CurrentResult, bWarpUsingRootBone, FullAlignedTransforms);

	// @todo: implement this properly once we have UE::AnimationWarping::FRootOffsetProvider
	const FTransform& MeshWithoutOffset = ComponentTransform;
	const FTransform& MeshWithOffset = MeshWithoutOffset;

	// NoTe: keep in mind DeltaAlignment is relative to the previous execution frame so we still need to extract and and apply the current animation root motion transform to get to the current frame full aligned transform.
	const FTransform DeltaAlignment = CalculateDeltaAlignment(MeshWithoutOffset, MeshWithOffset, FullAlignedTransforms[CurrentResultRoleIndex], WarpingRotationRatio, WarpingTranslationRatio);
	
	const FTransform DeltaAlignmentWithRootMotion = DeltaAlignment * RootMotionDelta;

	RootMotionProvider->OverrideRootMotion(DeltaAlignmentWithRootMotion, Keyframe->Get()->Attributes);

#if ENABLE_VISUAL_LOG
	if (FVisualLogger::IsRecording())
	{
		static const TCHAR* LogName = TEXT("FAnimNextMotionMatchingTask");

		for (int32 Index = 0; Index < NumRoles; ++Index)
		{
			const FTransform& ActorRootTransform = CurrentResult.ActorRootTransforms[Index];
			const FTransform& FullAlignedTransform = FullAlignedTransforms[Index];

			UE_VLOG_SEGMENT_THICK(HostObject, LogName, Display, FullAlignedTransform.GetLocation(), ActorRootTransform.GetLocation(), FColorList::Orange, 1.f, TEXT(""));
			UE_VLOG_SEGMENT_THICK(HostObject, LogName, Display, ActorRootTransform.GetLocation(), ActorRootTransform.GetLocation() + ActorRootTransform.GetRotation().GetForwardVector() * 35, FColorList::LightGrey, 3.f, TEXT(""));
			UE_VLOG_SEGMENT_THICK(HostObject, LogName, Display, FullAlignedTransform.GetLocation(), FullAlignedTransform.GetLocation() + FullAlignedTransform.GetRotation().GetForwardVector() * 30, FColorList::Orange, 2.f, TEXT(""));
		}

		UE_VLOG_SEGMENT_THICK(HostObject, LogName, Display, MeshWithOffset.GetLocation(), MeshWithOffset.GetLocation() + MeshWithOffset.GetRotation().GetForwardVector() * 35, FColorList::Blue, 3.f, TEXT(""));
		UE_VLOG_SEGMENT_THICK(HostObject, LogName, Display, MeshWithoutOffset.GetLocation(), MeshWithoutOffset.GetLocation() + MeshWithoutOffset.GetRotation().GetForwardVector() * 40, FColorList::Cyan, 4.f, TEXT(""));
	}
#endif
}
