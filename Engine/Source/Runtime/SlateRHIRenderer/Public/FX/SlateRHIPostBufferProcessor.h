// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/TextureRenderTarget2D.h"
#include "FX/SlatePostBufferProcessor.h"
#include "HDRHelper.h"
#include "Layout/PaintGeometry.h"
#include "Rendering/RenderingCommon.h"
#include "Rendering/SlateRenderer.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "Interfaces/SlateRHIRenderingPolicyInterface.h"
#include "ScreenPass.h"

class USlateRHIPostBufferProcessor;

/**
 * Optional scene/UI compositing context for post buffer processing.
 *
 * In SDR/HDR composite modes, the scene and UI are rendered to separate targets and the post
 * buffer input (the UI elements texture) does not yet contain the scene. Processors use this
 * context to composite the UI into the scene before processing, matching the result of drawing
 * the UI directly into the scene.
 */
struct FSlatePostBufferHDRContext
{
	/** Raw HDR scene texture to process, separate from the SDR UI elements texture. */
	FRDGTexture* HDRSceneViewportTexture = nullptr;

	/** SDR UI drawn so far (the elements texture) to composite into the scene. May be null if no UI has been drawn yet. */
	FRDGTexture* SDRCompositeUITexture = nullptr;

	/** Paper white level used when compositing the SDR UI into the HDR scene. */
	float HDRPaperWhiteInNits = UE_HDR_REFERENCE_WHITE_NITS;
	float HDRMaximumLuminanceInNits = UE_HDR_DEFAULT_MAX_LUMINANCE_NITS;

	/** Scene and UI share an encoding; skip HDR conversion. */
	bool bSceneIsSDR = false;
};

/**
 * Proxy for post buffer processor that the renderthread uses to perform processing
 * This proxy exists because generally speaking usage on UObjects on the renderthread
 * is a race condition due to UObjects being managed / updated by the game thread
 */
class FSlateRHIPostBufferProcessorProxy : public FSlatePostBufferProcessorProxy
{

public:

	virtual ~FSlateRHIPostBufferProcessorProxy() = default;

	/**
	 * Called on the render thread to run a post processing operation on the input texture and produce the output texture.
	 *
	 * @param HDRContext  Optional scene/UI compositing context, populated in SDR/HDR composite modes.
	 */
	virtual void PostProcess_Renderthread(FRDGBuilder& GraphBuilder, const FScreenPassTexture& InputTexture, const FScreenPassTexture& OutputTexture, const FSlatePostBufferHDRContext& HDRContext = FSlatePostBufferHDRContext())
	{
	}

	/** 
	 * Called when an post buffer update element is added to a renderbatch, 
	 * gives proxies a chance to queue updates to their renderthread values based on the UObject processor.
	 * These updates should likely be guarded by an 'FRenderCommandFence' to avoid duplicate updates
	 */
	virtual void OnUpdateValuesRenderThread()
	{
	}

	/**
	 * Set the UObject that we are a renderthread proxy for, useful for doing gamethread updates from the proxy
	 */
	void SetOwningProcessorObject(USlatePostBufferProcessor* InParentObject)
	{
		ParentObject = InParentObject;
	}

protected:

	/** Pointer to processor that we are a proxy for, external design constraints should ensure that this is always valid */
	TWeakObjectPtr<USlatePostBufferProcessor> ParentObject;
};

/**
 * Base class for types that can process the backbuffer scene into the slate post buffer.
 * 
 * You need to create a renderthread proxy that derives from 'FSlateRHIPostBufferProcessorProxy'
 * For an example see: USlatePostBufferBlur.
 */
class UE_DEPRECATED(5.8, "Use USlatePostBufferProcessor instead") USlateRHIPostBufferProcessor : public UObject
{

public:

	virtual ~USlateRHIPostBufferProcessor() = default;

	/**
	 * Gets proxy for this post buffer processor, for execution on the renderthread
	 */
	virtual TSharedPtr<FSlateRHIPostBufferProcessorProxy> GetRenderThreadProxy()
	{
		return nullptr;
	}
};
