// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialBridge/AvaMaterialBridge.h"
#include "MaterialBridge/AvaMaterialBridgeRegistry.h"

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

EVisitFlow FMaterialBridge::VisitMaterials(const FMaterialBridgeVisitContext& InContext, TFunctionRef<EVisitFlow(const FMaterialBridgeVisitContext&, UMaterialInterface*)> InFunc, const FVisitOptions& InOptions) const
{
	if (InContext.Container.IsValidFor(BridgedType))
	{
		return OnVisitMaterials(InContext, InFunc, InOptions);
	}
	return EVisitFlow::Continue;
}

} // UE::Ava
