// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInstanceEngineData.h"

#include "MaterialInstanceDynamicEngineData.generated.h"

class UFont;
class UMaterialCacheField;
class URuntimeVirtualTexture;
class USparseVolumeTexture;
class UTextureCollection;
struct FMaterialParameterInfo;

/**
 * Engine-layer overriding partial for UMaterialInstanceDynamic: Engine-type parameter setters and getters.
 */
UPARTIAL(UMaterialInstanceDynamic)
struct FMaterialInstanceDynamicEngineData : public FMaterialInstanceEngineData
{
	GENERATED_BODY()

	ENGINE_API FMaterialInstanceDynamicEngineData();
	ENGINE_API virtual ~FMaterialInstanceDynamicEngineData() override;

	/** Set an MID texture parameter value */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Material")
	ENGINE_API void SetRuntimeVirtualTextureParameterValue(FName ParameterName, URuntimeVirtualTexture* Value);

	/** Set an MID texture parameter value using MPI (to allow access to layer parameters) */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Material")
	ENGINE_API void SetRuntimeVirtualTextureParameterValueByInfo(const FMaterialParameterInfo& ParameterInfo, URuntimeVirtualTexture* Value);

	/** Set an MID material cache field parameter value */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Material")
	ENGINE_API void SetMaterialCacheFieldParameterValue(FName ParameterName, UMaterialCacheField* Value);

	/** As above, using MPI to allow access to layer parameters */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Material")
	ENGINE_API void SetMaterialCacheFieldParameterValueByInfo(const FMaterialParameterInfo& ParameterInfo, UMaterialCacheField* Value);

	/** Set an MID texture parameter value */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Material")
	ENGINE_API void SetSparseVolumeTextureParameterValue(FName ParameterName, USparseVolumeTexture* Value);

	/** Set an MID texture collection parameter value */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Material")
	ENGINE_API void SetTextureCollectionParameterValue(FName ParameterName, UTextureCollection* Value);

	/** Set an MID texture collection parameter value using MPI (to allow access to layer parameters) */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Material")
	ENGINE_API void SetTextureCollectionParameterValueByInfo(const FMaterialParameterInfo& ParameterInfo, UTextureCollection* Value);

	/** Get the current MID texture collection parameter value, using MPI (to allow access to layer parameters) */
	UFUNCTION(BlueprintCallable, meta = (DisplayName = "Get Texture Collection Parameter Value By Info", ScriptName = "GetTextureCollectionParameterValueByInfo"), Category = "Rendering|Material")
	ENGINE_API UTextureCollection* K2_GetTextureCollectionParameterValueByInfo(const FMaterialParameterInfo& ParameterInfo);

	/** Get the current MID texture collection parameter value */
	UFUNCTION(BlueprintCallable, meta = (DisplayName = "Get Texture Collection Parameter Value", ScriptName = "GetTextureCollectionParameterValue"), Category = "Rendering|Material")
	ENGINE_API UTextureCollection* K2_GetTextureCollectionParameterValue(FName ParameterName);

	/**
	 * Set the value of the given font parameter.
	 * @param ParameterInfo - The info of the font parameter
	 * @param FontValue - New font value to set for this MID
	 * @param FontPage - New font page value to set for this MID
	 */
	ENGINE_API void SetFontParameterValue(const FMaterialParameterInfo& ParameterInfo, UFont* FontValue, int32 FontPage);
};
