// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigUnit_GetActorTransform.h"

#include "Component/AnimNextComponent.h"

FRigUnit_GetActorTransform_Execute()
{
	using namespace UE::AnimNext;

	const FAnimNextModuleContextData& ModuleContextData = ExecuteContext.GetContextData<FAnimNextModuleContextData>();
	FAnimNextModuleInstance& ModuleInstance = ModuleContextData.GetModuleInstance();

	// TODO: this is not thread safe at the moment. Once we get the 'weak semantics' CL checked in, we can move commonly-used debug info
	// into a module component that can be used to access GT data where needed. 
	UAnimNextComponent* Component = Cast<UAnimNextComponent>(ModuleInstance.GetObject());
	if(Component == nullptr)
	{
		Transform = FTransform::Identity;
		return;
	}

	AActor* Owner = Component->GetOwner();
	if(Owner == nullptr)
	{
		Transform = FTransform::Identity;
		return;
	}

	Transform = Owner->GetActorTransform();
}