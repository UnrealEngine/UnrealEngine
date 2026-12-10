// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceEngineData.h"

#include "MaterialInstanceConstantEngineData.generated.h"

#define UE_API ENGINE_API

class UPhysicalMaterialMask;
class UTextureCollection;

/**
 * Standalone Engine-layer property partial for UMaterialInstanceConstant (physical material mask).
 * Separate from FMaterialInstanceConstantEngineData because overriding partials cannot declare UPROPERTYs.
 */
UPARTIAL(UMaterialInstanceConstant)
struct FMaterialInstanceConstantEngineProperties
{
	GENERATED_BODY()

	FMaterialInstanceConstantEngineProperties()
		: PhysMaterialMask(nullptr)
	{
	}

	/** Physical material mask to use for this graphics material. Used for sounds, effects etc. */
	UPROPERTY(EditAnywhere, Category = PhysicalMaterial)
	TObjectPtr<UPhysicalMaterialMask> PhysMaterialMask;
};

/**
 * Engine-layer overriding partial for UMaterialInstanceConstant.
 */
UPARTIAL(UMaterialInstanceConstant)
struct FMaterialInstanceConstantEngineData : public FMaterialInstanceEngineData
{
	GENERATED_BODY()

	UE_API FMaterialInstanceConstantEngineData();
	UE_API virtual ~FMaterialInstanceConstantEngineData() override;

	UE_API virtual UPhysicalMaterialMask* GetPhysicalMaterialMask() const override;

	/** Get the MIC texture collection parameter value */
	UFUNCTION(BlueprintCallable, meta = (DisplayName = "Get Texture Collection Parameter Value", ScriptName = "GetTextureCollectionParameterValue"), Category = "Rendering|Material")
	UE_API UTextureCollection* K2_GetTextureCollectionParameterValue(FName ParameterName);
};

#undef UE_API
