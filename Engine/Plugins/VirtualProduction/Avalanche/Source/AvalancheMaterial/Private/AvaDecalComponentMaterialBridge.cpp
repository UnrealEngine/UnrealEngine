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

void FDecalComponentMaterialBridge::OnVisitMaterials(const FMaterialBridgeVisitContext& InContext, TFunctionRef<void(const FMaterialBridgeVisitContext&, UMaterialInterface*)> InFunc, const FVisitOptions& InOptions) const
{
	const UDecalComponent& Component = InContext.Container.Get<const UDecalComponent>();
	InFunc(InContext, Component.GetDecalMaterial());
}

} // UE::Ava
