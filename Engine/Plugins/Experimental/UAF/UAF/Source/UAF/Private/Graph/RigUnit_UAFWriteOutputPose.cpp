// Copyright Epic Games, Inc. All Rights Reserved.

#include "Graph/RigUnit_UAFWriteOutputPose.h"

#include "AnimNextStats.h"
#include "Graph/UAFOutputPoseComponent.h"
#include "Module/AnimNextModuleInstance.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigUnit_UAFWriteOutputPose)

FRigUnit_UAFWriteOutputPose_Execute()
{
	SCOPE_CYCLE_COUNTER(STAT_AnimNext_Write_Pose);

	using namespace UE::UAF;

	const FAnimNextModuleContextData& ModuleContextData = ExecuteContext.GetContextData<FAnimNextModuleContextData>();
	FAnimNextModuleInstance& ModuleInstance = ModuleContextData.GetModuleInstance();
	FUAFOutputPoseComponent& OutputPoseComponent = ModuleInstance.GetComponent<FUAFOutputPoseComponent>();
	OutputPoseComponent.WritePose(Pose);
}
