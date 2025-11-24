// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialBridge/Common/AvaPrimitiveComponentMaterialBridge.h"
#include "AvaDataView.h"
#include "Components/PrimitiveComponent.h"

namespace UE::Ava
{

const UStruct* FPrimitiveComponentMaterialBridge::OnGetBridgedType() const
{
	return UPrimitiveComponent::StaticClass();
}

EControlFlow FPrimitiveComponentMaterialBridge::OnAccessSlots(const FReadSlotContext& InContext, TFunctionRef<EControlFlow(const FReadSlotContext&, const FSlot&)> InFunc, const FReadSlotOptions& InOptions) const
{
	const UPrimitiveComponent& Component = InContext.MaterialContainer.Get<const UPrimitiveComponent>();

	const int32 MaterialCount = Component.GetNumMaterials();

	for (int32 MaterialIndex = 0; MaterialIndex < MaterialCount; ++MaterialIndex)
	{
		const FSlot Slot(Component.GetMaterial(MaterialIndex));

		if (InFunc(InContext, Slot) == EControlFlow::Break)
		{
			return EControlFlow::Break;
		}
	}

	return EControlFlow::Continue;
}

} // UE::Ava
