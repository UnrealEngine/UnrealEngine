// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Engine/BlendableInterface.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameters.h"
#include "Math/BoxSphereBounds.h"

#include "MaterialInterfaceEngineData.generated.h"

class FSceneView;
class UFont;
class UNeuralProfile;
class UPhysicalMaterial;
class UPhysicalMaterialMask;
class URuntimeVirtualTexture;
class USparseVolumeTexture;
class USpecularProfile;
class USubsurfaceProfile;
class UTextureCollection;
class UToonProfile;
struct FDefaultToonProfileEntry;
struct FMaterialCachedTexturesSamplingInfo;
struct FMeshUVChannelInfo;
struct FStreamingRenderAssetPrimitiveInfo;

/**
 * Engine-layer partial for UMaterialInterface: post-process blendable interface, physical material accessors,
 * profile accessors, and Engine-type material parameter getters.
 */
UPARTIAL(UMaterialInterface)
struct FMaterialInterfaceEngineData : public IBlendableInterface
{
	GENERATED_BODY()

	ENGINE_API FMaterialInterfaceEngineData();
	ENGINE_API virtual ~FMaterialInterfaceEngineData();

	//~ Begin IBlendableInterface Interface
	ENGINE_API virtual void OverrideBlendableSettings(FSceneView& View, float Weight) const override;
	//~ End IBlendableInterface Interface

	/**
	 * Return a pointer to the physical material used by this material instance.
	 * @return The physical material.
	 */
	UFUNCTION(BlueprintCallable, Category = "Physics|Material")
	ENGINE_API virtual UPhysicalMaterial* GetPhysicalMaterial() const;

	/**
	 * Return a pointer to the physical material mask used by this material instance.
	 * @return The physical material.
	 */
	UFUNCTION(BlueprintCallable, Category = "Physics|Material")
	ENGINE_API virtual UPhysicalMaterialMask* GetPhysicalMaterialMask() const;

	/**
	 * Return a pointer to the physical material from mask map at given index.
	 * @return The physical material.
	 */
	UFUNCTION(BlueprintCallable, Category = "Physics|Material")
	ENGINE_API virtual UPhysicalMaterial* GetPhysicalMaterialFromMap(int32 Index) const;

	ENGINE_API virtual USubsurfaceProfile* GetSubsurfaceProfile_Internal() const;
	ENGINE_API virtual USubsurfaceProfile* GetSubsurfaceProfileRoot_Internal() const;
	ENGINE_API virtual uint32 NumSubsurfaceProfileRoot_Internal() const;
	ENGINE_API virtual USubsurfaceProfile* GetSubsurfaceProfileRoot_Internal(uint32 Index) const;
	ENGINE_API virtual USubsurfaceProfile* GetSubsurfaceProfileOverride_Internal() const;
	ENGINE_API virtual uint32 NumSpecularProfile_Internal() const;
	ENGINE_API virtual USpecularProfile* GetSpecularProfile_Internal(uint32 Index) const;
	ENGINE_API virtual USpecularProfile* GetSpecularProfileOverride_Internal() const;

	ENGINE_API virtual uint32 NumToonProfile_Internal() const;
	ENGINE_API virtual UToonProfile* GetToonProfile_Internal(uint32 Index) const; // This could be deprecated in favor of GetToonProfileEntry_Internal.
	ENGINE_API virtual const FDefaultToonProfileEntry* GetToonProfileEntry_Internal(uint32 Index) const;
	UE_DEPRECATED(5.8, "Deprecated, using toon profile parameters instead of a single override on instance.")
	ENGINE_API virtual UToonProfile* GetToonProfileOverride_Internal() const;

	ENGINE_API virtual UNeuralProfile* GetNeuralProfile_Internal() const;

	ENGINE_API bool GetTextureCollectionParameterValue(const FHashedMaterialParameterInfo& ParameterInfo, UTextureCollection*& OutValue, bool bOveriddenOnly = false) const;
	ENGINE_API bool GetRuntimeVirtualTextureParameterValue(const FHashedMaterialParameterInfo& ParameterInfo, URuntimeVirtualTexture*& OutValue, bool bOveriddenOnly = false) const;
	ENGINE_API bool GetSparseVolumeTextureParameterValue(const FHashedMaterialParameterInfo& ParameterInfo, USparseVolumeTexture*& OutValue, bool bOveriddenOnly = false) const;
	ENGINE_API bool GetToonProfileParameterValue(const FHashedMaterialParameterInfo& ParameterInfo, UToonProfile*& OutValue, bool bOveriddenOnly = false) const;
	ENGINE_API bool GetFontParameterValue(const FHashedMaterialParameterInfo& ParameterInfo, UFont*& OutFontValue, int32& OutFontPage, bool bOveriddenOnly = false) const;
};

namespace UE::MaterialEngine
{
	ENGINE_API void GetStreamingRenderAssetPrimitiveInfo(
		const FMaterialCachedTexturesSamplingInfo& CachedSamplingInfo,
		const FBoxSphereBounds& ComponentBounds,
		const float ComponentScaling,
		const FMeshUVChannelInfo& InUVChannelData,
		const EMaterialQualityLevel::Type& MaterialQualityLevel,
		TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamingTextures);
}
