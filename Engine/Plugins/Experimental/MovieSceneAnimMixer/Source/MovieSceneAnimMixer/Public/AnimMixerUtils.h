// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Component/AnimNextComponent.h"
#include "Module/AnimNextModule.h"

struct FAnimMixerUtils
{

	static void RegisterWithUAFSubsystem(UAnimNextComponent* InComponent)
	{
		if (InComponent)
		{
			InComponent->RegisterWithSubsystem();
		}
	}

	static void UnregisterWithUAFSubsystem(UAnimNextComponent* InComponent)
	{
		if (InComponent)
		{
			InComponent->UnregisterWithSubsystem();
		}
	}

	static void SetUAFComponentModule(UAnimNextComponent* InComponent, TObjectPtr<UAnimNextModule> InModule)
	{
		if (InComponent)
		{
			InComponent->SetAsset(InModule);
		}
	}

	static bool IsUAFModuleValid(UAnimNextComponent* InComponent)
	{
		return InComponent ? InComponent->IsModuleValid() : false;
	}

	static TObjectPtr<UAnimNextModule> GetUAFModule(UAnimNextComponent* InComponent)
	{
		return InComponent ? Cast<UAnimNextModule>(InComponent->Asset) : nullptr;
	}
	
};
