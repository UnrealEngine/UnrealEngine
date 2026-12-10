// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DebugViewModeVisualization.h"
#include "RenderTargetViewModeCompositor.h"

#if UE_WITH_RENDER_VISUALIZATION && WITH_DEBUG_VIEW_MODES

#include "DebugViewModeParameters.h"
#include "DebugViewModeRendering.h"
#include "Internationalization/Text.h"
#include "Nanite/NaniteVisualize.h"
#include "PostProcess/DisplayComposite.h"
#include "RenderBroker.h"
#include "ScreenPass.h"

/** The infrastructure DebugViewModeVisualization.cpp shares with the files of the debug view mode groups. */
namespace UE::Renderer::DebugViewModes::Private
{
	/** The debug view modes are grouped by the files that hold their endpoints, extra pass outputs and composition. */
	enum class EModeGroup : uint8
	{
		Complexity,
		StreamingAccuracy,
		LODColoration,
		SampledTextures,
		ShadowCasters,
	};

	/** A debug view mode offered as an endpoint. */
	struct FEndpointMode
	{
		EDebugViewShaderMode Mode;

		/** For the modes that draw LOD indices, what they stand for. */
		EDebugViewLODSource LODSource = EDebugViewLODSource::None;

		FName Endpoint;
		FName Output;

		/** The mode Nanite's debug view draws Nanite geometry with. None leaves Nanite's pixels black. */
		Nanite::EDebugViewMode NaniteMode = Nanite::EDebugViewMode::None;

		FText Description;

		/** Set by GetEndpointModes, from the group listing the mode. */
		EModeGroup Group = EModeGroup::Complexity;
	};

	/** The textures and buffers the debug view passes draw into. */
	struct FDebugViewPassOutputs
	{
		FRDGTextureRef Color = nullptr;

		/** For the modes with quad overhead, see QuadOverdraw.ush. */
		FRDGTextureRef QuadOverdraw = nullptr;

		/** The shadow caster modes' instance IDs, 0xFFFFFFFF where none was drawn. */
		FRDGTextureRef InstanceIds = nullptr;

		/** DVSM_SampledTextures' feedback, per view. */
		TArray<FSampledTexturesPick, TInlineAllocator<1>> SampledTexturesPicks;
	};

	/** The modes of all groups. */
	TConstArrayView<FEndpointMode> GetEndpointModes();

	/**
	 * The view's Nanite raster results, or null when Nanite didn't rasterize it, as it has no visible primitives. Instanced stereo
	 * rasterizes every view in one Nanite pass, so only the primary view's results are filled.
	 */
	const Nanite::FRasterResults* FindNaniteRasterResults(TConstArrayView<Nanite::FRasterResults> NaniteRasterResults, const FViewInfo& View, int32 ViewIndex);

	/**
	 * Offers the endpoint to the view. Returns the requests the debug view pass draws, and fails the others: the mesh pass draws a single
	 * debug view mode.
	 */
	TConstArrayView<const Requests::FRequest*> OfferEndpoint(Requests::FBroker& Broker, const FViewInfo& View, const FSceneViewFamily& ViewFamily,
		const FEndpointMode& EndpointMode, const FDebugViewPass* DebugViewPass, bool bHasRayTracedOverlay);

	void FailRequests(Requests::FBroker& Broker, TConstArrayView<const Requests::FRequest*> Requests, const FText& Reason);

	/**
	 * Answers the requests drawn with these parameters with the response, and fails the others: a debug view mode is drawn once, with
	 * a single set of parameters.
	 */
	void RespondToDrawnRequests(FRDGBuilder& GraphBuilder, Requests::FBroker& Broker, TConstArrayView<const Requests::FRequest*> Requests,
		const FEndpointMode& EndpointMode, const FInstancedStruct& DrawnParameters, const Requests::FResponseBuilder& Response);

	/** Draws the debug view mode's color opaque over the output, with the authoring overlay on top. */
	void AddColorLayersPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassTexture& Color, const FScreenPassTexture& AuthoringOverlay,
		const FScreenPassRenderTarget& Output, EDisplayColorEncoding OutputEncoding);
}

#endif // UE_WITH_RENDER_VISUALIZATION && WITH_DEBUG_VIEW_MODES
