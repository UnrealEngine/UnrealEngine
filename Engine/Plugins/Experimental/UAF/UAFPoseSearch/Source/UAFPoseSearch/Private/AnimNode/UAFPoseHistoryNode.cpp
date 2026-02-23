// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFPoseHistoryNode.h"
#include "Animation/AnimNodeBase.h"
#include "GenerationTools.h"
#include "PoseHistoryEvaluation.h"
#include "EvaluationVM/Tasks/PushReferenceKeyframe.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"

namespace UE::UAF
{
	
FUAFPoseHistoryNode::FUAFPoseHistoryNode(const FUAFPoseHistoryNodeData* InData, UE::UAF::FUAFAnimGraphUpdateContext& Context)
	: Data(InData)
{
	PostEvaluateTask = MakeShared<FAnimNextHistoryCollectorTask>();
	
	if (ensure(InData))
	{
		if (InData->ChildNode.IsValid())
		{
			ChildNode = InData->ChildNode.Get().CreateInstance(Context);
		}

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
	}
}

void FUAFPoseHistoryNode::Update(FUAFAnimGraphUpdateContext& Context, float DeltaTime)
{
	SCOPED_NAMED_EVENT(AnimNode_Update_PoseHistory, FColor::Blue);
	if (Data==nullptr)
	{
		// this should never happen... but fallback TPose in case
		Context.AppendTask(FAnimNextPushReferenceKeyframeTask::MakeFromSkeleton());
		return;
	}

	InstanceData.DeltaTime = DeltaTime;

	check(InstanceData.PoseHistoryPtr.IsValid());

	if (Data->Trajectory.IsValid())
	{
		FTransformTrajectory TransformTrajectory;
		// probably need a way to get a pointer to trajectory to avoid array copies
		Context.GetVariablesOwner()->GetVariable(Data->Trajectory, TransformTrajectory);
		InstanceData.PoseHistoryPtr->SetTrajectory(TransformTrajectory);
	}

	// pre-evaluate 
	FAnimNextHistoryCollectorPreEvaluateTask PreEvaluateTask;
	PreEvaluateTask.InstanceData = &InstanceData;
	Context.AppendTask(PreEvaluateTask);

	if (Data->PoseHistory.IsValid())
	{
		FPoseHistoryReference Reference;
		Reference.PoseHistory = InstanceData.PoseHistoryPtr;
		Context.GetVariablesOwner()->SetVariable(Data->PoseHistory, Reference);

	}

	if (ChildNode)
	{
		// update + evaluate child
		ChildNode->Update(Context, DeltaTime);
	}
	else
	{
		// fallback T-Pose if child node is not valid
		Context.AppendTask(FAnimNextPushReferenceKeyframeTask::MakeFromSkeleton());
	}

	// post-evaluate
    PostEvaluateTask->DeltaTime = DeltaTime;

	Context.AppendTaskPtr(PostEvaluateTask);	
}

void* FUAFPoseHistoryNode::GetInterface(UE::UAF::FUAFAnimNodeInterfaceId Id)
{
	if (ChildNode)
	{
		return ChildNode->GetInterface(Id);
	}

	return nullptr;
}

TSharedPtr<FUAFAnimNode> FUAFPoseHistoryNodeData::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
{
	return MakeShared<FUAFPoseHistoryNode>(this, Context);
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
