// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/Texture.h"
#include "MaterialCacheResidency.h"
#include "MaterialCacheVirtualTextureTag.h"
#include "MaterialCacheVirtualTexture.generated.h"

#define UE_API ENGINE_API

struct FMaterialCacheVirtualTextureAllocation;
class UMaterialCacheStackProvider;
class UMaterialCacheField;
class FMaterialCacheVirtualTextureRenderProxy;
class FMaterialCacheVirtualTextureResource;
class FSceneInterface;
class UVirtualTextureBuilder;
struct FMaterialCacheVirtualBaton;

UCLASS(MinimalAPI, Experimental)
class UMaterialCacheVirtualTexture : public UTexture
{
	GENERATED_UCLASS_BODY()

public:
	UE_API virtual ~UMaterialCacheVirtualTexture() override;

	/** The primitive component that the cache is rendering on */
	UPROPERTY(VisibleAnywhere, Category="Material Cache")
	TWeakObjectPtr<USceneComponent> OwningComponent;

	/** Optional, the stack provider for compositing */
	UPROPERTY(VisibleAnywhere, Category="Material Cache")
	TWeakObjectPtr<UMaterialCacheStackProvider> MaterialStackProvider;

	/** Optional, tag describing the cache contents */
	UPROPERTY(VisibleAnywhere, Category="Material Cache")
	TObjectPtr<UMaterialCacheVirtualTextureTag> Tag;

	/** Optional, the volumetric field sampled through this texture's primitive tag offset */
	UPROPERTY(VisibleAnywhere, Category="Material Cache")
	TObjectPtr<UMaterialCacheField> Field;

	/** The number of tiles to allocate for this given texture, optionally modified by the tag */
	UPROPERTY(VisibleAnywhere, Category="Material Cache")
	FIntPoint TileCount = FIntPoint(8, 8);

	/** World units covered by one unit of UV */
	UPROPERTY(VisibleAnywhere, Category="Material Cache")
	float WorldUnitsPerUV = 0.0f;

	/** Allow for a single shading pass over the full tile */
	UPROPERTY(VisibleAnywhere, Category="Material Cache")
	bool bSharedShading = false;

	/** Built streaming virtual texture data */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Streaming Virtual Texture")
	TObjectPtr<UVirtualTextureBuilder> StreamingTexture = nullptr;

	/** Build hash for invalidation tracking */
	UPROPERTY()
	uint64 StreamingBuildHash = 0;

public:
	/** Flush all relevant pages and re-composite */
	UE_API void Flush();

	/** Deregister this texture from the scene */
	UE_API void Unregister();
	
	/** Recreate the underlying allocation */
	UE_API void RecreateAllocation();

	/** Get the number of tiles to be allocated */
	UE_API FIntPoint GetRuntimeTileCount() const;

	/** Get the coarsest level that can be allocated */
	UE_API int32 GetRuntimeMaxLevel() const;

	/** World size of a texel at a level */
	UE_API float GetWorldTexelSize(int32 MipLevel) const;

	/** Coarsest level whose texels are no larger than a world size */
	UE_API int32 GetMipLevelForWorldTexelSize(float WorldTexelSize) const;

	/** Create the render proxy representing this texture */
	UE_API FMaterialCacheVirtualTextureRenderProxy* CreateRenderProxy(const FBox2f& UVRegion, uint32 UVCoordinateIndex);

	/** Get the tag runtime layer layout */
	UE_API FMaterialCacheTagLayout GetRuntimeLayout() const;

	/** Get the number of streaming low mips (derived from tag) */
	int32 GetStreamLowMips() const { return Tag.Get() ? Tag->StreamLowMips : 0; }
	
	/** Get the underlying allocation of the resource */
	static UE_API FMaterialCacheVirtualTextureAllocation* GetAllocation(FTextureResource* Resource);

public: /** Residency */
	/** Request virtual residency */
	UE_API FMaterialCacheResidencyHandle RequestResidency(const FMaterialCacheResidencyParams& Params);

#if WITH_EDITOR
	/** Initialize the streaming texture from rendered pixel data */
	UE_API void InitializeStreamingTexture(uint32 InSizeX, uint32 InSizeY, uint8* InData);

	/** Calculate a hash of the settings that affect the streaming texture build */
	UE_API uint64 CalculateStreamingBuildHash() const;

	/** Returns true if the streaming texture is stale or missing */
	UE_API bool IsStreamingTextureInvalid() const;
#endif

public: /** UTexture */
	UE_API virtual void GetVirtualTextureBuildSettings(FVirtualTextureBuildSettings& OutSettings) const override;
	UE_API virtual EMaterialValueType GetMaterialType() const override;
	UE_API virtual uint32 GetSurfaceArraySize() const override;
	UE_API virtual float GetSurfaceDepth() const override;
	UE_API virtual float GetSurfaceHeight() const override;
	UE_API virtual float GetSurfaceWidth() const override;
	UE_API virtual ETextureClass GetTextureClass() const override;
	UE_API virtual FTextureResource* CreateResource() override;

private:
	FMaterialCacheVirtualTextureResource* GetPrivateResource();
	FSceneInterface* GetScene();
};

#undef UE_API
