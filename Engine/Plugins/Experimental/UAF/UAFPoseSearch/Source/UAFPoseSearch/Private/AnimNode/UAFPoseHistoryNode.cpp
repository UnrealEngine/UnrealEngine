// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFPoseHistoryNode.h"
#include "Animation/AnimNodeBase.h"
#include "GenerationTools.h"
#include "PoseHistoryEvaluation.h"
#include "EvaluationVM/Tasks/PushReferenceKeyframe.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"

namespace UE::UAF
{
	
FUAFPoseHistoryNode::FUAFPoseHistoryNode(FUAFAnimGraphUpdateContext& Context, const FUAFPoseHistoryNodeData* InData)
	: FUAFAnimNode(Context)
	, Data(InData)
{
	InitializeAs<FUAFPoseHistoryNode>(Context);

	if (ensure(InData))
	{
		if (InData->ChildNode.IsValid())
		{
			if (FUAFAnimNodePtr Child = InData->ChildNode.Get().CreateInstance(Context))
			{
				AddChild(Child);
			}
		}
	}

	if (HasChildren())
	{
		PreEvaluateAnimOp = MakeShared<FAnimNextHistoryCollectorPreEvaluateTask>();
		PostEvaluateTask = MakeShared<FAnimNextHistoryCollectorTask>();

		PreEvaluateAnimOp->InstanceData = &InstanceData;

		PostEvaluateTask->PoseHistory = InstanceData.PoseHistoryPtr.Get();
		PostEvaluateTask->CollectedBones = InData->Settings.CollectedBones;
		PostEvaluateTask->CollectedCurves = InData->Settings.CollectedCurves;
		PostEvaluateTask->bStoreScales = InData->Settings.bStoreScales;
		PostEvaluateTask->PoseCount = InData->Settings.PoseCount;
		PostEvaluateTask->SamplingInterval = InData->Settings.SamplingInterval;
		PostEvaluateTask->HostObject = Context.GetHostObject();

#if WITH_EDITORONLY_DATA
		PostEvaluateTask->AnimContext = Context.GetHostObject();
#endif // WITH_EDITORONLY_DATA

		SetPreAnimOp(PreEvaluateAnimOp);
		SetPostAnimOp(PostEvaluateTask);
	}
	else
	{
		// We have no child, output the bind pose
		SetPostAnimOp(MakeShared<FAnimNextPushReferenceKeyframeTask>());
	}
}

void FUAFPoseHistoryNode::PreUpdate(FUAFAnimGraphUpdateContext& GraphContext)
{
	SCOPED_NAMED_EVENT(AnimNode_Update_PoseHistory, FColor::Blue);

	if (!HasChildren())
	{
		// this should never happen...
		return;
	}

	InstanceData.DeltaTime = GraphContext.GetDeltaTime();

	check(InstanceData.PoseHistoryPtr.IsValid());

	if (Data->Trajectory.IsValid())
	{
		FTransformTrajectory TransformTrajectory;
		// probably need a way to get a pointer to trajectory to avoid array copies
		GraphContext.GetVariablesOwner()->GetVariable(Data->Trajectory, TransformTrajectory);
		InstanceData.PoseHistoryPtr->SetTrajectory(TransformTrajectory);
	}

	if (Data->PoseHistory.IsValid())
	{
		FPoseHistoryReference Reference;
		Reference.PoseHistory = InstanceData.PoseHistoryPtr;
		GraphContext.GetVariablesOwner()->SetVariable(Data->PoseHistory, Reference);
	}

	PostEvaluateTask->DeltaTime = GraphContext.GetDeltaTime();
}

void* FUAFPoseHistoryNode::GetInterface(UE::UAF::FUAFAnimNodeInterfaceId Id)
{
	if (HasChildren())
	{
		return GetChildAt(0)->GetInterface(Id);
	}

	return nullptr;
}

FUAFAnimNodePtr FUAFPoseHistoryNodeData::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
{
	return MakeAnimNode<FUAFPoseHistoryNode>(Context, this);
}

void* FUAFPoseHistoryNodeData::GetInterface(FUAFAnimNodeInterfaceId Id)
{
	if (ChildNode.IsValid())
	{
		return ChildNode.GetMutable().GetInterface(Id);
	}

	return nullptr;
}
	
}
