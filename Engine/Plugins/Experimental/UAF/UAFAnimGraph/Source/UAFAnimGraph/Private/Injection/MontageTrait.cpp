// Copyright Epic Games, Inc. All Rights Reserved.

#include "Injection/MontageTrait.h"

#include "InstanceTaskContext.h"
#include "Factory/AnimGraphFactory.h"
#include "TraitCore/ExecutionContext.h"
#include "TraitCore/NodeInstance.h"
#include "Graph/AnimNextGraphInstance.h"
#include "Module/AnimNextModuleInstance.h"
#include "EvaluationVM/Tasks/PushAnimSequenceKeyframe.h"
#include "Animation/AnimMontage.h"
#include "EvaluationVM/Tasks/BlendKeyframes.h"
#include "EvaluationVM/Tasks/NormalizeRotations.h"
#include "EvaluationVM/Tasks/PushReferenceKeyframe.h"
#include "Traits/NotifyDispatcher.h"
#include "Traits/NotifyFilterTrait.h"
#include "Injection/UAFMontageComponent.h"
#include "Graph/SyncGroup_GraphInstanceComponent.h"
#include "EvaluationVM/Tasks/ApplyAdditiveKeyframe.h"

namespace UE::UAF
{
	AUTO_REGISTER_ANIM_TRAIT(FMontageTrait)

	// Trait implementation boilerplate
	#define TRAIT_INTERFACE_ENUMERATOR(GeneratorMacro) \
		GeneratorMacro(IUpdate) \
		GeneratorMacro(IEvaluate) \
		GeneratorMacro(IHierarchy) \
		GeneratorMacro(IUpdateTraversal) \
		GeneratorMacro(ITimeline) \
		GeneratorMacro(IGroupSynchronization) \

	GENERATE_ANIM_TRAIT_IMPLEMENTATION(FMontageTrait, TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_EVENT_ENUMERATOR)
	#undef TRAIT_INTERFACE_ENUMERATOR

	void FMontageTrait::FInstanceData::Construct(const FExecutionContext& Context, const FTraitBinding& Binding)
	{
		FTrait::FInstanceData::Construct(Context, Binding);

		if(FAnimNextModuleInstance* ModuleInstance = Context.GetRootGraphInstance().GetModuleInstance())
		{
			// Cache the montage component and create it lazily if it hasn't been created yet. 
			MontageComponent = &ModuleInstance->GetComponent<FUAFMontageComponent>();
		}

		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		if (!InstanceData->Source.IsValid())
		{
			InstanceData->Source = Context.AllocateNodeInstance(Binding, SharedData->Source);
		}

		InstanceData->SyncGroupParams.bMatchSyncPoint = false;
		InstanceData->SyncGroupParams.SyncMode = EAnimGroupSynchronizationMode::SynchronizeUsingGroupName;
		// Montage will always be the leader because they cannot sync to any other animation within UAF as they are advanced outside of UAF
		// Instead we solely use montages to drive synchronization of other assets in the UAF system
		InstanceData->SyncGroupParams.GroupRole = EAnimGroupSynchronizationRole::AlwaysLeader;
	}

	void FMontageTrait::PreUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
	{
		IUpdate::PreUpdate(Context, Binding, TraitState);

		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		InstanceData->DeltaTime = TraitState.GetDeltaTime();
		InstanceData->PoseWeights.Reset();
		InstanceData->EvalTaskDataForSlot.Reset();
		InstanceData->AdditiveEvalTaskDataForSlot.Reset();
		InstanceData->AdditivePoseWeights.Reset();
		InstanceData->LastUpdateSourceWeight = InstanceData->SourceWeight;
		InstanceData->SourceWeight = 1.0f;
		InstanceData->bReturnPreUpdateState = true;
		InstanceData->SyncCandidateIndex = INDEX_NONE;

		const FUAFMontageComponent* MontageComponent = InstanceData->MontageComponent;
		if (MontageComponent == nullptr)
		{
			return;
		}

		if (MontageComponent->MontageEvalData.IsEmpty())
		{
			return;
		}

		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
		const FName CurrentSlotName = SharedData->GetSlotName(Binding);
		if (CurrentSlotName.IsNone())
		{
			return;
		}

		const bool bIsSyncDisabled = SharedData->GetbDisableSynchronization(Binding);
		float TotalMontageWeight = 0.0f;
		float TotalNonAdditiveMontageWeight = 0.0f;
		float SyncCandidate_HeighestWeight = -1.0f;
		int32 SyncCandidate_HeighestWeightIndex = INDEX_NONE;
		for (int32 i = 0; i < MontageComponent->MontageEvalData.Num(); ++i)
		{
			const FUAFMontageEvalData& EvalData = MontageComponent->MontageEvalData[i];
			if (EvalData.Montage != nullptr)
			{
				const UAnimMontage* const Montage = EvalData.Montage.Get();
				if (Montage->IsValidSlot(CurrentSlotName))
				{
					if (const FAnimTrack* AnimTrack = EvalData.Montage->GetAnimationData(CurrentSlotName))
					{
						const float ClampedTime = FMath::Clamp(EvalData.MontagePosition, 0.f, AnimTrack->GetLength());
						if (const FAnimSegment* AnimSegment = AnimTrack->GetSegmentAtTime(EvalData.MontagePosition))
						{
							float AnimPosition = 0;
							if (UAnimSequence* AnimSegmentSequence = Cast<UAnimSequence>(AnimSegment->GetAnimationData(ClampedTime, AnimPosition)))
							{
								const float MontageWeight = EvalData.BlendInfo.GetBlendedValue();
								TotalMontageWeight += MontageWeight;
								if (AnimTrack->IsAdditive())
								{
									InstanceData->AdditivePoseWeights.Add(MontageWeight);
									InstanceData->AdditiveEvalTaskDataForSlot.Emplace(AnimPosition, AnimSegmentSequence);
								}
								else
								{
									InstanceData->PoseWeights.Add(MontageWeight);
									InstanceData->EvalTaskDataForSlot.Emplace(AnimPosition, AnimSegmentSequence);
									TotalNonAdditiveMontageWeight += MontageWeight;
								}

								if (!bIsSyncDisabled)
								{
									const bool bIsSynchronizationCandidate = !EvalData.Montage->SyncGroup.IsNone() && EvalData.BlendInfo.GetDesiredValue() == 0 && EvalData.BlendInfo.IsComplete() == false;
									if (bIsSynchronizationCandidate && MontageWeight > SyncCandidate_HeighestWeight)
									{
										SyncCandidate_HeighestWeight = MontageWeight;
										SyncCandidate_HeighestWeightIndex = i;
									}
								}
							}
						}
					}
				}
			}
		}

		if (TotalMontageWeight > (1.f + ZERO_ANIMWEIGHT_THRESH))
		{
			// If we have to re-normalize the weights, we also have to recalculate the total non-additive weight 
			TotalNonAdditiveMontageWeight = 0.0f;
			for (int32 Index = 0; Index < InstanceData->PoseWeights.Num(); ++Index)
			{
				InstanceData->PoseWeights[Index] /= TotalMontageWeight;
				TotalNonAdditiveMontageWeight += InstanceData->PoseWeights[Index];
			}

			for (int32 Index = 0; Index < InstanceData->AdditivePoseWeights.Num(); ++Index)
			{
				InstanceData->AdditivePoseWeights[Index] /= TotalMontageWeight;
			}

		}

		// If we are only playing additive animations we do not add the source weight as we want to apply 100% of it and not blend it in
		const bool bOnlyPlayingAdditives = InstanceData->EvalTaskDataForSlot.Num() == 0 && InstanceData->AdditiveEvalTaskDataForSlot.Num() > 0;
		const bool bAlwaysUpdateSource = SharedData->GetbAlwaysUpdateSource(Binding);
		InstanceData->SourceWeight = 1.0f - FMath::Clamp(TotalNonAdditiveMontageWeight, 0.0f, 1.0f);
		if ((FAnimWeight::IsRelevant(InstanceData->SourceWeight) || bAlwaysUpdateSource) && !bOnlyPlayingAdditives)
		{
			// Add the pose weight to blend in the source with
			InstanceData->PoseWeights.Add(InstanceData->SourceWeight);
		}

		// Queue up anim notify events
		if (FNotifyFilterTrait::AreNotifiesEnabledInScope(Context))
		{
			TArray<FAnimNotifyEventReference> NotifiesForSlot;
			if (MontageComponent->GetActiveNotifiesForSlot(CurrentSlotName, NotifiesForSlot))
			{
				if (FAnimNextModuleInstance* ModuleInstance = Context.GetRootGraphInstance().GetModuleInstance())
				{
					// Ensure we have a handler component on the module
					(void)ModuleInstance->GetComponent<FAnimNextNotifyDispatcherComponent>();
				}

				TSharedPtr<FNotifyDispatchEvent> NotifyDispatchEvent = MakeTraitEvent<FNotifyDispatchEvent>();
				NotifyDispatchEvent->Notifies = MoveTemp(NotifiesForSlot);
				NotifyDispatchEvent->Weight = 1.0f;
				Context.RaiseOutputTraitEvent(NotifyDispatchEvent);
			}
		}

		// Handle Group Synchronization data and registering
		if (MontageComponent->MontageEvalData.IsValidIndex(SyncCandidate_HeighestWeightIndex))
		{
			const FUAFMontageEvalData& SyncCandidateEvalData = MontageComponent->MontageEvalData[SyncCandidate_HeighestWeightIndex];
			const float MontageLength = SyncCandidateEvalData.Montage->CalculateSequenceLength();

			// On the first activation of synchronization the timeline state will be invalid, so we create it manually once 
			if (InstanceData->PostMontageUpdateState.GetDuration() == 0.0f)
			{
				const float PreUpdatePosition = FMath::Clamp(SyncCandidateEvalData.MontagePosition - InstanceData->DeltaTime, 0.0f, MontageLength);
				InstanceData->PreMontageUpdateState = FTimelineState(PreUpdatePosition, MontageLength, SyncCandidateEvalData.MontagePlayRate, false).WithDebugName(SyncCandidateEvalData.Montage->GetFName());
			}
			else
			{
				InstanceData->PreMontageUpdateState = InstanceData->PostMontageUpdateState;
			}

			InstanceData->PostMontageUpdateState = FTimelineState(SyncCandidateEvalData.MontagePosition, MontageLength, SyncCandidateEvalData.MontagePlayRate, false).WithDebugName(SyncCandidateEvalData.Montage->GetFName());
			InstanceData->SyncGroupParams.GroupName = SyncCandidateEvalData.Montage->SyncGroup;
			InstanceData->SyncCandidateIndex = SyncCandidate_HeighestWeightIndex;

			// Register with synchronization component
			const FSyncGroupParameters GroupParameters = InstanceData->SyncGroupParams;
			FSyncGroupGraphInstanceComponent& SyncComponent = Context.GetComponent<FSyncGroupGraphInstanceComponent>();
			SyncComponent.RegisterWithGroup(GroupParameters, Binding.GetTraitPtr(), TraitState);
		}
	}

	void FMontageTrait::PostEvaluate(FEvaluateTraversalContext& Context, const TTraitBinding<IEvaluate>& Binding) const
	{
		IEvaluate::PostEvaluate(Context, Binding);

		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
		const bool bAlwaysUpdateSource = SharedData->GetbAlwaysUpdateSource(Binding);
		const bool bOnlyPlayingAdditives = InstanceData->EvalTaskDataForSlot.Num() == 0 && InstanceData->AdditiveEvalTaskDataForSlot.Num() > 0;

		// To be consistent with ABP behavior if there is nothing connected to the Source Input we push a ref pose onto the stack to blend against
		// Another option would be to not blend if there isn't a source, however that would differ from ABP montage behavior
		if (!InstanceData->Source.IsValid() && (FAnimWeight::IsRelevant(InstanceData->SourceWeight) || bAlwaysUpdateSource || bOnlyPlayingAdditives))
		{
			Context.AppendTask(FAnimNextPushReferenceKeyframeTask::MakeFromSkeleton());
		}

		if (InstanceData->EvalTaskDataForSlot.IsEmpty() && InstanceData->AdditiveEvalTaskDataForSlot.IsEmpty())
		{
			return;
		}

		// First we push all non-additive animation keyframes onto the stack
		const float DeltaTime = InstanceData->DeltaTime;
		for (int32 iEvalTaskData = InstanceData->EvalTaskDataForSlot.Num() -1; iEvalTaskData >= 0; --iEvalTaskData)
		{
			const FMontageEvalTaskData& TaskData = InstanceData->EvalTaskDataForSlot[iEvalTaskData];
			if (TaskData.WeakAnimationSequence.IsValid())
			{
				FAnimNextAnimSequenceKeyframeTask Task;
				Task.bInterpolate = true;
				Task.bLooping = false; 
				Task.bExtractTrajectory = true;	/*Output.AnimInstanceProxy->ShouldExtractRootMotion()*/
				Task.AnimSequence = TaskData.WeakAnimationSequence.Get();
				Task.SampleTime = TaskData.AnimPosition;
				Task.DeltaTimeRecord = FDeltaTimeRecord(DeltaTime);

				Context.AppendTask(Task);
			}
		}

		// Then we blend the non-additive poses and source pose (if applicable) together 
		if (InstanceData->PoseWeights.Num() > 0)
		{
			Context.AppendTask(FAnimNextBlendOverwriteKeyframeWithScaleTask::Make(InstanceData->PoseWeights[0]));
			for (int32 i = 1; i < InstanceData->PoseWeights.Num(); ++i)
			{
				Context.AppendTask(FAnimNextBlendAddKeyframeWithScaleTask::Make(InstanceData->PoseWeights[i]));
			}

			// Ensure that rotations are normalized after the blending 
			Context.AppendTask(FAnimNextNormalizeKeyframeRotationsTask());
		}
		
		// Finally we add the additive poses and blend them in
		if (InstanceData->AdditivePoseWeights.Num() > 0)
		{
			check(InstanceData->AdditivePoseWeights.Num() == InstanceData->AdditiveEvalTaskDataForSlot.Num());

			for (int32 iAdditivePose = 0; iAdditivePose < InstanceData->AdditiveEvalTaskDataForSlot.Num(); iAdditivePose++)
			{
				const FMontageEvalTaskData& TaskData = InstanceData->AdditiveEvalTaskDataForSlot[iAdditivePose];
				if (TaskData.WeakAnimationSequence.IsValid())
				{
					FAnimNextAnimSequenceKeyframeTask Task;
					Task.bInterpolate = true;
					Task.bLooping = false;
					Task.bExtractTrajectory = true;	/*Output.AnimInstanceProxy->ShouldExtractRootMotion()*/
					Task.AnimSequence = TaskData.WeakAnimationSequence.Get();
					Task.SampleTime = TaskData.AnimPosition;
					Task.DeltaTimeRecord = FDeltaTimeRecord(DeltaTime);

					Context.AppendTask(Task);

					Context.AppendTask(FAnimNextApplyAdditiveKeyframeTask::Make(InstanceData->AdditivePoseWeights[iAdditivePose]));
				}
			}
		}
	}

	uint32 FMontageTrait::GetNumChildren(const FExecutionContext& Context, const TTraitBinding<IHierarchy>& Binding) const
	{
		return 1;
	}

	void FMontageTrait::GetChildren(const FExecutionContext& Context, const TTraitBinding<IHierarchy>& Binding, FChildrenArray& Children) const
	{
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();

		// Add the child, even if the handle is empty
		Children.Add(InstanceData->Source);
	}

	void FMontageTrait::QueueChildrenForTraversal(FUpdateTraversalContext& Context, const TTraitBinding<IUpdateTraversal>& Binding, const FTraitUpdateState& TraitState, FUpdateTraversalQueue& TraversalQueue) const
	{
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();

		const bool bAlwaysUpdateSource = SharedData->GetbAlwaysUpdateSource(Binding);
		const bool bOnlyPlayingAdditives = InstanceData->EvalTaskDataForSlot.Num() == 0 && InstanceData->AdditiveEvalTaskDataForSlot.Num() > 0;
		if (InstanceData->Source.IsValid() && (FAnimWeight::IsRelevant(InstanceData->SourceWeight) || bAlwaysUpdateSource || bOnlyPlayingAdditives))
		{
			const bool bIsBlendingOut = InstanceData->LastUpdateSourceWeight > InstanceData->SourceWeight;
			FTraitUpdateState TraitStateSource = TraitState
				.WithWeight(InstanceData->SourceWeight)
				.AsBlendingOut(bIsBlendingOut);

			TraversalQueue.Push(InstanceData->Source, TraitStateSource);
		}
	}

	void FMontageTrait::GetSyncMarkers(const FExecutionContext& Context, const TTraitBinding<ITimeline>& Binding, FTimelineSyncMarkerArray& OutSyncMarkers) const
	{
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		if (InstanceData->SyncCandidateIndex == INDEX_NONE || InstanceData->MontageComponent == nullptr)
		{
			return;
		}

		if (InstanceData->MontageComponent->MontageEvalData.IsValidIndex(InstanceData->SyncCandidateIndex))
		{
			const FUAFMontageEvalData& SyncCandidateEvalData = InstanceData->MontageComponent->MontageEvalData[InstanceData->SyncCandidateIndex];
			if (ensureMsgf(SyncCandidateEvalData.Montage, TEXT("Get Montage SyncMarkers: SyncCandidateIndex referred to eval data with an invalid montage!")))
			{
				const int32 NumSyncMarkers = SyncCandidateEvalData.Montage->MarkerData.AuthoredSyncMarkers.Num();
				if (NumSyncMarkers > 0)
				{
					OutSyncMarkers.Reserve(NumSyncMarkers);
					for (const FAnimSyncMarker& SyncMarker : SyncCandidateEvalData.Montage->MarkerData.AuthoredSyncMarkers)
					{
						OutSyncMarkers.Add(FTimelineSyncMarker(SyncMarker.MarkerName, SyncMarker.Time));
					}
				}
			}
		}
	}

	FTimelineState FMontageTrait::GetState(const FExecutionContext& Context, const TTraitBinding<ITimeline>& Binding) const
	{
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		return InstanceData->bReturnPreUpdateState ? InstanceData->PreMontageUpdateState : InstanceData->PostMontageUpdateState;
	}

	void FMontageTrait::AdvanceBy(FExecutionContext& Context, const TTraitBinding<IGroupSynchronization>& Binding, float DeltaTime, bool bDispatchEvents) const
	{
		// This function gets called by the SyncGroupComponent and would usually advance the timeline of this trait
		// Because montages get currently advanced outside of UAF we mimic this behaviour by swapping which state we return in GetState()
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		InstanceData->bReturnPreUpdateState = false;
	}

	FSyncGroupParameters FMontageTrait::GetGroupParameters(FExecutionContext& Context, const TTraitBinding<IGroupSynchronization>& Binding) const
	{
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		return InstanceData->SyncGroupParams;
	}
}

