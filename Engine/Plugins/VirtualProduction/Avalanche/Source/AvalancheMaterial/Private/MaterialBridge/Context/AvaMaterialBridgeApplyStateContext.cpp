// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialBridge/Context/AvaMaterialBridgeApplyStateContext.h"
#include "MaterialBridge/AvaMaterialBridgeRegistry.h"

namespace UE::Ava
{

FMaterialBridgeApplyStateOptions::FMaterialBridgeApplyStateOptions()
	: MaterialBridgeRegistry(&FMaterialBridgeRegistry::Get())
{
}

FMaterialBridgeApplyStateContext::FMaterialBridgeApplyStateContext(UObject* InMaterialContainer)
	: MaterialContainer(InMaterialContainer)
{
}

FMaterialBridgeApplyStateContext::FMaterialBridgeApplyStateContext(UObject* InMaterialContainer, TNotNull<const FMaterialBridgeApplyStateContext*> InParentContext)
	: MaterialContainer(InMaterialContainer)
	, ParentContext(InParentContext)
{
}

UObject* FMaterialBridgeApplyStateContext::GetMaterialContainerObject() const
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
