// Copyright Epic Games, Inc. All Rights Reserved.

#include "PoseSearch/PoseSearchHistoryCollectorAnimNodeLibrary.h"
#include "PoseSearch/AnimNode_PoseSearchHistoryCollector.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PoseSearchHistoryCollectorAnimNodeLibrary)

FPoseSearchHistoryCollectorAnimNodeReference UPoseSearchHistoryCollectorAnimNodeLibrary::ConvertToPoseHistoryNode(const FAnimNodeReference& Node, EAnimNodeReferenceConversionResult& Result)
{
	return FAnimNodeReference::ConvertToType<FPoseSearchHistoryCollectorAnimNodeReference>(Node, Result);
}

void UPoseSearchHistoryCollectorAnimNodeLibrary::ConvertToPoseHistoryNodePure(const FAnimNodeReference& Node, FPoseSearchHistoryCollectorAnimNodeReference& PoseSearchHistoryCollectorNode, bool& Result)
{
	EAnimNodeReferenceConversionResult ConversionResult;
	PoseSearchHistoryCollectorNode = ConvertToPoseHistoryNode(Node, ConversionResult);
	Result = (ConversionResult == EAnimNodeReferenceConversionResult::Succeeded);
}


FPoseHistoryReference UPoseSearchHistoryCollectorAnimNodeLibrary::GetPoseHistoryReference(const FPoseSearchHistoryCollectorAnimNodeReference& Node)
{
	if (const FAnimNode_PoseSearchHistoryCollector* PoseSearchHistoryCollectorNodePtr = Node.GetAnimNodePtr<FAnimNode_PoseSearchHistoryCollector>())
	{
		return PoseSearchHistoryCollectorNodePtr->GetPoseHistoryReference();
	}
	return FPoseHistoryReference();
}


void UPoseSearchHistoryCollectorAnimNodeLibrary::GetPoseHistoryNodeTransformTrajectory(const FPoseSearchHistoryCollectorAnimNodeReference& PoseSearchHistoryCollectorNode, FTransformTrajectory& Trajectory)
{
	if (FAnimNode_PoseSearchHistoryCollector* PoseSearchHistoryCollectorNodePtr = PoseSearchHistoryCollectorNode.GetAnimNodePtr<FAnimNode_PoseSearchHistoryCollector>())
	{
		if (const UE::PoseSearch::FPoseHistory* PoseHistory = PoseSearchHistoryCollectorNodePtr->GetPoseHistoryPtr())
		{
			Trajectory = PoseHistory->GetTrajectory();
		}
	}
}

void UPoseSearchHistoryCollectorAnimNodeLibrary::SetPoseHistoryNodeTransformTrajectory(const FPoseSearchHistoryCollectorAnimNodeReference& PoseSearchHistoryCollectorNode, const FTransformTrajectory& Trajectory)
{
	if (FAnimNode_PoseSearchHistoryCollector* PoseSearchHistoryCollectorNodePtr = PoseSearchHistoryCollectorNode.GetAnimNodePtr<FAnimNode_PoseSearchHistoryCollector>())
	{
		if (UE::PoseSearch::FPoseHistory* PoseHistory = PoseSearchHistoryCollectorNodePtr->GetPoseHistoryPtr())
		{
			PoseHistory->SetTrajectory(Trajectory);
		}
	}
}
