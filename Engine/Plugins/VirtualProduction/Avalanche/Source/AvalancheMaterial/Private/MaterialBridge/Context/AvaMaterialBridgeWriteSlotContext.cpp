// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialBridge/Context/AvaMaterialBridgeWriteSlotContext.h"
#include "MaterialBridge/AvaMaterialBridgeRegistry.h"

namespace UE::Ava
{

FMaterialBridgeWriteSlotOptions::FMaterialBridgeWriteSlotOptions()
	: MaterialBridgeRegistry(&FMaterialBridgeRegistry::Get())
{
}

FMaterialBridgeWriteSlotContext::FMaterialBridgeWriteSlotContext(FDataView InMaterialContainer)
	: MaterialContainer(InMaterialContainer)
{
}

FMaterialBridgeWriteSlotContext::FMaterialBridgeWriteSlotContext(UObject* InMaterialContainer)
	: MaterialContainer(InMaterialContainer)
{
}

FMaterialBridgeWriteSlotContext::FMaterialBridgeWriteSlotContext(UObject* InMaterialContainer, TNotNull<const FMaterialBridgeWriteSlotContext*> InParentContext)
	: MaterialContainer(InMaterialContainer)
	, ParentContext(InParentContext)
{
}

UObject* FMaterialBridgeWriteSlotContext::GetMaterialContainerObject() const
{
	if (UObject* MaterialContainerObject = MaterialContainer.GetMutablePtr<UObject>())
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
