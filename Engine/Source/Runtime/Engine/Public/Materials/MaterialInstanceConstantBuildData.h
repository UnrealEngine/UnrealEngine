// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Math/Color.h"
#include "Math/Vector4.h"
#include "Misc/Guid.h"

#include "MaterialInstanceConstantBuildData.generated.h"

class UFont;
class UMaterialCacheField;
class UMaterialInterface;
class UMaterialParameterCollection;
class URuntimeVirtualTexture;
class USparseVolumeTexture;
class UTexture;
class UTextureCollection;
class UToonProfile;
struct FMaterialParameterInfo;

#if WITH_EDITORONLY_DATA

/**
 * Editor-only parameter state tracking and description metadata for UMaterialInstanceConstant.
 */
UPARTIAL(UMaterialInstanceConstant)
struct FMaterialInstanceConstantBuildData
{
	GENERATED_BODY()

	/** Unique ID for this material instance's parameter set.
	 *  Updated on changes in the editor to allow those changes to be detected */
	UPROPERTY()
	FGuid ParameterStateId;

	UPROPERTY(EditAnywhere, Category = Material, AssetRegistrySearchable)
	FString Description;

#if WITH_EDITOR
	/**
	 * Set the parent of this material instance. This function may only be called in the Editor!
	 *   WARNING: You MUST call PostEditChange afterwards to propagate changes to other materials in the chain!
	 * @param NewParent - The new parent for this material instance.
	 * @param RecacheShader - Will recache required shaders.
	 */
	ENGINE_API void SetParentEditorOnly(UMaterialInterface* NewParent, bool RecacheShader = true);

	/**
	 * Copies the uniform parameters (scalar, vector and texture) from a material or instance hierarchy.
	 * This will typically be faster than parsing all expressions but still slow as it must walk the full
	 * material hierarchy as each parameter may be overridden at any level in the chain.
	 * Note: This will not copy font parameters
	 */
	ENGINE_API void CopyMaterialUniformParametersEditorOnly(UMaterialInterface* Source, bool bIncludeStaticParams = true);

	/**
	 * Set the value parameters. These functions may be called only in the Editor!
	 *   WARNING: You MUST call PostEditChange afterwards to propagate changes to other materials in the chain!
	 * @param ParameterInfo - The parameter's info.
	 * @param Value - The value to set.
	 */
	ENGINE_API void SetVectorParameterValueEditorOnly(const FMaterialParameterInfo& ParameterInfo, FLinearColor Value);
	ENGINE_API void SetDoubleVectorParameterValueEditorOnly(const FMaterialParameterInfo& ParameterInfo, FVector4d Value);
	ENGINE_API void SetScalarParameterValueEditorOnly(const FMaterialParameterInfo& ParameterInfo, float Value);
	ENGINE_API void SetTextureParameterValueEditorOnly(const FMaterialParameterInfo& ParameterInfo, UTexture* Value);
	ENGINE_API void SetTextureCollectionParameterValueEditorOnly(const FMaterialParameterInfo& ParameterInfo, UTextureCollection* Value);
	ENGINE_API void SetParameterCollectionParameterValueEditorOnly(const FMaterialParameterInfo& ParameterInfo, UMaterialParameterCollection* Value);
	ENGINE_API void SetRuntimeVirtualTextureParameterValueEditorOnly(const FMaterialParameterInfo& ParameterInfo, URuntimeVirtualTexture* Value);
	ENGINE_API void SetMaterialCacheFieldParameterValueEditorOnly(const FMaterialParameterInfo& ParameterInfo, UMaterialCacheField* Value);
	ENGINE_API void SetSparseVolumeTextureParameterValueEditorOnly(const FMaterialParameterInfo& ParameterInfo, USparseVolumeTexture* Value);
	ENGINE_API void SetToonProfileParameterValueEditorOnly(const FMaterialParameterInfo& ParameterInfo, UToonProfile* Value);
	ENGINE_API void SetFontParameterValueEditorOnly(const FMaterialParameterInfo& ParameterInfo, UFont* FontValue, int32 FontPage);

	/**
	 * Clear all parameter overrides on this material instance. This function
	 * may be called only in the Editor!
	 */
	ENGINE_API void ClearParameterValuesEditorOnly();
#endif // WITH_EDITOR
};

#endif // WITH_EDITORONLY_DATA
