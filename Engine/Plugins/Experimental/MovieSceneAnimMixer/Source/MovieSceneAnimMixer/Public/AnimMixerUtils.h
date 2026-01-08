// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Component/AnimNextComponent.h"
#include "Module/AnimNextModule.h"
#include "Module/UAFWeakSystemReference.h"

struct FAnimMixerUtils
{
	static void RegisterUAFSystem(UAnimNextComponent* InComponent)
	{
		if (InComponent)
		{
			InComponent->RegisterSystem();
		}
	}

	static void UnregisterUAFSystem(UAnimNextComponent* InComponent)
	{
		if (InComponent)
		{
			InComponent->UnregisterSystem();
		}
	}

	static void SetUAFComponentModule(UAnimNextComponent* InComponent, TObjectPtr<const UUAFSystem> InModule)
	{
		if (InComponent)
		{
			InComponent->SetAssetFromObject(InModule);
		}
	}

	static bool IsUAFModuleValid(UAnimNextComponent* InComponent)
	{
		return InComponent ? InComponent->IsModuleValid() : false;
	}

	static TObjectPtr<const UUAFSystem> GetUAFModule(UAnimNextComponent* InComponent)
	{
		return InComponent ? InComponent->GetSystemReference().GetSystem() : nullptr;
	}
	
};
