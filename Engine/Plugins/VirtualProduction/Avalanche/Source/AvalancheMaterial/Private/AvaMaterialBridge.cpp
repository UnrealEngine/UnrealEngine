// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaMaterialBridge.h"
#include "AvaMaterialBridgeRegistry.h"

namespace UE::Ava
{
FMaterialBridge::FVisitOptions::FVisitOptions()
	: MaterialBridgeRegistry(&FMaterialBridgeRegistry::Get())
{
}

void FMaterialBridge::Initialize()
{
	BridgedType = OnGetBridgedType();
}

const UStruct* FMaterialBridge::GetBridgedType() const
{
	return BridgedType;
}

void FMaterialBridge::VisitMaterials(const FMaterialBridgeVisitContext& InContext, TFunctionRef<void(const FMaterialBridgeVisitContext&, UMaterialInterface*)> InFunc, const FVisitOptions& InOptions) const
{
	if (InContext.Container.IsValidFor(BridgedType))
	{
		OnVisitMaterials(InContext, InFunc, InOptions);
	}
}

} // UE::Ava
