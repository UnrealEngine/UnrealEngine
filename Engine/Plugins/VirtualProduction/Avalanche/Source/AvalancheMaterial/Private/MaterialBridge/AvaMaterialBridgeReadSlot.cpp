// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialBridge/AvaMaterialBridgeReadSlot.h"

namespace UE::Ava
{
	
FMaterialBridgeReadSlot::FMaterialBridgeReadSlot(UMaterialInterface* InMaterial)
	: Material(InMaterial)
{
}

} // UE::Ava