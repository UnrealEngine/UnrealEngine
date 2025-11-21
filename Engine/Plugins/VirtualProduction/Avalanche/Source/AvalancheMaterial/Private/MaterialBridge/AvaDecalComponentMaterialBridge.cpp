// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialBridge/AvaDecalComponentMaterialBridge.h"
#include "AvaDataView.h"
#include "Components/DecalComponent.h"

namespace UE::Ava
{

const UStruct* FDecalComponentMaterialBridge::OnGetBridgedType() const
{
	return UDecalComponent::StaticClass();
}

EVisitFlow FDecalComponentMaterialBridge::OnVisitMaterials(const FMaterialBridgeVisitContext& InContext, TFunctionRef<EVisitFlow(const FMaterialBridgeVisitContext&, UMaterialInterface*)> InFunc, const FVisitOptions& InOptions) const
{
	const UDecalComponent& Component = InContext.Container.Get<const UDecalComponent>();
	return InFunc(InContext, Component.GetDecalMaterial());
}

} // UE::Ava
