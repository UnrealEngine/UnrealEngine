// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialBridge/AvaMaterialBridgeSlot.h"

namespace UE::Ava
{

FMaterialBridgeSlot::FMaterialBridgeSlot(UMaterialInterface* InMaterial)
	: OriginalMaterial(InMaterial)
	, CurrentMaterial(InMaterial)
{
}

void FMaterialBridgeSlot::SetMaterial(UMaterialInterface* InMaterial)
{
	CurrentMaterial = InMaterial;
}

bool FMaterialBridgeSlot::HasChangedMaterial() const
{
	return OriginalMaterial != CurrentMaterial;
}

} // UE::Ava
