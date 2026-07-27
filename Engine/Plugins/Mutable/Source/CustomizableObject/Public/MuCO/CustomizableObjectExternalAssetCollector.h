// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/AdderRef.h"

#include "CustomizableObjectExternalAssetCollector.generated.h"

struct FSoftObjectPath;

/** 
 * Allow a CustomizableObject extension type to declare extra assets that need to be loaded. 
 *
 * Note, the assets collected will not be available until the end of the update.
 */
USTRUCT()
struct FCustomizableObjectExternalAssetCollector
{
	GENERATED_BODY()

	virtual ~FCustomizableObjectExternalAssetCollector() = default;

	/** Collects the assets that must be loaded for the update. */
	virtual void CollectAssets(TAdderReserverRef<FSoftObjectPath> Adder) const 
	{
	}
};
