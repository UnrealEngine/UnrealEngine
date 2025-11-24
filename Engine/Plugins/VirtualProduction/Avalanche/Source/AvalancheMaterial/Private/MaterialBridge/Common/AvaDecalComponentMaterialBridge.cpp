// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialBridge/Common/AvaDecalComponentMaterialBridge.h"
#include "AvaDataView.h"
#include "Components/DecalComponent.h"

namespace UE::Ava
{

const UStruct* FDecalComponentMaterialBridge::OnGetBridgedType() const
{
	return UDecalComponent::StaticClass();
}

EControlFlow FDecalComponentMaterialBridge::OnAccessSlots(const FReadSlotContext& InContext, TFunctionRef<EControlFlow(const FReadSlotContext&, const FSlot&)> InFunc, const FReadSlotOptions& InOptions) const
{
	const UDecalComponent& Component = InContext.MaterialContainer.Get<const UDecalComponent>();

	const FSlot Slot(Component.GetDecalMaterial());
	return InFunc(InContext, Slot);
}

} // UE::Ava
