// Copyright Epic Games, Inc. All Rights Reserved.

#include "StateTreeTransformPropertyFunctions.h"
#include "StateTreeExecutionContext.h"

void FStateTreeMakeTransformPropertyFunction::Execute(FStateTreeExecutionContext& Context) const
{
	FInstanceDataType& InstanceData = Context.GetInstanceData(*this);
	InstanceData.OutTransform = FTransform(InstanceData.InRotation, InstanceData.InTranslation);
}

void FStateTreeBreakTransformPropertyFunction::Execute(FStateTreeExecutionContext& Context) const
{
	FInstanceDataType& InstanceData = Context.GetInstanceData(*this);
	InstanceData.OutTranslation = InstanceData.InTransform.GetTranslation();
	InstanceData.OutRotation = InstanceData.InTransform.GetRotation();
}