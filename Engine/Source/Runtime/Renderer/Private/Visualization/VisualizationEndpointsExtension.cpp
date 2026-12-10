// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CSMDepthBuffersVisualization.h"
#include "DepthOfFieldVisualization.h"
#include "DistanceFieldVisualization.h"
#include "GBufferHintsVisualization.h"
#include "IESAtlasVisualization.h"
#include "IlluminanceMeterVisualization.h"
#include "LightFunctionAtlasVisualization.h"
#include "LocalFogVolumeVisualization.h"
#include "RectLightAtlasVisualization.h"
#include "RenderTargetViewModeCompositor.h"
#include "SceneExtensions.h"
#include "SceneRendering.h"
#include "ShadingModelVisualization.h"
#include "ShowFlags/EditorShowFlags.h"
#include "SkyAtmosphereVisualization.h"
#include "SparseVolumeTextureStreamingVisualization.h"
#include "StationaryLightOverlapVisualization.h"
#include "SubsurfaceVisualization.h"
#include "ToonProfileVisualization.h"

#if UE_WITH_RENDER_VISUALIZATION

namespace UE::Renderer::Visualization
{
	/**
	 * Answers the visualization endpoints of the systems that have no scene extension of their own, after all rendering.
	 */
	class FVisualizationEndpointsExtension : public ISceneExtension
	{
		DECLARE_SCENE_EXTENSION(, FVisualizationEndpointsExtension);

	public:
		class FRenderer : public ISceneExtensionRenderer
		{
			DECLARE_SCENE_EXTENSION_RENDERER(FRenderer, FVisualizationEndpointsExtension);

		public:
			explicit FRenderer(FSceneRenderer& InSceneRenderer)
				: ISceneExtensionRenderer(InSceneRenderer)
				, SceneRenderer(InSceneRenderer)
			{
			}

			virtual void PostRender(FRDGBuilder& GraphBuilder) override
			{
				CSMDepthBuffers::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				DepthOfField::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				DistanceField::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				GBufferHints::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				IESAtlas::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				IlluminanceMeter::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				LightFunctionAtlas::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				LocalFogVolume::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				RectLightAtlas::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				ShadingModels::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				SkyAtmosphere::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				SparseVolumeTextureStreaming::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				StationaryLightOverlap::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				Subsurface::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				ToonProfile::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
			}

		private:
			FSceneRenderer& SceneRenderer;
		};

		using ISceneExtension::ISceneExtension;

		virtual ISceneExtensionRenderer* CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags) override
		{
			FSceneRenderer* SceneRenderer = InSceneRenderer.AsSceneRenderer();
			if (EngineShowFlags.As<FEditorShowFlags>().HitProxies || !SceneRenderer || InSceneRenderer.Views.IsEmpty())
			{
				return nullptr;
			}

			return new FRenderer(*SceneRenderer);
		}
	};

	IMPLEMENT_SCENE_EXTENSION(FVisualizationEndpointsExtension);
}

#endif // UE_WITH_RENDER_VISUALIZATION
