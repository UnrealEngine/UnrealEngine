// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "DebugViewModeHelpers.h"
#include "RenderGraphFwd.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

class FSceneRenderer;
class FSceneViewFamily;
enum class EDebugViewLODSource : uint8;
struct FSceneTextures;

namespace Nanite
{
	struct FRasterResults;
}

namespace UE::Renderer::ViewModes
{
	class IRenderTargetViewModeCompositor;
}

/**
 * Debug view modes as endpoints. A debug view mode draws the scene with debug materials (the DebugViewMode mesh pass, and Nanite's debug
 * view) into an offscreen texture, before the base pass. When only its endpoint is requested, the view renders as usual. When its show
 * flag is set, the view mode compositor draws it, and the base pass is skipped. The mesh pass draws a single debug view mode per view
 * family.
 */
namespace UE::Renderer::DebugViewModes
{
	inline const FLazyName ShaderComplexityEndpoint(TEXT("MetaPass.ShaderComplexity"));
	inline const FLazyName ShaderComplexityContainedQuadOverheadEndpoint(TEXT("MetaPass.ShaderComplexityContainedQuadOverhead"));
	inline const FLazyName ShaderComplexityBleedingQuadOverheadEndpoint(TEXT("MetaPass.ShaderComplexityBleedingQuadOverhead"));
	inline const FLazyName QuadComplexityEndpoint(TEXT("MetaPass.QuadComplexity"));
	inline const FLazyName LWCComplexityEndpoint(TEXT("MetaPass.LWCComplexity"));

	inline const FLazyName PrimitiveDistanceAccuracyEndpoint(TEXT("MetaPass.PrimitiveDistanceAccuracy"));
	inline const FLazyName MeshUVDensityAccuracyEndpoint(TEXT("MetaPass.MeshUVDensityAccuracy"));
	inline const FLazyName MaterialTextureScaleAccuracyEndpoint(TEXT("MetaPass.MaterialTextureScaleAccuracy"));
	inline const FLazyName RequiredTextureResolutionEndpoint(TEXT("MetaPass.RequiredTextureResolution"));

	inline const FLazyName LODColorationEndpoint(TEXT("MetaPass.LODColoration"));
	inline const FLazyName HLODColorationEndpoint(TEXT("MetaPass.HLODColoration"));
	inline const FLazyName StreamingTextureDeficitEndpoint(TEXT("MetaPass.StreamingTextureDeficit"));
	inline const FLazyName StreamingTextureResidencyEndpoint(TEXT("MetaPass.StreamingTextureResidency"));
	inline const FLazyName StreamingMeshLODDeficitEndpoint(TEXT("MetaPass.StreamingMeshLODDeficit"));
	inline const FLazyName StreamingMeshLODResidencyEndpoint(TEXT("MetaPass.StreamingMeshLODResidency"));

	// Named with the shadow endpoints they belong with: the shadow casters are classified with the virtual shadow maps.
	inline const FLazyName ShadowCastersEndpoint(TEXT("Shadow.Virtual.Casters"));
	inline const FLazyName FarShadowCastersEndpoint(TEXT("Shadow.FarCasters"));

	/** The output of the complexity endpoints. */
	inline const FLazyName ComplexityEndpointOutput(TEXT("Complexity"));

	/** The output of the accuracy, LOD coloration, streaming and shadow caster endpoints. */
	inline const FLazyName ColorEndpointOutput(TEXT("Color"));

	/** The DebugViewMode mesh pass drawn offscreen, for the view family's debug view mode the view mode compositor draws, or a request. */
	struct FOffscreenPass
	{
		EDebugViewShaderMode Mode = DVSM_None;
		EDebugViewLODSource LODSource{};

		/** Of type GetDebugViewModeParametersType(Mode), or none. */
		FInstancedStruct Parameters;
	};

	/**
	 * The offscreen pass the view family's render draws for all its views, or null. Set up before visibility, which sets up its mesh draws,
	 * after the view mode compositor added its requests. Null when the view family's debug view mode replaces the base pass instead, and
	 * for the view families of custom render passes.
	 */
	const FOffscreenPass* FindOffscreenPass(const FSceneViewFamily& ViewFamily);

	/** Whether the base pass is skipped, as the view mode compositor draws the view family's debug view mode from the offscreen pass. */
	bool IsBasePassReplacedByViewMode(const FSceneViewFamily& ViewFamily);

	/**
	 * Answers the endpoints, drawing the offscreen debug view passes.
	 */
	void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, FSceneRenderer& Renderer, const FSceneTextures& SceneTextures,
		TConstArrayView<Nanite::FRasterResults> NaniteRasterResults, bool bHasRayTracedOverlay);

	/**
	 * Turns off the view family's debug view mode if the view mode compositor doesn't draw it, e.g. without on-screen debug, with mobile
	 * multi-view, or for a custom render pass: it's only shown on screen. The view family then renders as usual, and the endpoints can
	 * still be requested. Call on the scene renderer's view families, before their views are set up.
	 */
	void DisableViewModeWithoutCompositor(FSceneViewFamily& ViewFamily);
}

/**
 * The debug view modes of FRenderTargetViewModeCompositor: translates the view family's debug view mode to a request for its endpoint,
 * and draws it with a legend, colorizing the complexity.
 */
namespace UE::Renderer::DebugViewModes::ViewModes
{
	TUniquePtr<UE::Renderer::ViewModes::IRenderTargetViewModeCompositor> CreateRenderTargetCompositor();
}
