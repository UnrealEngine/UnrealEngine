// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialBridge/Slot/AvaMaterialBridgeWriteSlot.h"

namespace UE::Ava
{

FMaterialBridgeWriteSlot::FMaterialBridgeWriteSlot(UMaterialInterface* InMaterial)
	: Material(InMaterial)
{
}

void FMaterialBridgeWriteSlot::SetMaterial(UMaterialInterface* InMaterial)
{
	if (InMaterial != Material)
	{
		SetMaterialInternal(InMaterial);
		OnMaterialChanged();
	}
}

void FMaterialBridgeWriteSlot::RequestFeatures(EMaterialBridgeRequestedFeatures InFeatures)
{
	if (InFeatures != EMaterialBridgeRequestedFeatures::None)
	{
		OnRequestFeatures(InFeatures);
	}
}

void FMaterialBridgeWriteSlot::SetMaterialInternal(UMaterialInterface* InMaterial)
{
	Material = InMaterial;
}

} // UE::Ava
