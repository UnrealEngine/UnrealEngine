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

void FPrimitiveComponentMaterialBridge::OnVisitMaterials(FConstDataView InDataView, TFunctionRef<void(const FVisitedContext&)> InFunc, const FVisitOptions& InOptions) const
{
	const UPrimitiveComponent& Component = InDataView.Get<const UPrimitiveComponent>();

	TArray<UMaterialInterface*> Materials;
	Component.GetUsedMaterials(Materials, InOptions.bVisitDebugMaterials);

	FVisitedContext Context;
	Context.Owner = InDataView;

	for (UMaterialInterface* Material : Materials)
	{
		Context.Material = Material;
		InFunc(Context);
	}
}

} // UE::Ava
