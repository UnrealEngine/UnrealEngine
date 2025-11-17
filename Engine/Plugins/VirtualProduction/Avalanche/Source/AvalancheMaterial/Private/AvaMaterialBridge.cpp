// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaMaterialBridge.h"
#include "AvaMaterialBridgeRegistry.h"

namespace UE::Ava
{

void FMaterialBridge::Initialize()
{
	BridgedType = OnGetBridgedType();
}

const UStruct* FMaterialBridge::GetBridgedType() const
{
	return BridgedType;
}

FMaterialBridge::FVisitOptions::FVisitOptions()
	: MaterialBridgeRegistry(&FMaterialBridgeRegistry::Get())
{
}

void FMaterialBridge::VisitMaterials(FConstDataView InDataView, TFunctionRef<void(const FVisitedContext&)> InFunc, const FVisitOptions& InOptions) const
{
	if (InDataView.IsValidFor(BridgedType))
	{
		OnVisitMaterials(InDataView, InFunc, InOptions);
	}
}

} // UE::Ava
