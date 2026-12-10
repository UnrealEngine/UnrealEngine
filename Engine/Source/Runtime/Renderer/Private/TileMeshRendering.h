// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BasePassRendering.h"
#include "DebugViewModeRendering.h"
#include "InstanceCulling/InstanceCullingContext.h"
#include "MobileBasePassRendering.h"
#include "SceneRendering.h"
#include "VirtualShadowMaps/VirtualShadowMapArray.h"

class FCanvasRenderContext;
class FScene;
struct FMeshBatch;

/** The parameters of the passes of IRendererModule::DrawTileMesh. */
BEGIN_SHADER_PARAMETER_STRUCT(FDrawTileMeshPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FViewShaderParameters, View)
	SHADER_PARAMETER_STRUCT_INCLUDE(FInstanceCullingDrawParams, InstanceCullingDrawParams)
	SHADER_PARAMETER_STRUCT_INCLUDE(FVirtualShadowMapSamplingParameters, VirtualShadowMap)
	SHADER_PARAMETER_STRUCT_REF(FReflectionCaptureShaderData, ReflectionCapture)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FDebugViewModePassUniformParameters, DebugViewMode)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FTranslucentBasePassUniformParameters, TranslucentBasePass)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FOpaqueBasePassUniformParameters, OpaqueBasePass)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FMobileBasePassUniformParameters, MobileBasePass)
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

#if WITH_DEBUG_VIEW_MODES
/** Draws the tile render's mesh for its requests of TileMesh::Endpoints::MaterialTexCoordScalesEndpoint, and responds to them. */
void RespondToMaterialTexCoordScalesRequests(FRDGBuilder& GraphBuilder, UE::Renderer::Requests::FBroker& Broker, const FCanvasRenderContext& RenderContext,
	const FScene* Scene, const FViewInfo& View, EShadingPath ShadingPath, const FMeshBatch& Mesh, const FDrawTileMeshPassParameters& TilePassParameters);
#endif
