// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceEngineData.h"

#include "MaterialInstanceConstantEngineData.generated.h"

class UPhysicalMaterialMask;
class UTextureCollection;

/**
 * Engine-layer overriding partial for UMaterialInstanceConstant.
 */
UPARTIAL(UMaterialInstanceConstant)
struct FMaterialInstanceConstantEngineData : public FMaterialInstanceEngineData
{
	GENERATED_BODY()

	ENGINE_API FMaterialInstanceConstantEngineData();
	ENGINE_API virtual ~FMaterialInstanceConstantEngineData() override;

	ENGINE_API virtual UPhysicalMaterialMask* GetPhysicalMaterialMask() const override;

	/** Get the MIC texture collection parameter value */
	UFUNCTION(BlueprintCallable, meta = (DisplayName = "Get Texture Collection Parameter Value", ScriptName = "GetTextureCollectionParameterValue"), Category = "Rendering|Material")
	ENGINE_API UTextureCollection* K2_GetTextureCollectionParameterValue(FName ParameterName);
};
