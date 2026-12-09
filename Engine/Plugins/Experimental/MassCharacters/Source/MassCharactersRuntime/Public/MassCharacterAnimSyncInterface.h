// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Interface.h"
#include "MassCharacterAnimSyncDesc.h"

#include "MassCharacterAnimSyncInterface.generated.h"

#define UE_API MASSCHARACTERSRUNTIME_API

/**
 * Interface for Actor classes that participate in Mass Character ISKM <-> Actor animation sync.
 * Implement on any Actor Blueprint or C++ class that should receive animation state
 * from Mass on ISKM->Actor swap and report its current state back for Actor->ISKM swap.
 */
UINTERFACE(BlueprintType, MinimalAPI)
class UMassCharacterAnimSyncInterface : public UInterface
{
	GENERATED_BODY()
};

class IMassCharacterAnimSyncInterface : public IInterface
{
	GENERATED_BODY()

public:

	/**
	 * Called by Mass to push animation state to the Actor.
	 * On the ISKM->Actor swap frame, the desc contains the ISKM's current animation state.
	 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Mass|Animation")
	UE_API void SetMassCharacterAnimSyncDesc(const FMassCharacterAnimSyncDesc& Desc);

	/**
	 * Called by Mass to read the Actor's current animation state.
	 * Used on subsequent Actor frames and on the Actor->ISKM swap frame to keep
	 * ISKM fragment data in sync for a smooth transition back.
	 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Mass|Animation")
	UE_API FMassCharacterAnimSyncDesc GetMassCharacterAnimSyncDesc() const;

	/** Push blendspace layer state to the Actor on ISKM->Actor swap. */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Mass|Animation")
	UE_API void SetMassCharacterBlendSpaceSyncData(const TArray<FMassCharacterBlendSpaceSyncDesc>& Layers);

	/** Read blendspace layer state from the Actor for Actor->ISKM sync. */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Mass|Animation")
	UE_API TArray<FMassCharacterBlendSpaceSyncDesc> GetMassCharacterBlendSpaceSyncData() const;

	/** Push manual layer state to the Actor on ISKM->Actor swap. */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Mass|Animation")
	UE_API void SetMassCharacterManualSyncData(const TArray<FMassCharacterManualSyncDesc>& Layers);

	/** Read manual layer state from the Actor for Actor->ISKM sync. */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Mass|Animation")
	UE_API TArray<FMassCharacterManualSyncDesc> GetMassCharacterManualSyncData() const;
};

#undef UE_API
