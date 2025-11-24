// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialBridge/Context/AvaMaterialBridgeReadSlotContext.h"
#include "MaterialBridge/AvaMaterialBridgeRegistry.h"

namespace UE::Ava
{

FMaterialBridgeReadSlotContext::FMaterialBridgeReadSlotContext(const UObject* InContainer)
	: MaterialContainer(InContainer)
{
}

FMaterialBridgeReadSlotContext::FMaterialBridgeReadSlotContext(const UObject* InContainer, TNotNull<const FMaterialBridgeReadSlotContext*> InParentContext)
	: MaterialContainer(InContainer)
	, ParentContext(InParentContext)
{
}

FMaterialBridgeReadSlotOptions::FMaterialBridgeReadSlotOptions()
	: MaterialBridgeRegistry(&FMaterialBridgeRegistry::Get())
{
}

} // UE::Ava
