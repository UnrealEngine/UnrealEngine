// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialBridge/AvaMaterialBridgeVisitContext.h"
#include "MaterialBridge/AvaMaterialBridgeRegistry.h"

namespace UE::Ava
{

FMaterialBridgeVisitContext::FMaterialBridgeVisitContext(UObject* InContainer)
	: Container(InContainer)
{
}

FMaterialBridgeVisitContext::FMaterialBridgeVisitContext(UObject* InContainer, TNotNull<const FMaterialBridgeVisitContext*> InParentContext)
	: Container(InContainer)
	, ParentContext(InParentContext)
{
}

FMaterialBridgeVisitOptions::FMaterialBridgeVisitOptions()
	: MaterialBridgeRegistry(&FMaterialBridgeRegistry::Get())
{
}

} // UE::Ava
