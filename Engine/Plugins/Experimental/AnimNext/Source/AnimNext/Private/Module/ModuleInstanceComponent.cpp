// Copyright Epic Games, Inc. All Rights Reserved.

#include "Module/ModuleInstanceComponent.h"

void FAnimNextModuleInstanceComponent::Initialize(FAnimNextModuleInstance& InOwnerInstance)
{
	OwnerInstance = &InOwnerInstance;

	OnInitialize(InOwnerInstance);
}