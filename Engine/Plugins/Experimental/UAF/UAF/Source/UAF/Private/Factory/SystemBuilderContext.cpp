// Copyright Epic Games, Inc. All Rights Reserved.

#include "Factory/SystemBuilderContext.h"
#include "Module/AnimNextModule.h"
#include "UAFAssetInstanceComponent.h"

namespace UE::UAF
{

const UAnimNextModule* FSystemBuilderContext::Build()
{
	// Create our system
	UAnimNextModule* System = NewObject<UAnimNextModule>(GetTransientPackage(), NAME_None, RF_Transient);

	// Copy in variables & default components
	System->ReferencedVariableStructs = VariableStructs.Array();
	for (const UScriptStruct* ComponentStruct : ComponentStructs)
	{
		if (ensure(ComponentStruct->IsChildOf<FUAFAssetInstanceComponent>()))
		{
			TInstancedStruct<FUAFAssetInstanceComponent> InstancedStruct;
			InstancedStruct.InitializeAsScriptStruct(ComponentStruct);
			System->Components.Add(MoveTemp(InstancedStruct));
		}
	}

	// Clear async flag to make the object visible to GC
	(void)System->AtomicallyClearInternalFlags(EInternalObjectFlags::Async);
	return System;
}

}