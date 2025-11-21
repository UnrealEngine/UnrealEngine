// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialBridge/AvaMaterialBridgeRegistry.h"
#include "MaterialBridge/AvaMaterialBridge.h"

namespace UE::Ava
{

const FMaterialBridgeRegistry& FMaterialBridgeRegistry::Get()
{
	return GetMutable();
}

FMaterialBridgeRegistry& FMaterialBridgeRegistry::GetMutable()
{
	static FMaterialBridgeRegistry MaterialBridgeRegistry;
	return MaterialBridgeRegistry;
}

const FMaterialBridge* FMaterialBridgeRegistry::GetMaterialBridgeForObject(const UObject* InObject) const
{
	if (InObject)
	{
		return GetMaterialBridgeForType(InObject->GetClass());
	}
	return nullptr;
}

const FMaterialBridge* FMaterialBridgeRegistry::GetMaterialBridgeForType(const UStruct* InStruct) const
{
	if (!InStruct)
	{
		return nullptr;
	}
	for (const UStruct* Struct : InStruct->GetSuperStructIterator())
	{
		if (const TUniquePtr<FMaterialBridge>* MaterialBridge = RegisteredMaterialBridges.Find(Struct))
		{
			return MaterialBridge->Get();
		}
	}
	return nullptr;
}


void FMaterialBridgeRegistry::RegisterInternal(TUniquePtr<UE::Ava::FMaterialBridge>&& InMaterialBridge)
{
	if (!ensureMsgf(UObjectInitialized(), TEXT("Cannot register Material Bridges. UObject system not initialized!")))
	{
		return;
	}

	InMaterialBridge->Initialize();
	const UStruct* const BridgedType = InMaterialBridge->GetBridgedType();

	if (ensureMsgf(BridgedType, TEXT("Cannot register Material Bridge with a null bridged type!")))
	{
		RegisteredMaterialBridges.Add(BridgedType, MoveTemp(InMaterialBridge));
	}
}

} // UE::Ava
