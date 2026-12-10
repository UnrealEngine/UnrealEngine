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

/** The LOD coloration and streaming debug view modes. */
namespace UE::Renderer::DebugViewModes::LODColoration
{
	inline const FLazyName LODColorationEndpoint(TEXT("MetaPass.LODColoration"));
	inline const FLazyName HLODColorationEndpoint(TEXT("MetaPass.HLODColoration"));
	inline const FLazyName StreamingTextureDeficitEndpoint(TEXT("MetaPass.StreamingTextureDeficit"));
	inline const FLazyName StreamingTextureResidencyEndpoint(TEXT("MetaPass.StreamingTextureResidency"));
	inline const FLazyName StreamingMeshLODDeficitEndpoint(TEXT("MetaPass.StreamingMeshLODDeficit"));
	inline const FLazyName StreamingMeshLODResidencyEndpoint(TEXT("MetaPass.StreamingMeshLODResidency"));

	TConstArrayView<Private::FEndpointMode> GetEndpointModes();

	/** Draws the mode the view mode compositor requested, DebugView being its endpoint's primary output, into the output. */
	void Compose(FRDGBuilder& GraphBuilder, const FSceneRenderer& Renderer, int32 ViewIndex, const Private::FEndpointMode& EndpointMode,
		const FScreenPassTexture& DebugView, const FScreenPassTexture& AuthoringOverlay, const FScreenPassRenderTarget& Output, EDisplayColorEncoding OutputEncoding);
}
