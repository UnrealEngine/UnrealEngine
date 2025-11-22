// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialBridge/AvaMaterialBridge.h"
#include "MaterialBridge/AvaMaterialBridgeRegistry.h"

namespace UE::Ava
{
void FMaterialBridge::Initialize(uint32 InPriority)
{
	BridgedType = OnGetBridgedType();
	Priority = InPriority;
}

const UStruct* FMaterialBridge::GetBridgedType() const
{
	return BridgedType;
}

uint32 FMaterialBridge::GetPriority() const
{
	return Priority;
}

bool FMaterialBridge::Supports(FConstDataView InContainer) const
{
	if (InContainer.IsValidFor(BridgedType))
	{
		return OnSupports(InContainer);
	}
	return false;
}

EMaterialBridgeVisitFlow FMaterialBridge::VisitMaterials(const FVisitContext& InContext, TFunctionRef<EVisitFlow(const FVisitContext&, UMaterialInterface*)> InFunc, const FVisitOptions& InOptions) const
{
	if (InContext.Container.IsValidFor(BridgedType))
	{
		return OnVisitMaterials(InContext, InFunc, InOptions);
	}
	return EVisitFlow::Continue;
}

} // UE::Ava
