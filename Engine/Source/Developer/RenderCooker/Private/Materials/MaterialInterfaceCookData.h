// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/TransactionallySafeSharedMutex.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Materials/MaterialInterface.h"
#include "MaterialShared.h"

#include "MaterialInterfaceCookData.generated.h"

class ITargetPlatform;

#if WITH_EDITORONLY_DATA

/**
 * Cook-time state for UMaterialInterface (cached material resources being compiled for cooking
 * and the shared mutex guarding them).
 */
UPARTIAL(UMaterialInterface)
struct FMaterialInterfaceCookData
{
	GENERATED_BODY()

#if WITH_EDITOR
	/** Material resources being cached for cooking. */
	TMap<const ITargetPlatform*, TArray<FMaterialResourceForCooking>> CachedMaterialResourcesForCooking;

	/**
	 * Guards CachedMaterialResourcesForCooking. Only the game thread modifies it, holding the lock exclusively. Multithreaded cook
	 * saves read it off the game thread, both from this object's own package and from child material instances in other
	 * packages saving shader stable keys; those reads hold the lock shared, and so must any new read made during a save.
	 * It guards the map, not the state of the resources in it: the cooker does not finish their shader compilation while
	 * other packages are saving.
	 */
	mutable UE::FTransactionallySafeSharedMutex CachedMaterialResourcesForCookingMutex;
#endif // WITH_EDITOR
};

#endif // WITH_EDITORONLY_DATA
