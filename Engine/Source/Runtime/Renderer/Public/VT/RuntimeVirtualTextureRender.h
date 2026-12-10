// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "RHIAccess.h"
#include "VT/RuntimeVirtualTextureEnum.h"

class FRHITexture;
class FRDGBuilder;
class FScene;
class FSceneInterface;
struct IPooledRenderTarget;
class ISceneRenderer;
class URuntimeVirtualTextureComponent;

namespace RuntimeVirtualTexture
{
	/** Enum for our maximum RenderPages() batch size. */
	enum { MaxRenderPageBatch = 8 };

	/** Structure containing a texture layer target description for a call for RenderPages(). */
	struct FRenderPageTarget
	{
		/** Physical target to render to. */
		IPooledRenderTarget* PooledRenderTarget = nullptr;
	};

	/** A single page description. Multiple of these can be placed in a single FRenderPageBatchDesc batch description. */
	struct FRenderPageDesc
	{
		/** vLevel to render at. */
		uint8 vLevel;
		/** UV range to render in virtual texture space. */
		FBox2D UVRange;
		/** Destination box to render in texel space of the target physical texture. */
		FIntRect DestRect[MaxTextureLayers];
	};

	/** A description of a batch of pages to be rendered with a single call to RenderPages(). */
	struct FRenderPageBatchDesc
	{
		/** Scene to use when rendering the batch. */
		ISceneRenderer* SceneRenderer;
		/** Unique object ID of the runtime virtual texture that we are rendering. */
		int32 RuntimeVirtualTextureId;
		/** Virtual texture UV space to world space transform. */
		FTransform UVToWorld;
		/** Virtual texture world space bounds. */
		FBox WorldBounds;
		/** Material type of the runtime virtual texture that we are rendering. */
		ERuntimeVirtualTextureMaterialType MaterialType;
		/** Max mip level of the runtime virtual texture that we are rendering. */
		uint8 MaxLevel;
		/** Set to true to clear before rendering. */
		bool bClearTextures;
		/** Set to true for thumbnail rendering. */
		bool bIsThumbnails;
		/** Fixed BaseColor to apply. Uses alpha channel to blend with material output. */
		FLinearColor FixedColor;
		/** CustomData that can be read in the material. */
		FVector4f CustomMaterialData;

		/** Physical texture targets to render to. */
		FRenderPageTarget Targets[MaxTextureLayers];
		
		/** Number of pages to render. */
		int32 NumPageDescs;
		/** Page descriptions for each page in the batch. */
		FRenderPageDesc PageDescs[MaxRenderPageBatch];
	};

	/** Opaque class with context for rendering a batch of pages. */
	class FBatchRenderContext;

	/** Returns true if the scene is initialized for rendering to runtime virtual textures. Always check this before calling RenderPages(). */
	RENDERER_API bool IsSceneReadyToRender(FSceneInterface* Scene);

	/** Render a batch of pages for a runtime virtual texture. */
	RENDERER_API void RenderPages(FRDGBuilder& GraphBuilder, FRenderPageBatchDesc const& InDesc);

	/** Get a context for rendering a batch of pages. */
	FBatchRenderContext const* InitPageBatch(FRDGBuilder& GraphBuilder, FRenderPageBatchDesc const& InDesc);
	/** Do rendering for all pages in a context. */
	void RenderPageBatch(FRDGBuilder& GraphBuilder, FBatchRenderContext const& InBatch);
	/** Finalize all pages in a context to their final physical location. */
	void FinalizePageBatch(FRDGBuilder& GraphBuilder, FBatchRenderContext const& InBatch);
}
