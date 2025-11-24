// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialBridge/AvaMaterialBridge.h"
#include "MaterialBridge/AvaMaterialBridgeLog.h"
#include "MaterialBridge/AvaMaterialBridgeRegistry.h"

namespace UE::Ava
{

void FMaterialBridge::Initialize(uint32 InPriority)
{
	BridgedType = OnGetBridgedType();
	Priority = InPriority;
}

const UStruct* FMaterialBridge::GetBridgedType() const
{
	return BridgedType;
}

uint32 FMaterialBridge::GetPriority() const
{
	return Priority;
}

bool FMaterialBridge::IsMaterialContainerSupported(FConstDataView InMaterialContainer) const
{
	if (InMaterialContainer.IsValidFor(BridgedType))
	{
		return OnIsMaterialContainerSupported(InMaterialContainer);
	}
	return false;
}

EControlFlow FMaterialBridge::AccessSlots(const FReadSlotContext& InContext, TFunctionRef<EControlFlow(const FReadSlotContext&, const FSlot&)> InFunc, const FReadSlotOptions& InOptions) const
{
	if (InContext.MaterialContainer.IsValidFor(BridgedType))
	{
		return OnAccessSlots(InContext, InFunc, InOptions);
	}
	return EControlFlow::Continue;
}

} // UE::Ava
