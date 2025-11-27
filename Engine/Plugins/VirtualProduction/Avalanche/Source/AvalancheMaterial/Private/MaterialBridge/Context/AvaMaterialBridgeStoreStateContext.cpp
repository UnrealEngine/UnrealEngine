// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialBridge/Context/AvaMaterialBridgeStoreStateContext.h"
#include "MaterialBridge/AvaMaterialBridgeRegistry.h"
#include "StructUtils/InstancedStruct.h"

namespace UE::Ava
{

FMaterialBridgeStoreStateOptions::FMaterialBridgeStoreStateOptions()
	: MaterialBridgeRegistry(&FMaterialBridgeRegistry::Get())
{
}

FMaterialBridgeStoreStateContext::FMaterialBridgeStoreStateContext(const UObject* InMaterialContainer)
	: MaterialContainer(InMaterialContainer)
{
}

FMaterialBridgeStoreStateContext::FMaterialBridgeStoreStateContext(const UObject* InMaterialContainer, TNotNull<const FMaterialBridgeStoreStateContext*> InParentContext)
	: MaterialContainer(InMaterialContainer)
	, ParentContext(InParentContext)
{
}

const UObject* FMaterialBridgeStoreStateContext::GetMaterialContainerObject() const
{
	if (const UObject* MaterialContainerObject = MaterialContainer.GetPtr<const UObject>())
	{
		return MaterialContainerObject;
	}
	if (ParentContext)
	{
		return ParentContext->GetMaterialContainerObject();
	}
	return nullptr;
}

} // UE::Ava
