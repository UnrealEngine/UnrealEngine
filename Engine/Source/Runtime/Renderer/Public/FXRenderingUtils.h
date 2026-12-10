// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "RenderGraphFwd.h"
#include "Shader.h"
#include "RHIDefinitions.h"
#include "SceneRenderTargetParameters.h"

class FMaterial;
class FPrimitiveSceneProxy;
class FRDGBuilder;
class FRHIShaderResourceView;
class FSceneInterface;
class FSceneView;
class FSceneViewFamily;
class FShaderParametersMetadata;
class FSceneUniformBuffer;
class FViewInfo;
class FGlobalDistanceFieldParameterData;
class FSceneTextureUniformParameters;
class FSubstratePublicGlobalUniformParameters;
DECLARE_UNIFORM_BUFFER_STRUCT(FSceneUniformParameters, RENDERER_API)
DECLARE_UNIFORM_BUFFER_STRUCT(FNaniteRayTracingUniformParameters, RENDERER_API)

#if RHI_RAYTRACING
class FRHIRayTracingScene;
class FRayTracingShaderBindingData;
class FRayTracingMeshCommandStorage;
#endif

/**
 * Ray tracing scene resources for external systems that trace against the scene from RDG passes.
 */
BEGIN_SHADER_PARAMETER_STRUCT(FFXRayTracingSceneParameters, RENDERER_API)
	SHADER_PARAMETER_RDG_BUFFER_SRV(RaytracingAccelerationStructure, TLAS)
	// Inline ray tracing binding data. Null when the scene has no inline shader binding table.
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FRayTracingSceneMetadataRecord>, RayTracingSceneMetadata)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FNaniteRayTracingUniformParameters, NaniteRayTracing)
END_SHADER_PARAMETER_STRUCT()

namespace UE::FXRenderingUtils
{
	RENDERER_API TConstStridedView<FSceneView> ConvertViewArray(TConstArrayView<FViewInfo> Views);
	RENDERER_API FIntRect GetRawViewRectUnsafe(const FSceneView& View);

	RENDERER_API bool CanMaterialRenderBeforeFXPostOpaque(const FSceneViewFamily& ViewFamily, const FPrimitiveSceneProxy& SceneProxy, const FMaterial& Material);

	RENDERER_API const FGlobalDistanceFieldParameterData* GetGlobalDistanceFieldParameterData(TConstStridedView<FSceneView> Views);

	/**
	 * Re-points ParameterData's resources at the current global distance field of the view state ViewKey came from, for callers simulating outside a scene render.
	 * Clipmap transforms are left untouched, so ViewKey must be the view that produced them or the resources will not match.
	 */
	RENDERER_API bool RefreshGlobalDistanceFieldResources(FSceneInterface* Scene, uint32 ViewKey, FGlobalDistanceFieldParameterData& InOutParameterData);

	RENDERER_API FRDGTextureRef GetSceneVelocityTexture(const FSceneView& View);

	RENDERER_API TRDGUniformBufferRef<FSceneTextureUniformParameters> GetOrCreateSceneTextureUniformBuffer(
		FRDGBuilder& GraphBuilder,
		TConstStridedView<FSceneView> Views,
		ERHIFeatureLevel::Type FeatureLevel,
		ESceneTextureSetupMode SetupMode = ESceneTextureSetupMode::All);

	RENDERER_API TRDGUniformBufferRef<FSubstratePublicGlobalUniformParameters> GetSubstratePublicGlobalUniformBuffer(
		FRDGBuilder& GraphBuilder,
		TConstStridedView<FSceneView> Views);

	namespace DistanceFields
	{
		RENDERER_API const FShaderParametersMetadata* GetObjectBufferParametersMetadata();
		RENDERER_API const FShaderParametersMetadata* GetAtlasParametersMetadata();

		RENDERER_API bool HasDataToBind(const FSceneView& View);

		RENDERER_API void SetupObjectBufferParameters(FRDGBuilder& GraphBuilder, uint8* DestinationData, const FSceneView* View);
		RENDERER_API void SetupAtlasParameters(FRDGBuilder& GraphBuilder, uint8* DestinationData, const FSceneView* View);
	}

	/**
	 * Creates a minimal Scene Uniform buffer for the given Scene, allocated using the FRDGBuilder (making it safe to keep reference).
	 */
	RENDERER_API FSceneUniformBuffer &CreateSceneUniformBuffer(FRDGBuilder& GraphBuilder, const FSceneInterface* Scene);
	/**
	 * Get the RDG uniform buffer from the FSceneUniformBuffer (not exposed in public API).
	 */
	RENDERER_API TRDGUniformBufferRef<FSceneUniformParameters> GetSceneUniformBuffer(FRDGBuilder& GraphBuilder, FSceneUniformBuffer &SceneUniformBuffer);

	namespace RayTracing
	{
		/**
		 * Fills ray tracing scene resources for the given view, to be declared in RDG pass parameters.
		 * Returns false and leaves TLAS / RayTracingSceneMetadata null when the view has no ray tracing scene.
		 */
		RENDERER_API bool SetupSceneParameters(FRDGBuilder& GraphBuilder, const FSceneInterface& Scene, const FSceneView& View, FFXRayTracingSceneParameters& OutParameters);

		// Availability queries for code that runs outside RDG setup (e.g. provider selection). Resources should come from SetupSceneParameters.
		RENDERER_API bool HasRayTracingScene(const FSceneInterface& Scene);
		RENDERER_API bool HasInlineRayTracingBindingDataBuffer(const FSceneInterface& Scene);

#if RHI_RAYTRACING
		UE_DEPRECATED(6.0, "Use SetupSceneParameters and declare FFXRayTracingSceneParameters in the RDG pass parameters instead.")
		RENDERER_API FRDGBufferSRVRef GetRayTracingSceneViewRDG(const FSceneInterface& Scene, const FSceneView& View);

		UE_DEPRECATED(6.0, "Use SetupSceneParameters and declare FFXRayTracingSceneParameters in the RDG pass parameters instead.")
		RENDERER_API FRDGBufferSRVRef GetInlineRayTracingBindingDataBufferRDG(FRDGBuilder& GraphBuilder, const FSceneInterface& Scene);

		UE_DEPRECATED(6.0, "Bypasses RDG dependency tracking. Use SetupSceneParameters and declare FFXRayTracingSceneParameters in the RDG pass parameters instead.")
		RENDERER_API FRHIRayTracingScene* GetRayTracingScene(const FSceneInterface& Scene, const FSceneView& View);

		UE_DEPRECATED(6.0, "Bypasses RDG dependency tracking. Use SetupSceneParameters and declare FFXRayTracingSceneParameters in the RDG pass parameters instead.")
		RENDERER_API FRHIShaderResourceView* GetRayTracingSceneView(FRHICommandListBase& RHICmdList, const FSceneInterface& Scene, const FSceneView& View);

		UE_DEPRECATED(6.0, "Bypasses RDG dependency tracking. Use SetupSceneParameters and declare FFXRayTracingSceneParameters in the RDG pass parameters instead, or HasInlineRayTracingBindingDataBuffer to query availability.")
		RENDERER_API FRHIShaderResourceView* GetInlineRayTracingBindingDataBuffer(const FSceneInterface& Scene);

		RENDERER_API FShaderBindingTableRHIRef CreateShaderBindingTable(FRHICommandListBase& RHICmdList, const FSceneInterface* Scene,  uint32 LocalBindingDataSize);
		RENDERER_API TConstArrayView<FRayTracingShaderBindingData> GetVisibleRayTracingShaderBindings(const FSceneView& View);
		RENDERER_API const FRayTracingMeshCommandStorage* GetRayTracingMeshCommands(const FSceneInterface* Scene);
#endif // RHI_RAYTRACING
	}
}
