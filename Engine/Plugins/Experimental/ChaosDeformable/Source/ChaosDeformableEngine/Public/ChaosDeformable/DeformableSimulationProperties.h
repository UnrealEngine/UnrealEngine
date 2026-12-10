// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChaosDeformableBase/DeformableSimulationPropertiesBase.h"
#include "UObject/ObjectPtr.h"
#include "DeformableSimulationProperties.generated.h"

class UDeformableAssetInteractor;

/**
 * Runtime simulation properties for one deformable asset/outfit piece.
 * These get created per simulation model when the component or clothing bridge is registered.
 */
USTRUCT()
struct FChaosDeformableSimulationProperties final : public FChaosDeformableSimulationPropertiesBase
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TObjectPtr<UDeformableAssetInteractor> DeformableInteractor;

	/** Create the property facades and point the interactor (created on first use) at them. */
	void Initialize(const TArray<TSharedRef<const FManagedArrayCollection>>& AssetPropertyCollections);

	/** Update the existing property values from the asset collections, and point the interactor at the new asset facades. */
	void UpdateProperties(const TArray<TSharedRef<const FManagedArrayCollection>>& AssetPropertyCollections);
};
