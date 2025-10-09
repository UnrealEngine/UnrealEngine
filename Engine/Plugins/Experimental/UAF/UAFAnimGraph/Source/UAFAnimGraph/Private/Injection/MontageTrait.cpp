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

namespace UE::UAF
{
	AUTO_REGISTER_ANIM_TRAIT(FMontageTrait)

	// Trait implementation boilerplate
	#define TRAIT_INTERFACE_ENUMERATOR(GeneratorMacro) \
		GeneratorMacro(IUpdate) \
		GeneratorMacro(IEvaluate) \
		GeneratorMacro(IHierarchy) \
		GeneratorMacro(IUpdateTraversal) \

	GENERATE_ANIM_TRAIT_IMPLEMENTATION(FMontageTrait, TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_EVENT_ENUMERATOR)
	#undef TRAIT_INTERFACE_ENUMERATOR

	void FMontageTrait::FInstanceData::Construct(const FExecutionContext& Context, const FTraitBinding& Binding)
	{
		FTrait::FInstanceData::Construct(Context, Binding);

		if(FAnimNextModuleInstance* ModuleInstance = Context.GetRootGraphInstance().GetModuleInstance())
		{
			// Ensure the montage component is created at this point
			(void)ModuleInstance->GetComponent<FUAFMontageComponent>();
		}

		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		if (!InstanceData->Source.IsValid())
		{
			InstanceData->Source = Context.AllocateNodeInstance(Binding, SharedData->Source);
		}
	}

	void FMontageTrait::PreUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
	{
		IUpdate::PreUpdate(Context, Binding, TraitState);

		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		InstanceData->DeltaTime = TraitState.GetDeltaTime();
		InstanceData->PoseWeights.Reset();
		InstanceData->EvalTaskDataForSlot.Reset();
		InstanceData->LastUpdateSourceWeight = InstanceData->SourceWeight;
		InstanceData->SourceWeight = 1.0f;

		FAnimNextModuleInstance* ModuleInstance = Context.GetRootGraphInstance().GetModuleInstance();
		if (!ModuleInstance)
		{
			return;
		}

		const FUAFMontageComponent& MontageComponent = ModuleInstance->GetComponent<FUAFMontageComponent>();
		if (MontageComponent.MontageEvalData.IsEmpty())
		{
			return;
		}

		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
		const FName CurrentSlotName = SharedData->GetSlotName(Binding);
		if (CurrentSlotName.IsNone())
		{
			return;
		}

		float TotalMontageWeight = 0.0f;
		for (const FUAFMontageEvalData& EvalData : MontageComponent.MontageEvalData)
		{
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
								InstanceData->EvalTaskDataForSlot.Emplace(AnimPosition, AnimSegmentSequence);

								const float MontageWeight = EvalData.BlendInfo.GetBlendedValue();
								InstanceData->PoseWeights.Add(MontageWeight);
								TotalMontageWeight += MontageWeight;
							}
						}
					}
				}
			}
		}

		if (TotalMontageWeight > (1.f + ZERO_ANIMWEIGHT_THRESH))
		{
			for (int32 Index = 0; Index < InstanceData->PoseWeights.Num(); ++Index)
			{
				InstanceData->PoseWeights[Index] /= TotalMontageWeight;
			}
		}

		const bool bAlwaysUpdateSource = SharedData->GetbAlwaysUpdateSource(Binding);
		InstanceData->SourceWeight = 1.0f - FMath::Clamp(TotalMontageWeight, 0.0f, 1.0f);
		if (FAnimWeight::IsRelevant(InstanceData->SourceWeight) || bAlwaysUpdateSource)
		{
			// Add the pose weight to blend in the source with
			InstanceData->PoseWeights.Add(InstanceData->SourceWeight);
		}

		// Queue up anim notify events
		if (FNotifyFilterTrait::AreNotifiesEnabledInScope(Context))
		{
			TArray<FAnimNotifyEventReference> NotifiesForSlot;
			if (MontageComponent.GetActiveNotifiesForSlot(CurrentSlotName, NotifiesForSlot))
			{
				// Ensure we have a handler component on the module
				(void)ModuleInstance->GetComponent<FAnimNextNotifyDispatcherComponent>();

				TSharedPtr<FNotifyDispatchEvent> NotifyDispatchEvent = MakeTraitEvent<FNotifyDispatchEvent>();
				NotifyDispatchEvent->Notifies = MoveTemp(NotifiesForSlot);
				NotifyDispatchEvent->Weight = 1.0f;
				Context.RaiseOutputTraitEvent(NotifyDispatchEvent);
			}
		}
	}

	void FMontageTrait::PostEvaluate(FEvaluateTraversalContext& Context, const TTraitBinding<IEvaluate>& Binding) const
	{
		IEvaluate::PostEvaluate(Context, Binding);

		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
		const bool bAlwaysUpdateSource = SharedData->GetbAlwaysUpdateSource(Binding);

		// To be consistent with ABP behavior if there is nothing connected to the Source Input we push a ref pose onto the stack to blend against
		// Another option would be to not blend if there isn't a source, however that would differ from ABP montage behavior
		if (!InstanceData->Source.IsValid() && (FAnimWeight::IsRelevant(InstanceData->SourceWeight) || bAlwaysUpdateSource))
		{
			Context.AppendTask(FAnimNextPushReferenceKeyframeTask::MakeFromSkeleton());
		}

		if (InstanceData->EvalTaskDataForSlot.IsEmpty())
		{
			return;
		}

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

		if (ensureMsgf(InstanceData->PoseWeights.Num() > 0, TEXT("Blending Montages: There are no pose weights to blend montages when we expected at least one.")))
		{
			Context.AppendTask(FAnimNextBlendOverwriteKeyframeWithScaleTask::Make(InstanceData->PoseWeights[0]));
			for (int32 i = 1; i < InstanceData->PoseWeights.Num(); ++i)
			{
				Context.AppendTask(FAnimNextBlendAddKeyframeWithScaleTask::Make(InstanceData->PoseWeights[i]));
			}

			// Ensure that rotations are normalized after the blending 
			Context.AppendTask(FAnimNextNormalizeKeyframeRotationsTask());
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
		if (InstanceData->Source.IsValid() && (FAnimWeight::IsRelevant(InstanceData->SourceWeight) || bAlwaysUpdateSource))
		{
			const bool bIsBlendingOut = InstanceData->LastUpdateSourceWeight > InstanceData->SourceWeight;
			FTraitUpdateState TraitStateSource = TraitState
				.WithWeight(InstanceData->SourceWeight)
				.AsBlendingOut(bIsBlendingOut);

			TraversalQueue.Push(InstanceData->Source, TraitStateSource);
		}
	}

}

