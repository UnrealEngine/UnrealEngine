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

void FDecalComponentMaterialBridge::OnForEachUsedMaterial(FConstDataView InDataView, TFunctionRef<void(UMaterialInterface*)> InFunc, const FGetUsedMaterialOptions& InOptions) const
{
	const UDecalComponent& Component = InDataView.Get<const UDecalComponent>();
	InFunc(Component.GetDecalMaterial());
}

} // UE::Ava
