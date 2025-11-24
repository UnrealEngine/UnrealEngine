// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialBridge/AvaText3DComponentMaterialBridge.h"
#include "AvaDataView.h"
#include "Extensions/Text3DMaterialExtensionBase.h"
#include "Text3DComponent.h"

namespace UE::Ava
{

const UStruct* FText3DComponentMaterialBridge::OnGetBridgedType() const
{
	return UText3DComponent::StaticClass();
}

EControlFlow FText3DComponentMaterialBridge::OnAccessSlots(const FReadSlotContext& InContext, TFunctionRef<EControlFlow(const FReadSlotContext&, const FSlot&)> InFunc, const FReadSlotOptions& InOptions) const
{
	const UText3DComponent& Component = InContext.MaterialContainer.Get<const UText3DComponent>();

	EControlFlow ControlFlow = EControlFlow::Continue;

	if (const UText3DMaterialExtensionBase* MaterialExtension = Component.GetMaterialExtension())
	{
		MaterialExtension->ForEachMaterial(
			[&InFunc, &InContext, &ControlFlow](const UE::Text3D::Material::FMaterialParameters&, UMaterialInterface* InMaterial)->bool
			{
				const FSlot Slot(InMaterial);
				ControlFlow = InFunc(InContext, Slot);
				return ControlFlow == EControlFlow::Continue;
			});
	}

	return ControlFlow;
}

} // UE::Ava
