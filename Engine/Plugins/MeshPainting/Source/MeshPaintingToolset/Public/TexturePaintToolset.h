// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BatchedElements.h"
#include "MeshPaintRendering.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "TexturePaintToolset.generated.h"

#define UE_API MESHPAINTINGTOOLSET_API

class FTexture;

class UMeshComponent;
class UTexture;
class UTexture2D;
class UTextureRenderTarget2D;

struct FPaintTexture2DData;

// Everything here is deprecated in 6.0, delete the header with it. Only the removed legacy mesh paint tools used it.
PRAGMA_DISABLE_DEPRECATION_WARNINGS

/** Batched element parameters for texture paint shaders used for paint blending and paint mask generation */
class UE_DEPRECATED(6.0, "Only the removed legacy mesh paint tools used this.") FMeshPaintBatchedElementParameters : public FBatchedElementParameters
{
public:
	/** Binds vertex and pixel shaders for this element */
	virtual void BindShaders(FRHICommandList& RHICmdList, FGraphicsPipelineStateInitializer& GraphicsPSOInit, EShaderPlatform InShaderPlatform, const FMatrix& InTransform, const float InGamma, const FMatrix& ColorWeights, const FTexture* Texture) override
	{
		MeshPaintRendering::SetMeshPaintShaders(RHICmdList, GraphicsPSOInit, InShaderPlatform, InTransform, InGamma, ShaderParams);
	}

public:

	/** Shader parameters */
	MeshPaintRendering::FMeshPaintShaderParameters ShaderParams;
};

/** Batched element parameters for texture paint shaders used for texture dilation */
class UE_DEPRECATED(6.0, "Only the removed legacy mesh paint tools used this.") FMeshPaintDilateBatchedElementParameters : public FBatchedElementParameters
{
public:
	/** Binds vertex and pixel shaders for this element */
	virtual void BindShaders(FRHICommandList& RHICmdList, FGraphicsPipelineStateInitializer& GraphicsPSOInit, EShaderPlatform InShaderPlatform, const FMatrix& InTransform, const float InGamma, const FMatrix& ColorWeights, const FTexture* Texture) override
	{
		MeshPaintRendering::SetMeshPaintDilateShaders(RHICmdList, GraphicsPSOInit, InShaderPlatform, InTransform, InGamma, ShaderParams);
	}

public:

	/** Shader parameters */
	MeshPaintRendering::FMeshPaintDilateShaderParameters ShaderParams;
};

/** Helper struct to store mesh section information in*/
struct UE_DEPRECATED(6.0, "Only the removed legacy mesh paint tools used this.") FTexturePaintMeshSectionInfo
{
	/** First vertex index in section */
	int32 FirstIndex;

	/** Last vertex index in section */
	int32 LastIndex;
};

class IMeshPaintComponentAdapter;
struct FPaintableTexture;

/** Helpers functions for texture painting functionality */
UCLASS(MinimalAPI)
class UTexturePaintToolset : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:
	/** Static: Copies a texture to a render target texture */
	UE_DEPRECATED(6.0, "Only the removed legacy mesh paint tools used this.")
	static UE_API void CopyTextureToRenderTargetTexture(UTexture* SourceTexture, UTextureRenderTarget2D* RenderTargetTexture, EShaderPlatform ShaderPlatform);

	UE_DEPRECATED(5.9, "Use the EShaderPlatform overload instead.")
	UE_DEPRECATED(6.0, "Only the removed legacy mesh paint tools used this.")
	static UE_API void CopyTextureToRenderTargetTexture(UTexture* SourceTexture, UTextureRenderTarget2D* RenderTargetTexture, ERHIFeatureLevel::Type FeatureLevel);

	/** Will generate a mask texture, used for texture dilation, and store it in the passed in render target */
	UE_DEPRECATED(6.0, "Only the removed legacy mesh paint tools used this.")
	static UE_API bool GenerateSeamMask(UMeshComponent* MeshComponent, int32 UVSet, UTextureRenderTarget2D* SeamRenderTexture, UTexture2D* Texture, UTextureRenderTarget2D* RenderTargetTexture );

	/** Returns the maximum bytes per pixel that are supported for source textures when painting. This limitation is set by CreateTempUncompressedTexture. */
	UE_DEPRECATED(6.0, "Only the removed legacy mesh paint tools used this.")
	static UE_API int32 GetMaxSupportedBytesPerPixelForPainting();

	/** Returns the pixel format that CreateTempUncompressedTexture uses to create render target data for painting. */
	UE_DEPRECATED(6.0, "Only the removed legacy mesh paint tools used this.")
	static UE_API EPixelFormat GetTempUncompressedTexturePixelFormat();

	/** Static: Creates a temporary texture used to transfer data to a render target in memory */
	UE_DEPRECATED(6.0, "Only the removed legacy mesh paint tools used this.")
	static UE_API UTexture2D* CreateScratchUncompressedTexture(UTexture2D* SourceTexture);

	/** Keep old legacy method of initializing render target data for the paint brush texture; @todo MeshPaint: Migrate to the method with texture re-use */
	UE_DEPRECATED(6.0, "Only the removed legacy mesh paint tools used this.")
	static UE_API void SetupInitialRenderTargetData(UTexture2D* InTextureSource, UTextureRenderTarget2D* InRenderTarget);

	/** Tries to find Materials using the given Texture and retrieve the corresponding material indices from the MEsh Compon*/
	UE_DEPRECATED(6.0, "Only the removed legacy mesh paint tools used this.")
	static UE_API void FindMaterialIndicesUsingTexture(const UTexture* Texture, const UMeshComponent* MeshComponent, TArray<int32>& OutIndices);
	
	/** Retrieve LOD mesh sections from MeshComponent which use one of the given textures */
	UE_DEPRECATED(6.0, "Only the removed legacy mesh paint tools used this.")
	static UE_API void RetrieveMeshSectionsForTextures(const UMeshComponent* MeshComponent, int32 LODIndex, TArray<const UTexture*> Textures, TArray<FTexturePaintMeshSectionInfo>& OutSectionInfo);

	/** Retrieve LOD mesh sections from MeshComponent which contain one of the Material Indices */
	UE_DEPRECATED(6.0, "Only the removed legacy mesh paint tools used this.")
	static UE_API void RetrieveMeshSectionsForMaterialIndices(const UMeshComponent* MeshComponent, int32 LODIndex, const TArray<int32>& MaterialIndices, TArray<FTexturePaintMeshSectionInfo>& OutSectionInfo);

	/** Retrieves all Paintable Textures from the given MeshComponent */
	UE_DEPRECATED(6.0, "Use IMeshPaintComponentAdapter::QueryPaintableTextures for each material index of the component.")
	static UE_API void RetrieveTexturesForComponent(const UMeshComponent* Component, IMeshPaintComponentAdapter* Adapter, int32& OutDefaultIndex, TArray<FPaintableTexture>& OutTextures);
};

PRAGMA_ENABLE_DEPRECATION_WARNINGS

#undef UE_API
