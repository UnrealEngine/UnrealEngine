// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Graph/AnimNextGraphInstancePtr.h"
#include "Module/ModuleInstanceComponent.h"

namespace UE::AnimNext
{

// Module component that owns/allocates/release all animation graph instances on a module
struct FAnimationGraphComponent : public FModuleInstanceComponent
{
	ANIMNEXT_DECLARE_MODULE_INSTANCE_COMPONENT(FAnimationGraphComponent);

	explicit FAnimationGraphComponent(FAnimNextModuleInstance& InOwnerInstance);

	FAnimNextGraphInstancePtr AllocateInstance(UAnimNextAnimationGraph* InAnimationGraph, FAnimNextGraphInstance* InParentInstance = nullptr, FName InEntryPoint = NAME_None);

	void ReleaseInstance(FAnimNextGraphInstancePtr InInstance);

private:
	// All the owned graph instances for the module
	TArray<TSharedPtr<FAnimNextGraphInstance>> GraphInstances;
};

}
