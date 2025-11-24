// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaShapeMaterialBridge.h"
#include "DynamicMeshes/AvaShapeDynMeshBase.h"

namespace UE::Ava
{

const UStruct* FShapeMaterialBridge::OnGetBridgedType() const
{
	return UAvaShapeDynamicMeshBase::StaticClass();
}

EControlFlow FShapeMaterialBridge::OnAccessSlots(const FReadSlotContext& InContext, TFunctionRef<EControlFlow(const FReadSlotContext&, const FSlot&)> InFunc, const FReadSlotOptions& InOptions) const
{
	const UAvaShapeDynamicMeshBase& Shape = InContext.MaterialContainer.Get<const UAvaShapeDynamicMeshBase>();

	for (const TPair<int32, FAvaShapeMeshData>& Pair : Shape.GetMeshDatas())
	{
		const FSlot Slot(Pair.Value.GetMaterial());
		if (InFunc(InContext, Slot) == EControlFlow::Break)
		{
			return EControlFlow::Break;
		}
	}

	return EControlFlow::Continue;
}

} // UE::Ava
