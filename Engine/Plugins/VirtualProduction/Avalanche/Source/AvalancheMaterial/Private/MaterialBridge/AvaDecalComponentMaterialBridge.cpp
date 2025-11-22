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

EMaterialBridgeVisitFlow FDecalComponentMaterialBridge::OnVisitMaterials(const FVisitContext& InContext, TFunctionRef<EVisitFlow(const FVisitContext&, UMaterialInterface*)> InFunc, const FVisitOptions& InOptions) const
{
	const UDecalComponent& Component = InContext.Container.Get<const UDecalComponent>();
	return InFunc(InContext, Component.GetDecalMaterial());
}

} // UE::Ava
