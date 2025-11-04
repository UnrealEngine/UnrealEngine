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

void FPrimitiveComponentMaterialBridge::OnForEachUsedMaterial(FConstDataView InDataView, TFunctionRef<void(UMaterialInterface*)> InFunc, const FGetUsedMaterialOptions& InOptions) const
{
	const UPrimitiveComponent& Component = InDataView.Get<const UPrimitiveComponent>();

	TArray<UMaterialInterface*> Materials;
	Component.GetUsedMaterials(Materials, InOptions.bIncludeDebugMaterials);

	for (UMaterialInterface* Material : Materials)
	{
		InFunc(Material);
	}
}

} // UE::Ava
