// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigVMFunction_AnimGen.h"

#include "AnimGenBehavior.h"

FRigVMFunction_MakeControlObject_Execute()
{
	Result = UAnimGenControls::MakeControlObject();
}

FRigVMFunction_MakeTrajectoryControl_Execute()
{
	Result = UAnimGenControls::MakeTrajectoryControlFromTransformTrajectory(Object, TransformTrajectory, RelativeTransform, SampleNum, FutureTime, PastTime, ForwardVector, Tag);
}

FRigVMFunction_MakeStructControl_Execute()
{
	TArray<FName, TInlineAllocator<32>> TempNames;
	TArray<FAnimGenControlObjectElement, TInlineAllocator<32>> TempElements;
	const int32 ElementNum = Elements.Num();

	TempNames.SetNumUninitialized(ElementNum);
	TempElements.SetNumUninitialized(ElementNum);
	for (int32 ElementIdx = 0; ElementIdx < ElementNum; ElementIdx++)
	{
		TempNames[ElementIdx] = Elements[ElementIdx].Name;
		TempElements[ElementIdx] = Elements[ElementIdx].Element;
	}

	Result = UAnimGenControls::MakeStructControlFromArrayViews(Object, TempNames, TempElements, Tag);
}

FRigVMFunction_MakeNamedInclusiveDiscreteControl_Execute()
{
	Result = UAnimGenControls::MakeNamedInclusiveDiscreteControlFromArrayView(Object, Elements, Tag);
}

FRigVMFunction_MakeTrajectoryFollowBehaviorControl_Execute()
{
	Result = UAnimGenBehaviorLibrary::MakeTrajectoryFollowBehaviorControlFromArrayView(
		Object,
		TransformTrajectory,
		RootBoneTransform,
		DesiredTags,
		TrajectorySampleNum,
		TrajectoryFutureTime,
		TrajectoryPastTime,
		TrajectoryForwardVector);
}
