// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/ObjectPtr.h"

#define UE_API AVALANCHEMATERIAL_API

class UMaterialInterface;

namespace UE::Ava
{

/** Short-lived representation of an accessed material slot */
class FMaterialBridgeSlot
{
public:
	UE_API explicit FMaterialBridgeSlot(UMaterialInterface* InMaterial);

	UMaterialInterface* GetMaterial() const
	{
		return CurrentMaterial;
	}

	/** Sets the new material for the slot */
	UE_API void SetMaterial(UMaterialInterface* InMaterial);

	/** Returns true if the material in the slot has changed */
	UE_API bool HasChangedMaterial() const;

protected:
	/** The original material in the slot */
	const TObjectPtr<UMaterialInterface> OriginalMaterial;

	/** The current material in the slot */
	TObjectPtr<UMaterialInterface> CurrentMaterial;
};

} // UE::Ava

#undef UE_API
