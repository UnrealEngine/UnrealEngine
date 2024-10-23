// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Graph/AnimNextGraphInstancePtr.h"
#include "Module/ModuleInstanceComponent.h"
#include "AnimationGraphComponent.generated.h"

// Module component that owns/allocates/release all animation graph instances on a module
USTRUCT()
struct FAnimationGraphComponent : public FModuleInstanceComponent
{
	GENERATED_BODY()

	ANIMNEXT_DECLARE_MODULE_INSTANCE_COMPONENT(FAnimationGraphComponent);

	FAnimationGraphComponent() = default;
	explicit FAnimationGraphComponent(FAnimNextModuleInstance& InOwnerInstance);
	
	FAnimNextGraphInstancePtr AllocateInstance(UAnimNextAnimationGraph* InAnimationGraph, FAnimNextGraphInstance* InParentInstance = nullptr, FName InEntryPoint = NAME_None);

	void ReleaseInstance(FAnimNextGraphInstancePtr InInstance);

	void AddStructReferencedObjects(class FReferenceCollector& Collector);

private:
	// All the owned graph instances for the module
	TArray<TSharedPtr<FAnimNextGraphInstance>> GraphInstances;
};

template<>
struct TStructOpsTypeTraits<FAnimationGraphComponent> : public TStructOpsTypeTraitsBase2<FAnimationGraphComponent>
{
	enum
	{
		WithAddStructReferencedObjects = true,
	};
};
