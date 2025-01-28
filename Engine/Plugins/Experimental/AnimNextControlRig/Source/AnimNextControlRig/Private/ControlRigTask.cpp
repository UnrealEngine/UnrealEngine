// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigTask.h"

#include "EvaluationVM/EvaluationVM.h"
#include "EvaluationVM/KeyframeState.h"
#include "TransformArrayOperations.h"
#include "BoneContainer.h"
#include "Components/SkeletalMeshComponent.h"
#include "Units/Execution/RigUnit_BeginExecution.h"
#include "Math/Transform.h"
#include "GenerationTools.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/AnimNodeBase.h"
#if ENABLE_ANIM_DEBUG
#include "AnimNode_ControlRigBase.h"
#endif

static TAutoConsoleVariable<int32> CVarControlRigDisableExecutionAnimNext(TEXT("ControlRig.DisableExecutionInAnimNext"), 0, TEXT("if nonzero we disable the execution of Control Rigs inside Anim Next Trrait."));

DEFINE_STAT(STAT_AnimNext_Task_ControlRig);

FAnimNextControlRigTask FAnimNextControlRigTask::Make(const UE::AnimNext::FControlRigTrait::FSharedData* SharedData, UE::AnimNext::FControlRigTrait::FInstanceData* InstanceData)
{
	FAnimNextControlRigTask Task;
	Task.InstanceData = InstanceData;
	Task.SharedData = SharedData;
	return Task;
}

void FAnimNextControlRigTask::Execute(UE::AnimNext::FEvaluationVM& VM) const
{
	SCOPE_CYCLE_COUNTER(STAT_AnimNext_Task_ControlRig);
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()

	using namespace UE::AnimNext;

	TUniquePtr<FKeyframeState> KeyframeOut;

	// Try to get a Keyframe from the stack
	if (!VM.PopValue(UE::AnimNext::KEYFRAME_STACK_NAME, KeyframeOut))
	{
		// if there is none, just create a reference frame
		KeyframeOut = MakeUnique<FKeyframeState>(VM.MakeReferenceKeyframe(false));
	}

	ExecuteControlRig(VM, *KeyframeOut.Get(), InstanceData->ControlRig);

	// Push our blended result back
	VM.PushValue(KEYFRAME_STACK_NAME, MoveTemp(KeyframeOut));
}

void FAnimNextControlRigTask::ExecuteControlRig(UE::AnimNext::FEvaluationVM& VM, UE::AnimNext::FKeyframeState& KeyFrameState, UControlRig* ControlRig) const
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()

	if (ControlRig)
	{
		FMemMark Mark(FMemStack::Get());

		// Before we start modifying the RigHierarchy, we need to lock the rig to avoid corrupted state
		// TODO : Is this really needed ? 
		//FScopeLock LockRig(&ControlRig->GetEvaluateMutex());

		URigHierarchy* Hierarchy = ControlRig->GetHierarchy();
		if (Hierarchy == nullptr)
		{
			return;
		}

		const UE::AnimNext::FLODPoseStack& Pose = KeyFrameState.Pose;
		const UE::AnimNext::FReferencePose& RefPose = Pose.GetRefPose();
		const USkeletalMesh* SkeletalMesh = RefPose.SkeletalMesh.Get();

		// TODO : hack to get things rolling, as we don't have AnimInstanceProxy to obtain RequiredBones, until ControlRig helpers can use anim next data
		FBoneContainer RequiredBones;
		TArray<FBoneIndexType> LODBoneIndexToMeshBoneIndex(RefPose.GetLODBoneIndexToMeshBoneIndexMap(VM.GetCurrentLOD()));
		LODBoneIndexToMeshBoneIndex.Sort();
		RequiredBones.InitializeTo(LODBoneIndexToMeshBoneIndex, InstanceData->SkeletalMeshComponent->GetCurveFilterSettings(), *SkeletalMesh);
		RequiredBones.SetRefPoseOverride(InstanceData->SkeletalMeshComponent->GetRefPoseOverride());

		FPoseContext Output(RequiredBones);

		UE::AnimNext::FGenerationTools::RemapPose(Pose, Output);
		Output.Curve.CopyFrom(KeyFrameState.Curves);
		UE::AnimNext::FGenerationTools::RemapAttributes(Pose, KeyFrameState.Attributes, Output);

		// temporarily give control rig access to the stack allocated attribute container
		// control rig may have rig units that can add/get attributes to/from this container
		UControlRig::FAnimAttributeContainerPtrScope AttributeScope(ControlRig, Output.CustomAttributes);

		if (InstanceData->bUpdateInputOutputMapping)
		{
			// UpdateInputOutputMappingIfRequired was done in CacheBones, but there is no AnimNext equivalent
			InstanceData->ControlRigHierarchyMappings.UpdateInputOutputMappingIfRequired(ControlRig
				, ControlRig->GetHierarchy()
				, Output.Pose.GetBoneContainer()
				, TArray<FBoneReference>() //SharedData->InputBonesToTransfer // TODO zzz : Unsuported in AnimNext
				, TArray<FBoneReference>() //SharedData->OutputBonesToTransfer // TODO zzz : Unsuported in AnimNext
				, InstanceData->NodeMappingContainer
				, SharedData->bTransferPoseInGlobalSpace
				, SharedData->bResetInputPoseToInitial);

			InstanceData->bUpdateInputOutputMapping = false;
		}

		if (InstanceData->ControlRigHierarchyMappings.IsPoseAdapterEnabled())
		{
			if (!InstanceData->ControlRigHierarchyMappings.IsUpdateToDate(Hierarchy))
			{
				InstanceData->ControlRigHierarchyMappings.PerformUpdateToDate(ControlRig
					, Hierarchy
					, Output.Pose.GetBoneContainer()
					, InstanceData->NodeMappingContainer
					, SharedData->bTransferPoseInGlobalSpace
					, SharedData->bResetInputPoseToInitial);
			}
		}

		// first update input to the system
		UpdateInput(VM, KeyFrameState, ControlRig, Output);

		if (InstanceData->bExecute)
		{
			const TGuardValue<bool> ResetCurrentTransfromsAfterConstructionGuard = ControlRig->GetResetCurrentTransformsAfterConstructionGuard(true);

#if WITH_EDITOR
			if (Hierarchy->IsTracingChanges())
			{
				Hierarchy->StorePoseForTrace(TEXT("FAnimNode_ControlRigBase::BeforeEvaluate"));
			}
#endif

			// pick the event to run
			if (SharedData->EventQueue.IsEmpty())
			{
				if (InstanceData->bClearEventQueueRequired)
				{
					ControlRig->SetEventQueue({ FRigUnit_BeginExecution::EventName });
					InstanceData->bClearEventQueueRequired = false;
				}
			}
			else
			{
				TArray<FName> EventNames;
				Algo::Transform(SharedData->EventQueue, EventNames, [](const FControlRigEventName& InEventName)
					{
						return InEventName.EventName;
					});
				ControlRig->SetEventQueue(EventNames);
				InstanceData->bClearEventQueueRequired = true;
			}

			if (ControlRig->IsAdditive())
			{
				ControlRig->ClearPoseBeforeBackwardsSolve();
			}

			// evaluate control rig
			// UpdateGetAssetUserDataDelegate(ControlRig); // Removed in AnimNext, do we need an equivalent ?
			ControlRig->Evaluate_AnyThread();

#if ENABLE_ANIM_DEBUG
#if UE_ENABLE_DEBUG_DRAWING
			// When Control Rig is at editing time (in CR editor), draw instructions are consumed by ControlRigEditMode, so we need to skip drawing here.
			const bool bShowDebug = (CVarAnimNodeControlRigDebug.GetValueOnAnyThread() == 1 && ControlRig->ExecutionType != ERigExecutionType::Editing);
			if (bShowDebug)
			{
				if (FRigVMDrawInterface* DebugDrawInterface = InstanceData->DebugDrawInterface)
				{
					QueueControlRigDrawInstructions(ControlRig, InstanceData->DebugDrawInterface, InstanceData->ComponentTransform);
				}
			}
#endif
#endif

#if WITH_EDITOR
			if (Hierarchy->IsTracingChanges())
			{
				Hierarchy->StorePoseForTrace(TEXT("FAnimNode_ControlRigBase::AfterEvaluate"));
			}
#endif
		}

		// now update output
		UpdateOutput(VM, KeyFrameState, ControlRig, Output);

		UE::AnimNext::FGenerationTools::RemapPose(Output, KeyFrameState.Pose);
		KeyFrameState.Curves.CopyFrom(Output.Curve);
		UE::AnimNext::FGenerationTools::RemapAttributes(Output, KeyFrameState.Pose, KeyFrameState.Attributes);
	}
}

void FAnimNextControlRigTask::UpdateInput(UE::AnimNext::FEvaluationVM& VM, UE::AnimNext::FKeyframeState& KeyFrameState, UControlRig* ControlRig, FPoseContext& InOutput) const
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()

	if (!CanExecute(ControlRig))
	{
		return;
	}

	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()

	InstanceData->ControlRigHierarchyMappings.UpdateInput(ControlRig
		, InOutput
		, InstanceData->InputSettings
		, InstanceData->OutputSettings
		, InstanceData->NodeMappingContainer
		, InstanceData->bExecute
		, SharedData->bTransferInputPose
		, SharedData->bResetInputPoseToInitial
		, SharedData->bTransferPoseInGlobalSpace
		, SharedData->bTransferInputCurves);

	InstanceData->ControlRigVariableMappings.UpdateCurveInputs(InstanceData->ControlRig, SharedData->InputMapping, InOutput.Curve);
}

void FAnimNextControlRigTask::UpdateOutput(UE::AnimNext::FEvaluationVM& VM, UE::AnimNext::FKeyframeState& KeyFrameState, UControlRig* ControlRig, FPoseContext& InOutput) const
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()

	if (!CanExecute(ControlRig))
	{
		return;
	}

	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()

	InstanceData->ControlRigHierarchyMappings.UpdateOutput(ControlRig
		, InOutput
		, InstanceData->OutputSettings
		, InstanceData->NodeMappingContainer
		, InstanceData->bExecute
		, SharedData->bTransferPoseInGlobalSpace);

	InstanceData->ControlRigVariableMappings.UpdateCurveOutputs(InstanceData->ControlRig, SharedData->OutputMapping, InOutput.Curve);
}

bool FAnimNextControlRigTask::CanExecute(const UControlRig* ControlRig) const
{
	if (CVarControlRigDisableExecutionAnimNext->GetInt() != 0)
	{
		return false;
	}

	if (!InstanceData->ControlRigHierarchyMappings.CanExecute())
	{
		return false;
	}

	if (ControlRig)
	{
		return ControlRig->CanExecute();
	}

	return false;
}

void FAnimNextControlRigTask::QueueControlRigDrawInstructions(UControlRig* ControlRig, FRigVMDrawInterface* DebugDrawInterface, const FTransform& ComponentTransform) const
{
	ensure(ControlRig);
	ensure(DebugDrawInterface);

	if (ControlRig && DebugDrawInterface)
	{
		for (FRigVMDrawInstruction& Instruction : ControlRig->GetDrawInterface().Instructions)
		{
			if (!Instruction.IsValid())
			{
				continue;
			}

			const FTransform InstructionTransform = Instruction.Transform * ComponentTransform;
			Instruction.Transform = InstructionTransform;
			DebugDrawInterface->DrawInstruction(Instruction);
		}
	}
}
