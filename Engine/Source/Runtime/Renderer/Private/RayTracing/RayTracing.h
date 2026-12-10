// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RendererInterface.h"
#include "RenderGraphDefinitions.h"
#include "RayTracingDefinitions.h"
#include "RayTracingShaderBindingLayout.h"
#include "RHIDefinitions.h"
#include "ShaderCore.h"

enum class EDiffuseIndirectMethod;
enum class EReflectionsMethod;
class FRayTracingScene;
class FRayTracingShaderBindingTable;
class FRayTracingShaderBindingData;
class FScene;
class FViewInfo;
class FViewFamilyInfo;
class FGlobalDynamicReadBuffer;
class FRHICommandList;
class FRHIRayTracingShader;
struct FSceneRenderUpdateInputs;

// Settings controlling ray tracing instance caching
namespace RayTracing
{
	struct FSceneOptions
	{
		bool bTranslucentGeometry = true;
		bool bIncludeSky = true;
		bool bIncludeDecals = true;
		bool bLightingChannelsUsingAHS = true;

		FSceneOptions(
			const FScene& Scene,
			const FViewFamilyInfo& ViewFamily,
			const FViewInfo& View,
			EDiffuseIndirectMethod DiffuseIndirectMethod,
			EReflectionsMethod ReflectionsMethod);
	};
};

#if RHI_RAYTRACING

namespace RayTracing
{
	struct FGatherInstancesTaskData;

	void OnRenderBegin(const FSceneRenderUpdateInputs& SceneUpdateInputs);

	FGatherInstancesTaskData* CreateGatherInstancesTaskData(
		FSceneRenderingBulkObjectAllocator& InAllocator,
		FScene& Scene,
		uint32 NumViews);

	void AddView(
		FGatherInstancesTaskData& TaskData,
		FViewInfo& View,
		EDiffuseIndirectMethod DiffuseIndirectMethod,
		EReflectionsMethod ReflectionsMethod);
	
	void BeginGatherInstances(FGatherInstancesTaskData& TaskData, UE::Tasks::FTask FrustumCullTask);

	/** Adds a task the dynamic instance gather of this render waits for; call it before the gather begins. */
	void AddGatherDynamicInstancesPrerequisite(FGatherInstancesTaskData& TaskData, const UE::Tasks::FTask& Prerequisite);

	void BeginGatherDynamicRayTracingInstances(FGatherInstancesTaskData& TaskData);

	// Fills RayTracingScene instance list for the given View and adds relevant ray tracing data to the view. Does not reset previous scene contents.
	// This function must run on render thread
	bool FinishGatherInstances(
		FRDGBuilder& GraphBuilder,
		FGatherInstancesTaskData& TaskData,
		FRayTracingScene& RayTracingScene,
		FRayTracingShaderBindingTable& RayTracingSBT);

	void WaitForDynamicBindings(FGatherInstancesTaskData& TaskData);

	// Wait for shader bindings related tasks to complete and combine bindings from all views
	// This function must run on render thread
	bool FinishGatherVisibleShaderBindings(FGatherInstancesTaskData& TaskData);

	// Must be called after FinishGatherVisibleShaderBindings(...) completes
	TConstArrayView<FRayTracingShaderBindingData> GetVisibleShaderBindings(FGatherInstancesTaskData& TaskData);

	// Results of the instance gather, summed over the views of one scene renderer.
	struct FGatherStats
	{
		uint32 NumStaticPrimitives = 0;
		uint32 NumDynamicPrimitives = 0;

		// Visible cached instances, main and decal counted separately.
		uint32 NumCachedStaticInstances = 0;
		// Ray tracing instances of the LOD selected by each visible uncached static primitive.
		uint32 NumUncachedStaticInstances = 0;
	};

	// Must be called after the ray tracing scene's InitTask completes.
	FGatherStats GetGatherStats(const FGatherInstancesTaskData& TaskData);

	bool ShouldExcludeDecals();

	/** Add the ray generation shaders each effect may dispatch with the material ray tracing pipeline. */
	void PrepareGlobalIlluminationPlugin(const FViewInfo& View, TArray<FRHIRayTracingShader*>& OutRayGenShaders);
	void PrepareTranslucency(const FViewInfo& View, TArray<FRHIRayTracingShader*>& OutRayGenShaders);
	void PrepareVolumetricFogShadows(const FViewInfo& View, const FScene& Scene, TArray<FRHIRayTracingShader*>& OutRayGenShaders);

	/** Setup the default miss shader (required for any raytracing pipeline) */
	void SetupDefaultMissShader(FRHICommandList& RHICmdList, const FViewInfo& View);
}

#endif // RHI_RAYTRACING