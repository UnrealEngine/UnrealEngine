// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SceneViewExtension.h"
#include "RenderGraphFwd.h"
// Complete FRDGPooledBuffer: the TRefCountPtr members below release in whichever TU destroys the extension.
#include "RenderGraphResources.h"
#include "Templates/RefCounting.h"
#include "VisualLogger/VisualLoggerDefines.h"

// The view extension and its global shaders exist only to present the debug-draw pools.
// When UE_DEBUG_RENDERING_ENABLED is off the pools are never allocated and nothing constructs this extension.
// Guard it out to match the public API (DebugDraw.h) and the module lifecycle (DebugDrawModule.cpp).
#if UE_DEBUG_RENDERING_ENABLED

class FDebugDrawViewExtension : public FSceneViewExtensionBase
{
public:
	explicit FDebugDrawViewExtension(const FAutoRegister& AutoReg);

	virtual void PostRenderViewFamily_RenderThread(FRDGBuilder& GraphBuilder, FSceneViewFamily& InViewFamily) override;
	virtual void PostRenderView_RenderThread(FRDGBuilder& GraphBuilder, FSceneView& InView) override;

	virtual int32 GetPriority() const override
	{
		return -1;
	}

	/**
	 * Indexed by EPoolTier (0 = AlwaysOnTop, 1 = WorldDepthOpaque, 2 = WorldDepthTranslucent).
	 * Public so a static_assert in the .cpp can verify it matches EPoolTier::Count.
	 */
	static constexpr int32 NumTiers = 3;

protected:
	virtual bool IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const override;

	/** Maximum number of atlas pages the text pass can dispatch in one tier. Slate ships with single-digit page counts in practice. */
	static constexpr int32 MaxAtlasPages = 32;

private:
	/** Valid for the duration of a single RDG build; populated in PostRenderViewFamily, consumed per view. */
	FRDGBufferRef FrameLineBuffer_RT[NumTiers] = {};
	FRDGBufferRef FrameTriangleBuffer_RT[NumTiers] = {};
	int32 FrameLineCount_RT[NumTiers] = {};
	int32 FrameTriangleCount_RT[NumTiers] = {};
	FRDGTextureRef FrameTargetTexture_RT = nullptr;

	/**
	 * Builder that owns the Frame*_RT resources; PostRenderView refuses to draw when handed a different one.
	 * Guards the interleaved-builder hazard: RDG refs are only valid within their owning builder.
	 * If the renderer ever overlaps two families' builds, drawing view A with family B's state would reference foreign RDG resources.
	 */
	FRDGBuilder* FrameGraphBuilder_RT = nullptr;

	/**
	 * Frame-local depth attachment seeded from scene depth.
	 * Bound on the WorldDepth passes so debug primitives occlude each other and are occluded by world geometry.
	 * Null when no WorldDepth primitives were submitted this frame.
	 */
	FRDGTextureRef FrameDepthTexture_RT = nullptr;

	/**
	 * Per-tier, per-atlas-page text rendering ranges into FrameTextGlyphBuffer_RT[Tier].
	 * Each entry is one DrawPrimitive invocation; the atlas-page index selects which RHITexture to bind.
	 */
	struct FTextPageRange
	{
		int32 BaseInstance = 0;
		int32 NumInstances = 0;
		uint8 AtlasPage = 0;
	};
	FRDGBufferRef FrameTextGlyphBuffer_RT[NumTiers] = {};
	TArray<FTextPageRange, TInlineAllocator<8>> FrameTextRanges_RT[NumTiers];

	/** FTextureRHIRef so the snapshot keeps each atlas page alive across the entire RT pass. */
	TArray<FTextureRHIRef, TInlineAllocator<8>> FrameAtlasPageTextures_RT;

	/** True if at least one entry of FrameAtlasPageTextures_RT is non-null; used as an early-exit sentinel for the text pass. */
	bool bAnyAtlasPageValid_RT = false;

	/**
	 * Pooled uploads shared across the view families of one handoff generation.
	 * View-order-independent content (AlwaysOnTop, WD-Opaque, and WD-Translucent when its per-family camera sort does not apply)
	 * is uploaded by the first PostRenderViewFamily after a handoff and re-registered by every further family,
	 * instead of re-copying the full snapshot into a fresh transient buffer per family.
	 * WD-Translucent content under the camera sort stays per-family (the sorted order genuinely differs per family).
	 * Entries persist across frames while the handoff is skipped (empty-empty edge detect), matching the last-known-shapes behavior.
	 */
	uint64 CachedUploadGeneration_RT = MAX_uint64;
	TRefCountPtr<FRDGPooledBuffer> CachedLineBuffers_RT[NumTiers];
	TRefCountPtr<FRDGPooledBuffer> CachedTriangleBuffers_RT[NumTiers];
	TRefCountPtr<FRDGPooledBuffer> CachedTextGlyphBuffers_RT[NumTiers];
	TArray<FTextPageRange, TInlineAllocator<8>> CachedTextRanges_RT[NumTiers];
};

#endif // UE_DEBUG_RENDERING_ENABLED
