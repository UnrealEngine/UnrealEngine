// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MaterialBridge/AvaMaterialBridgeEnums.h"
#include "UObject/ObjectPtr.h"

#define UE_API AVALANCHEMATERIAL_API

class UMaterialInterface;

namespace UE::Ava
{

/** Base struct for short-lived representation of an accessed material slot for write */
class FMaterialBridgeWriteSlot
{
public:
	UE_API explicit FMaterialBridgeWriteSlot(UMaterialInterface* InMaterial);

	virtual ~FMaterialBridgeWriteSlot() = default;

	/** Gets the material for this slot */
	UMaterialInterface* GetMaterial() const
	{
		return Material;
	}

	/** Sets the new material for the slot */
	UE_API void SetMaterial(UMaterialInterface* InMaterial);

	/**
	 * Requests features for this material slot
	 * NOTE: this is not meant to modify any property of the material, 
	 * but rather meant to modify the state of the material container to adapt to the requested features.
	 */
	UE_API void RequestFeatures(EMaterialBridgeRequestedFeatures InFeatures);

protected:
	/** Sets the material property directly without calling the change notification */
	UE_API void SetMaterialInternal(UMaterialInterface* InMaterial);

	/** Notifies when a new material has been set for the slot */
	virtual void OnMaterialChanged()
	{
	}

	/** Requests features for this material slot */
	virtual void OnRequestFeatures(EMaterialBridgeRequestedFeatures InFeatures)
	{
	}

private:
	/** Material in this slot */
	TObjectPtr<UMaterialInterface> Material;
};

} // UE::Ava

#undef UE_API
