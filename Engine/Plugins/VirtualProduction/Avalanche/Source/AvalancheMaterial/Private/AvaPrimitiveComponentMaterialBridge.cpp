// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaPrimitiveComponentMaterialBridge.h"
#include "AvaDataView.h"
#include "Components/PrimitiveComponent.h"

namespace UE::Ava
{

const UStruct* FPrimitiveComponentMaterialBridge::OnGetBridgedType() const
{
	return UPrimitiveComponent::StaticClass();
}

void FPrimitiveComponentMaterialBridge::OnVisitMaterials(const FMaterialBridgeVisitContext& InContext, TFunctionRef<void(const FMaterialBridgeVisitContext&, UMaterialInterface*)> InFunc, const FVisitOptions& InOptions) const
{
	const UPrimitiveComponent& Component = InContext.Container.Get<const UPrimitiveComponent>();

	TArray<UMaterialInterface*> Materials;
	Component.GetUsedMaterials(Materials, InOptions.bVisitDebugMaterials);

	for (UMaterialInterface* Material : Materials)
	{
		InFunc(InContext, Material);
	}
}

} // UE::Ava
