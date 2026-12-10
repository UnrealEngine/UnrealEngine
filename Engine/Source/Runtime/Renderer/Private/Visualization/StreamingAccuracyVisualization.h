// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "UObject/NameTypes.h"

class FRDGBuilder;
class FSceneRenderer;
struct FScreenPassRenderTarget;
struct FScreenPassTexture;
enum class EDisplayColorEncoding : uint8;

namespace UE::Renderer::DebugViewModes::Private
{
	struct FEndpointMode;
}

/** The texture streaming accuracy debug view modes. */
namespace UE::Renderer::DebugViewModes::StreamingAccuracy
{
	inline const FLazyName PrimitiveDistanceAccuracyEndpoint(TEXT("MetaPass.PrimitiveDistanceAccuracy"));
	inline const FLazyName MeshUVDensityAccuracyEndpoint(TEXT("MetaPass.MeshUVDensityAccuracy"));
	inline const FLazyName MaterialTextureScaleAccuracyEndpoint(TEXT("MetaPass.MaterialTextureScaleAccuracy"));
	inline const FLazyName RequiredTextureResolutionEndpoint(TEXT("MetaPass.RequiredTextureResolution"));

	TConstArrayView<Private::FEndpointMode> GetEndpointModes();

	/** Draws the mode the view mode compositor requested, DebugView being its endpoint's primary output, into the output. */
	void Compose(FRDGBuilder& GraphBuilder, const FSceneRenderer& Renderer, int32 ViewIndex, const Private::FEndpointMode& EndpointMode,
		const FScreenPassTexture& DebugView, const FScreenPassTexture& AuthoringOverlay, const FScreenPassRenderTarget& Output, EDisplayColorEncoding OutputEncoding);
}
