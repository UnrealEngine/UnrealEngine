// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaMaterialBridgeVisitContext.h"

namespace UE::Ava
{

FMaterialBridgeVisitContext::FMaterialBridgeVisitContext(const UObject* InContainer)
	: Container(InContainer)
{
}

FMaterialBridgeVisitContext::FMaterialBridgeVisitContext(const UObject* InContainer, TNotNull<const FMaterialBridgeVisitContext*> InParentContext)
	: Container(InContainer)
	, ParentContext(InParentContext)
{
}

} // UE::Ava
