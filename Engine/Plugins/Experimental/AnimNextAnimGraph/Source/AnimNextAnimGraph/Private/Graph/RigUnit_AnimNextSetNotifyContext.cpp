// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigUnit_AnimNextSetNotifyContext.h"
#include "Traits/NotifyDispatcher.h"

FRigUnit_AnimNextSetNotifyContext_Execute()
{
	FAnimNextModuleInstance& ModuleInstance = ExecuteContext.GetContextData<FAnimNextModuleContextData>().GetModuleInstance();
	FModuleInstanceComponent_NotifyDispatcher& NotifyDispatcher = ModuleInstance.GetComponent<FModuleInstanceComponent_NotifyDispatcher>();
	NotifyDispatcher.SkeletalMeshComponent = SkeletalMeshComponent;
}