// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Materials/MaterialInstanceDynamic.h"

#include "InterfaceInstance.h"

#include "VerseMaterialInstanceDynamic.generated.h"

namespace verse
{
	class material;
}

DECLARE_MULTICAST_DELEGATE_TwoParams(FOnVerseMaterialOverrideDelegate, const UVerseMaterialInstanceDynamic*, const UObject* Owner);

UCLASS()
class UVerseMaterialInstanceDynamic : public UMaterialInstanceDynamic
{
	GENERATED_BODY()

public:

	FOnVerseMaterialOverrideDelegate OnAssigned;
	FOnVerseMaterialOverrideDelegate OnRemoved;

	void Initialize(UMaterialInterface* ParentMaterial);

	bool IsInitialized() const { return bIsInitialized; }

private:

	// This is only necessary to make sure that we support a reference to this material in a uproperty that is replicated
	// We are not really replicating the MID, the material is created as a suboject of the verse material on each computer
	virtual bool IsSupportedForNetworking() const override { return true; }

	virtual void OnAssignedAsOverride(const UObject* Owner) override;
	virtual void OnRemovedAsOverride(const UObject* Owner) override;

	bool bIsInitialized = false;
};

