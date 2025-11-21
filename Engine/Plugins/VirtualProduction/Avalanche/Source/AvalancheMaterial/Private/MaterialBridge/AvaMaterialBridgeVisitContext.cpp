// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialBridge/AvaMaterialBridgeVisitContext.h"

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

} // UE::Ava
