// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaDecalComponentMaterialBridge.h"
#include "AvaDataView.h"
#include "Components/DecalComponent.h"

namespace UE::Ava
{

const UStruct* FDecalComponentMaterialBridge::OnGetBridgedType() const
{
	return UDecalComponent::StaticClass();
}

void FDecalComponentMaterialBridge::OnVisitMaterials(FConstDataView InDataView, TFunctionRef<void(const FVisitedContext&)> InFunc, const FVisitOptions& InOptions) const
{
	const UDecalComponent& Component = InDataView.Get<const UDecalComponent>();

	FVisitedContext Context;
	Context.Owner = InDataView;
	Context.Material = Component.GetDecalMaterial();

	InFunc(Context);
}

} // UE::Ava
