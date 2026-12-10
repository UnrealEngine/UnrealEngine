// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "SceneRendering.h"
#include "Shadows/ShadowDebugDump.h"

class FPrimitiveSceneInfo;
class FProjectedShadowInfo;
struct FPrimitiveViewRelevance;

namespace UE::Shadow
{
	/**
	 * What the raster views of one main view read from it, taken on the render thread at a point where the render thread no longer
	 * changes it for this frame's shadow setup. Raster views may then be built on tasks while the render thread changes the main view.
	 * Immutable after construction.
	 */
	struct FMainViewCapture
	{
		explicit FMainViewCapture(const FViewInfo& InMainView);

		const FViewInfo& MainView;

		/** Copy of the main FSceneView with the state every raster view of it shares. */
		FSceneView SceneView;

		FViewInfo::FViewDependentUniformBufferInputs UniformBufferInputs;

		/** The main view's uniform buffer parameters, whose fields other than the view dependent ones every raster view shares. */
		FViewUniformShaderParameters UniformBufferParameters;

		FViewMatrices PrevViewMatrices;

#if UE_SHADOW_DEBUG_DUMP
		/** Whether raster views keep their uniform buffer parameters for the pending shadow debug dump. */
		bool bKeepUniformParametersForDebugDump = false;
#endif
	};

	/** Subject kinds that gather with different view state in one shadow map. */
	enum class ERasterSubjectKind : uint8
	{
		/** Opaque subjects. The map's mesh draw commands and culling also use this view. */
		Opaque,
		/** Translucent and heterogeneous volume subjects. */
		TranslucentAndVolume,
	};

	/**
	 * The view a CPU-rasterized shadow map gathers and draws its meshes with: a copy of the main view's FSceneView with the
	 * light's view rotation, the shadow LOD scale and the shadow's per-subject-kind state. Its views and uniform buffer are built once and
	 * never modified; its dynamic primitive collector is filled by the gather and uploaded after it.
	 */
	class FShadowRasterView
	{
	public:
		FShadowRasterView(const FMainViewCapture& MainViewCapture, const FProjectedShadowInfo& Shadow, FGPUSceneDynamicContext& DynamicContext);

		/** The view subjects of the given kind gather and draw with. Every kind shares the view uniform buffer. */
		const FSceneView& GetDrawView(ERasterSubjectKind Kind) const
		{
			return (Kind == ERasterSubjectKind::TranslucentAndVolume && TranslucentAndVolumeView.IsSet()) ? TranslucentAndVolumeView.GetValue() : OpaqueView;
		}

		/** The main view this raster view was copied from. */
		const FViewInfo& GetMainView() const
		{
			return MainView;
		}

		/** The primitive's main view relevance when the main view computed it this frame, else its relevance in this view. */
		FPrimitiveViewRelevance GetRelevance(const FPrimitiveSceneInfo& PrimitiveSceneInfo, ERasterSubjectKind Kind) const;

		/** Collects the dynamic primitives the gathered meshes of every subject kind reference. */
		FGPUScenePrimitiveCollector& GetDynamicPrimitiveCollector()
		{
			return DynamicPrimitiveCollector;
		}

		const FGPUScenePrimitiveCollector& GetDynamicPrimitiveCollector() const
		{
			return DynamicPrimitiveCollector;
		}

		const TUniformBufferRef<FViewUniformShaderParameters>& GetViewUniformBuffer() const
		{
			return OpaqueView.ViewUniformBuffer;
		}

		/** Uploads the collected dynamic primitives to the GPU scene; GPU instance data writers run with the opaque view. */
		void UploadDynamicPrimitives(FRDGBuilder& GraphBuilder, FGPUScene& GPUScene, UE::Renderer::Private::IShadowInvalidatingInstances* ShadowInvalidatingInstances);

#if UE_SHADOW_DEBUG_DUMP
		/** The parameters of the view uniform buffer while a shadow debug dump is pending, else null. */
		const FViewUniformShaderParameters* GetDebugUniformParameters() const
		{
			return DebugUniformParameters.Get();
		}
#endif

	private:
		const FViewInfo& MainView;
		FSceneView OpaqueView;
		TOptional<FSceneView> TranslucentAndVolumeView;
		FGPUScenePrimitiveCollector DynamicPrimitiveCollector;
#if UE_SHADOW_DEBUG_DUMP
		TUniquePtr<FViewUniformShaderParameters> DebugUniformParameters;
#endif
	};
}
