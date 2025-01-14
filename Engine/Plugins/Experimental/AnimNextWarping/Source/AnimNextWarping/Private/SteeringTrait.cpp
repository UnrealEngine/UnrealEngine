// Copyright Epic Games, Inc. All Rights Reserved.

#include "SteeringTrait.h"

#include "AnimNextAnimGraphSettings.h"
#include "AnimNextWarpingLog.h"
#include "Animation/AnimRootMotionProvider.h"
#include "Animation/AnimSequenceBase.h"
#include "DataInterface/DataInterfaceStructAdapter.h"
#include "EvaluationVM/EvaluationVM.h"
#include "EvaluationVM/KeyframeState.h"
#include "TraitInterfaces/IAttributeProvider.h"
#include "TraitInterfaces/IGraphFactory.h"
#include "TraitInterfaces/ITimeline.h"
#include "VisualLogger/VisualLogger.h"

bool bAnimNextSteeringTraitEnabled = true;
static FAutoConsoleVariableRef CVarAnimNextSteeringTraitEnabled(
	TEXT("a.AnimNext.SteeringTrait.Enabled"),
	bAnimNextSteeringTraitEnabled,
	TEXT("True will enable steering for AnimNext. Equivalent to setting alpha to non-zero.")
);

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// FSteeringTrait

namespace UE::AnimNext
{
	AUTO_REGISTER_ANIM_TRAIT(FSteeringTrait)

	#define TRAIT_INTERFACE_ENUMERATOR(GeneratorMacro) \
		GeneratorMacro(IUpdate) \
		GeneratorMacro(IEvaluate) \

	// Trait required interfaces implementation boilerplate
	#define TRAIT_REQUIRED_INTERFACE_ENUMERATOR(GeneratorMacroRequired) \
		GeneratorMacroRequired(IAttributeProvider) \

	// Trait implementation boilerplate
	GENERATE_ANIM_TRAIT_IMPLEMENTATION(FSteeringTrait, TRAIT_INTERFACE_ENUMERATOR, TRAIT_REQUIRED_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_EVENT_ENUMERATOR)
	#undef TRAIT_INTERFACE_ENUMERATOR

	void FSteeringTrait::PreUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
	{
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		check(InstanceData);

		InstanceData->DeltaTime = TraitState.GetDeltaTime();

		IUpdate::PreUpdate(Context, Binding, TraitState);
	}

	void FSteeringTrait::PostEvaluate(FEvaluateTraversalContext& Context, const TTraitBinding<IEvaluate>& Binding) const
	{
		IEvaluate::PostEvaluate(Context, Binding);

		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
		check(SharedData);

		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		check(InstanceData);

		// Get Current Anim Asset
		{
			TTraitBinding<IAttributeProvider> AttributeTrait;
			if (!Binding.GetStackInterface(AttributeTrait))
			{
				UE_LOG(LogAnimNextWarping, Error, TEXT("FSteeringTrait::PostEvaluate, missing IAttributeProvider"));
				return;
			}

			InstanceData->OnExtractRootMotionAttribute = AttributeTrait.GetOnExtractRootMotionAttribute(Context);
		}

		// Get Current Anim Asset Time
		{
			TTraitBinding<ITimeline> TimelineTrait;
			if (!Binding.GetStackInterface(TimelineTrait))
			{
				UE_LOG(LogAnimNextWarping, Error, TEXT("FSteeringTrait::PostEvaluate, missing ITimeline"));
				return;
			}

			InstanceData->CurrentAnimAssetTime = TimelineTrait.GetState(Context).GetPosition();
		}

		// Update target orientation, root bone transform, & other properties 
		InstanceData->TargetOrientation = SharedData->GetTargetOrientation(Binding);
		InstanceData->RootBoneTransform = SharedData->GetRootBoneTransform(Binding);

#if ENABLE_ANIM_DEBUG 
		InstanceData->HostObject = Context.GetHostObject();
#endif // ENABLE_ANIM_DEBUG 

		Context.AppendTask(FAnimNextSteeringTask::Make(InstanceData, SharedData));
	}
} // namespace UE::AnimNext


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// FAnimNextSteeringTask

FAnimNextSteeringTask FAnimNextSteeringTask::Make(UE::AnimNext::FSteeringTrait::FInstanceData* InstanceData, const UE::AnimNext::FSteeringTrait::FSharedData* SharedData)
{
	FAnimNextSteeringTask Task;
	Task.InstanceData = InstanceData;
	Task.SharedData = SharedData;
	return Task;
}

void FAnimNextSteeringTask::Execute(UE::AnimNext::FEvaluationVM& VM) const
{
	using namespace UE::AnimNext;

	// Execute Steering
	if (InstanceData->DeltaTime > 0)
	{
		if (SharedData->bEnableTargetSmoothing)
		{
			if (InstanceData->bResetFilter)
			{
				InstanceData->FilteredTarget = InstanceData->TargetOrientation;
				InstanceData->TargetSmoothingState.Reset();
				InstanceData->bResetFilter = false;
			}

			InstanceData->FilteredTarget = UKismetMathLibrary::QuaternionSpringInterp(InstanceData->FilteredTarget, InstanceData->TargetOrientation, InstanceData->TargetSmoothingState,
				SharedData->SmoothTargetStiffness, SharedData->SmoothTargetDamping, InstanceData->DeltaTime, 1, 0, true);

			InstanceData->TargetOrientation = InstanceData->FilteredTarget;
		}

		if (SharedData->Alpha > 0.0f && bAnimNextSteeringTraitEnabled)
		{
			const UE::Anim::IAnimRootMotionProvider* RootMotionProvider = UE::Anim::IAnimRootMotionProvider::Get();
			if (!RootMotionProvider)
			{
				UE_LOG(LogAnimNextWarping, Error, TEXT("FAnimNextSteeringTask::Execute, missing RootMotionProvider"));
				return;
			}

			if (const TUniquePtr<FKeyframeState>* Keyframe = VM.PeekValue<TUniquePtr<FKeyframeState>>(KEYFRAME_STACK_NAME, 0))
			{
				FTransform ThisFrameRootMotionTransform = FTransform::Identity;
				if (RootMotionProvider->ExtractRootMotion(Keyframe->Get()->Attributes, ThisFrameRootMotionTransform))
				{
					if (ThisFrameRootMotionTransform.GetTranslation().Length() / InstanceData->DeltaTime > SharedData->DisableSteeringBelowSpeed)
					{
						FQuat RootBoneRotation = InstanceData->RootBoneTransform.GetRotation();

#if ENABLE_ANIM_DEBUG
						UE_VLOG_ARROW(InstanceData->HostObject, "Steering", Display,
							InstanceData->RootBoneTransform.GetLocation(),
							InstanceData->RootBoneTransform.GetLocation() + RootBoneRotation.GetRightVector() * 90,
							FColor::Green, TEXT(""));

						UE_VLOG_ARROW(InstanceData->HostObject, "Steering", Display,
							InstanceData->RootBoneTransform.GetLocation(),
							InstanceData->RootBoneTransform.GetLocation() + InstanceData->TargetOrientation.GetRightVector() * 100,
							FColor::Blue, TEXT(""));
#endif // ENABLE_ANIM_DEBUG 

						FQuat DeltaToTargetOrientation = RootBoneRotation.Inverse() * InstanceData->TargetOrientation;

						if (SharedData->AnimatedTargetTime > 0.0f)
						{
							if (InstanceData->OnExtractRootMotionAttribute.IsBound())
							{
								FTransform PredictedRootMotionTransform = InstanceData->OnExtractRootMotionAttribute.Execute(InstanceData->CurrentAnimAssetTime, SharedData->AnimatedTargetTime, true);
								FQuat PredictedRootMotionQuat = PredictedRootMotionTransform.GetRotation();
								float PredictedRootMotionYaw = FRotator(PredictedRootMotionQuat).Yaw;

								if (fabs(PredictedRootMotionYaw) > SharedData->RootMotionThreshold)
								{
#if ENABLE_ANIM_DEBUG
									UE_VLOG_ARROW(InstanceData->HostObject, "Steering", Display,
										InstanceData->RootBoneTransform.GetLocation(),
										InstanceData->RootBoneTransform.GetLocation() + (PredictedRootMotionQuat * RootBoneRotation).GetRightVector() * 100,
										FColor::Orange, TEXT(""));
#endif // ENABLE_ANIM_DEBUG 

									float YawToTargetOrientation = FRotator(DeltaToTargetOrientation).Yaw;

									// pick the rotation direction that is the shortest path from the endpoint of the current animated rotation
									if (PredictedRootMotionYaw - YawToTargetOrientation > 180)
									{
										YawToTargetOrientation += 360;
									}
									else if (YawToTargetOrientation - PredictedRootMotionYaw > 180)
									{
										YawToTargetOrientation -= 360;
									}

									float Ratio = YawToTargetOrientation / PredictedRootMotionYaw;

									FRotator ThisFrameRootMotionRotation(ThisFrameRootMotionTransform.GetRotation());
									ThisFrameRootMotionRotation.Yaw *= Ratio;

									ThisFrameRootMotionTransform.SetRotation(FQuat(ThisFrameRootMotionRotation));
									RootMotionProvider->OverrideRootMotion(ThisFrameRootMotionTransform, Keyframe->Get()->Attributes);

									return;
								}
							}
						}

						if (SharedData->ProceduralTargetTime > InstanceData->DeltaTime)
						{
							DeltaToTargetOrientation = FQuat::Slerp(FQuat::Identity, DeltaToTargetOrientation, InstanceData->DeltaTime / SharedData->ProceduralTargetTime);
						}

						ThisFrameRootMotionTransform.SetRotation(FQuat::Slerp(ThisFrameRootMotionTransform.GetRotation(), DeltaToTargetOrientation, SharedData->Alpha));
						RootMotionProvider->OverrideRootMotion(ThisFrameRootMotionTransform, Keyframe->Get()->Attributes);
					}
				}
			}
		}
	}
}
