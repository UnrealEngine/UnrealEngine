// Copyright Epic Games, Inc. All Rights Reserved.

#include "Graph/AnimationGraphComponent.h"

#include "Graph/AnimNextGraphInstance.h"
#include "Graph/AnimNextAnimationGraph.h"

FAnimationGraphComponent::FAnimationGraphComponent(FAnimNextModuleInstance& InOwnerInstance)
	: FModuleInstanceComponent(InOwnerInstance)
{
}

FAnimNextGraphInstancePtr FAnimationGraphComponent::AllocateInstance(UAnimNextAnimationGraph* InAnimationGraph, FAnimNextGraphInstance* InParentInstance, FName InEntryPoint)
{
	check(InAnimationGraph);

	TSharedPtr<FAnimNextGraphInstance> NewInstance = InAnimationGraph->AllocateInstance(&GetModuleInstance(), InParentInstance, InEntryPoint);
	if(!NewInstance.IsValid())
	{
		return FAnimNextGraphInstancePtr();
	}

	GraphInstances.Add(NewInstance);
	return FAnimNextGraphInstancePtr(NewInstance.ToSharedRef());
}

void FAnimationGraphComponent::ReleaseInstance(FAnimNextGraphInstancePtr InInstance)
{
	TSharedPtr<FAnimNextGraphInstance> PinnedInstance = InInstance.Impl.Pin();
	if(PinnedInstance.IsValid())
	{
		check(GraphInstances.Contains(PinnedInstance));			// Should not be releasing this instance if it is not owned by this module
		GraphInstances.Remove(PinnedInstance);
		check(PinnedInstance.GetSharedReferenceCount() == 1);	// This should be the final reference, all others should be weak
	}
}

void FAnimationGraphComponent::AddStructReferencedObjects(class FReferenceCollector& Collector)
{
	for (const TSharedPtr<FAnimNextGraphInstance>& GraphInstance : GraphInstances)
	{
		GraphInstance->AddStructReferencedObjects(Collector);
	}
}

