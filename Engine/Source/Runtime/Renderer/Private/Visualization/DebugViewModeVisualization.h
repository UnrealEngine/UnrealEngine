// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
 * view) into textures of its own, before the base pass. When only its endpoint is requested, the view renders as usual. When its show
 * flag is set, the view mode compositor draws it, and the base pass is skipped. The mesh pass draws a single debug view mode per view
 * family.
 */
namespace UE::Renderer::DebugViewModes
{
	/** The output of the endpoints of all groups but complexity, which name theirs in their headers. */
	inline const FLazyName ColorEndpointOutput(TEXT("Color"));

	/** The debug view pass: the debug view mode the DebugViewMode mesh pass draws, the view family's that the view mode compositor draws, or a requested one. */
	struct FDebugViewPass
	{
		EDebugViewShaderMode Mode = DVSM_None;
		EDebugViewLODSource LODSource{};

		/** Of type GetDebugViewModeParametersType(Mode), or none. */
		FInstancedStruct Parameters;
	};

	/**
	 * The debug view pass the view family's render draws for all its views, or null. Set up before visibility, which sets up its mesh draws,
	 * after the view mode compositor added its requests. Null when the base pass draws the view family's debug view mode instead, and
	 * for the view families of custom render passes.
	 */
	const FDebugViewPass* FindDebugViewPass(const FSceneViewFamily& ViewFamily);

	/** Whether the base pass is skipped, as the view mode compositor draws the view family's debug view mode from the debug view pass. */
	bool IsBasePassReplacedByViewMode(const FSceneViewFamily& ViewFamily);

	/**
	 * Answers the endpoints, drawing the debug view passes.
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
