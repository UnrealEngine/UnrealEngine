// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/ObjectPtr.h"

#define UE_API AVALANCHEMATERIAL_API

class UMaterialInterface;

namespace UE::Ava
{

/** Short-lived representation of an accessed material slot for read */
class FMaterialBridgeReadSlot
{
public:
	UE_API explicit FMaterialBridgeReadSlot(UMaterialInterface* InMaterial);

	/** Gets the material for this slot */
	UMaterialInterface* GetMaterial() const
	{
		return Material;
	}

protected:
	/** Material in this slot */
	TObjectPtr<UMaterialInterface> Material;
};

} // UE::Ava

#undef UE_API
