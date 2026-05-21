// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SceneViewExtension.h"
#include "RenderGraphFwd.h"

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

private:
	/** Valid for the duration of a single RDG build; populated in PostRenderViewFamily, consumed per view. */
	FRDGBufferRef FrameLineBuffer_RT[NumTiers] = {};
	FRDGBufferRef FrameTriangleBuffer_RT[NumTiers] = {};
	int32 FrameLineCount_RT[NumTiers] = {};
	int32 FrameTriangleCount_RT[NumTiers] = {};
	FRDGTextureRef FrameTargetTexture_RT = nullptr;
	/**
	 * Frame-local depth attachment seeded from scene depth.
	 * Bound on the WorldDepth passes so debug primitives occlude each other and are occluded by world geometry.
	 * Null when no WorldDepth primitives were submitted this frame.
	 */
	FRDGTextureRef FrameDepthTexture_RT = nullptr;
};
