// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialBridge/AvaPrimitiveComponentMaterialBridge.h"
#include "AvaDataView.h"
#include "Components/PrimitiveComponent.h"

namespace UE::Ava
{

const UStruct* FPrimitiveComponentMaterialBridge::OnGetBridgedType() const
{
	return UPrimitiveComponent::StaticClass();
}

EMaterialBridgeVisitFlow FPrimitiveComponentMaterialBridge::OnVisitMaterials(const FVisitContext& InContext, TFunctionRef<EVisitFlow(const FVisitContext&, UMaterialInterface*)> InFunc, const FVisitOptions& InOptions) const
{
	const UPrimitiveComponent& Component = InContext.Container.Get<const UPrimitiveComponent>();

	TArray<UMaterialInterface*> Materials;
	Component.GetUsedMaterials(Materials, InOptions.bVisitDebugMaterials);

	for (UMaterialInterface* Material : Materials)
	{
		if (InFunc(InContext, Material) == EVisitFlow::Break)
		{
			return EVisitFlow::Break;
		}
	}

	return EVisitFlow::Continue;
}

} // UE::Ava
