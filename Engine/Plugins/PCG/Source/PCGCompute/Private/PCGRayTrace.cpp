// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGRayTrace.h"

#include "PCGComputeModule.h"
#include "PCGRayTracingUVCache.h"

#include "BuiltInRayTracingShaders.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "EngineModule.h"
#include "FXRenderingUtils.h"
#include "GlobalShader.h"
#include "PipelineStateCache.h"
#include "RHI.h"
#include "RHIGPUReadback.h"
#include "RayTracingPayloadType.h"
#include "RayTracingShaderBindingLayout.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RendererUtils.h"
#include "SceneInterface.h"
#include "ScenePrivate.h"
#include "ScenePrimitiveDataRenderer.h"
#include "SceneUniformBuffer.h"
#include "SceneView.h"
#include "ShaderParameterStruct.h"

#if RHI_RAYTRACING
class FPCGRayTraceCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FPCGRayTraceCS)
	SHADER_USE_PARAMETER_STRUCT(FPCGRayTraceCS, FGlobalShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, InOutPackedData)
		SHADER_PARAMETER_RDG_BUFFER_SRV(RaytracingAccelerationStructure, InTLAS)
		SHADER_PARAMETER_RESOURCE_COLLECTION(FResourceCollection, InPrimitiveUVCollection)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, InPrimitiveUVOffsets)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FRayTracingSceneMetadataRecord>, InRayTracingSceneMetadata)
		SHADER_PARAMETER(FVector3f, InPreViewTranslation)
		SHADER_PARAMETER(int32, InNumRays)
		SHADER_PARAMETER(int32, InTexCoordsChannelIndex)

		// These might just be here to prompt RG to create a resource. Its bound statically in addpass.
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FNaniteRayTracingUniformParameters, NaniteRayTracing)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters, Scene)
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT_INCLUDE(FGPUSceneResourceParameters, GPUSceneParameters)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsRayTracingEnabledForProject(Parameters.Platform)
			&& IsBindlessEnabledForRayTracing(FShaderPlatformConfig::GetBindlessConfiguration(Parameters.Platform));
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);

		OutEnvironment.SetDefine(TEXT("PCG_NUM_THREADS_PER_GROUP"), NumThreadsPerGroup);
		OutEnvironment.SetDefine(TEXT("VF_SUPPORTS_PRIMITIVE_SCENE_DATA"), 1);
		OutEnvironment.SetDefine(TEXT("USE_GLOBAL_GPU_SCENE_DATA"), 1);
		OutEnvironment.SetDefine(TEXT("PCG_RAY_CULLED"), FString::FromInt(PCGRaytraceConstants::RAY_CULLED));
		OutEnvironment.SetDefine(TEXT("PCG_RAY_TRACE_PACKED_BUFFER_STRIDE_UINTS"), FString::FromInt(PCGRaytraceConstants::RAY_TRACE_PACKED_BUFFER_STRIDE_UINTS));
		
		OutEnvironment.CompilerFlags.Add(CFLAG_SupportsMinimalBindless);
		OutEnvironment.CompilerFlags.Add(CFLAG_InlineRayTracing);
		OutEnvironment.CompilerFlags.Add(CFLAG_ForceDXC);
	}

public:
	static constexpr int32 NumThreadsPerGroup = 32;
};
IMPLEMENT_GLOBAL_SHADER(FPCGRayTraceCS, "/PCGComputeShaders/PCGRayTrace.usf", "PCGRayTraceMainCS", SF_Compute);

void PCGRayTrace::RenderPCGRayTraceInline(FRDGBuilder& GraphBuilder, const FPCGRayTraceParams& InParams)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PCGRayTrace::RenderPCGRayTraceInline);
	check(IsInRenderingThread());

	if (!IsRayTracingEnabled())
	{
		UE_LOGF(LogPCGCompute, Error, "Failed to submit inline raytrace shader. Ray tracing is not enabled.");
		return;
	}

	if (!GRHISupportsInlineRayTracing)
	{
		UE_LOGF(LogPCGCompute, Error, "Failed to submit inline raytrace shader. Inline ray tracing is not supported.");
		return;
	}

	if (!IsBindlessEnabledForRayTracing(FShaderPlatformConfig::GetBindlessConfiguration(GMaxRHIShaderPlatform)))
	{
		UE_LOGF(LogPCGCompute, Error, "Failed to submit inline raytrace shader. Bindless rendering is not enabled for platform '%ls'. Check your project settings.", *LexToString(GMaxRHIShaderPlatform));
		return;
	}

	if (!InParams.Scene)
	{
		UE_LOGF(LogPCGCompute, Error, "Failed to submit inline raytrace shader. Invalid scene.");
		return;
	}

	if (!InParams.View)
	{
		UE_LOGF(LogPCGCompute, Error, "Failed to submit inline raytrace shader. Invalid view.");
		return;
	}

	FFXRayTracingSceneParameters RayTracingSceneParameters;
	if (!UE::FXRenderingUtils::RayTracing::SetupSceneParameters(GraphBuilder, *InParams.Scene, *InParams.View, RayTracingSceneParameters))
	{
		UE_LOGF(LogPCGCompute, Error, "Failed to submit inline raytrace shader. Ray tracing scene is not available.");
		return;
	}

	if (!RayTracingSceneParameters.RayTracingSceneMetadata)
	{
		UE_LOGF(LogPCGCompute, Error, "Failed to submit inline raytrace shader. Inline ray tracing binding data buffer is not available.");
		return;
	}

	if (InParams.NumRays <= 0)
	{
		return;
	}

	const FScene* RenderScene = InParams.Scene->GetRenderScene();

	FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
	TShaderMapRef<FPCGRayTraceCS> ComputeShader(ShaderMap);

	// Populate UV collection members and indirection data.
	TArray<FRHIResourceCollectionMember, SceneRenderingAllocator> PrimitiveUVCollectionMembers;
	FRDGUploadData<FUintPoint> PrimitiveIndirections(GraphBuilder, 1);
	PrimitiveIndirections[0] = { ~0u, 0u };

	if (InParams.bNeedsUVData && InParams.TexCoordsChannelIndex >= 0)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PCGRayTrace::BuildPrimitiveUVData);

		const FPCGRayTracingUVCacheExtension* UVCache = RenderScene->GetExtensionPtr<FPCGRayTracingUVCacheExtension>();

		if (UVCache && UVCache->Cache.Num() > 0)
		{
			// Build from the persistent cache — no per-primitive proxy calls needed.
			FScenePrimitiveDataRenderer& PrimitiveData = RenderScene->PrimitiveData;
			const auto CacheView = UVCache->Cache.GetReadView();

			PrimitiveIndirections = FRDGUploadData<FUintPoint>(GraphBuilder, PrimitiveData.Num());
			FMemory::Memset(PrimitiveIndirections.GetData(), 0xFF, PrimitiveIndirections.GetTotalSize());

			for (SceneData::FPrimitiveId ScenePrimitiveId : PrimitiveData.GetIdView(PrimitiveData.MakeFilter().All(UVCache->Cache)))
			{
				const FPCGRayTracingUVCacheExtension::FCachedEntry& Entry = CacheView[ScenePrimitiveId];
				PrimitiveIndirections[ScenePrimitiveId.Index] = { static_cast<uint32>(PrimitiveUVCollectionMembers.Num()), Entry.NumCoordinates };
				PrimitiveUVCollectionMembers.Add(FRHIResourceCollectionMember(Entry.BufferSRV));
			}
		}
		else
		{
			// Fallback: cache not available — build UV data on demand by scanning all primitives.
			// Note: this can be extremely expensive.
			TArray<TPair<FRaytracingVFUVData, uint32>, SceneRenderingAllocator> UVBuffers;
			uint32 MaxPrimitiveId = 0;

			for (const FPrimitiveSceneInfo* Primitive : RenderScene->PrimitiveData.SceneInfos.GetReadView())
			{
				if (!Primitive || !Primitive->Proxy || !Primitive->Proxy->HasRayTracingRepresentation())
				{
					continue;
				}

				const uint32 PrimitiveId = Primitive->GetSceneDataId().Index;
				MaxPrimitiveId = FMath::Max(MaxPrimitiveId, PrimitiveId);

				const FRaytracingVFAttributeData VFAttributeData = Primitive->Proxy->GetRaytracingVFAttributeData(InParams.View);

				if (VFAttributeData.Sections.IsEmpty() || !VFAttributeData.Sections[0].UV.BufferSRV)
				{
					continue;
				}

				UVBuffers.Emplace(VFAttributeData.Sections[0].UV, PrimitiveId);
			}

			PrimitiveIndirections = FRDGUploadData<FUintPoint>(GraphBuilder, MaxPrimitiveId + 1);
			FMemory::Memset(PrimitiveIndirections.GetData(), 0xFF, PrimitiveIndirections.GetTotalSize());

			for (auto&& [UVBuffer, Key] : UVBuffers)
			{
				PrimitiveIndirections[Key] = { static_cast<uint32>(PrimitiveUVCollectionMembers.Num()), UVBuffer.NumCoordinates };
				PrimitiveUVCollectionMembers.Add(FRHIResourceCollectionMember(UVBuffer.BufferSRV));
			}
		}
	}

	FRHIResourceCollectionRef PrimitiveUVCollection = GraphBuilder.RHICmdList.CreateResourceCollection(PrimitiveUVCollectionMembers);
	FRDGBufferRef PrimitiveIndirectionsRDG = CreateUploadBuffer(
		GraphBuilder,
		TEXT("PCG::UVIndirectionBuffer"),
		/*BytesPerElement=*/sizeof(FUintPoint),
		/*NumElements=*/FMath::RoundUpToPowerOfTwo(PrimitiveIndirections.Num()),
		PrimitiveIndirections);

	FSceneUniformBuffer SceneUniformBuffer;
	TRDGUniformBufferRef<FSceneUniformParameters> SceneUniformBufferRDG = UE::FXRenderingUtils::GetSceneUniformBuffer(GraphBuilder, SceneUniformBuffer);

	FPCGRayTraceCS::FParameters* ShaderParameters = GraphBuilder.AllocParameters<FPCGRayTraceCS::FParameters>();
	ShaderParameters->InOutPackedData = InParams.PackedDataUAV;
	ShaderParameters->InTLAS = RayTracingSceneParameters.TLAS;
	ShaderParameters->InPrimitiveUVCollection = PrimitiveUVCollection;
	ShaderParameters->InPrimitiveUVOffsets = GraphBuilder.CreateSRV(PrimitiveIndirectionsRDG, PF_R32_UINT);
	ShaderParameters->InRayTracingSceneMetadata = RayTracingSceneParameters.RayTracingSceneMetadata;
	ShaderParameters->InPreViewTranslation = FVector3f(InParams.View->ViewMatrices.GetPreViewTranslation());
	ShaderParameters->InNumRays = InParams.NumRays;
	ShaderParameters->InTexCoordsChannelIndex = InParams.TexCoordsChannelIndex;
	ShaderParameters->NaniteRayTracing = RayTracingSceneParameters.NaniteRayTracing;
	ShaderParameters->Scene = SceneUniformBufferRDG;
	ShaderParameters->View = InParams.View->ViewUniformBuffer;
	ShaderParameters->GPUSceneParameters = RenderScene->GPUScene.GetShaderParameters(GraphBuilder);

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("PCGRayTrace"),
		ShaderParameters,
		ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
		[NumRays=InParams.NumRays, ShaderParameters, ComputeShader](FRDGAsyncTask, FRHICommandList& RHICmdList)
		{
			FComputeShaderUtils::Dispatch(
				RHICmdList,
				ComputeShader,
				*ShaderParameters,
				FComputeShaderUtils::GetGroupCountWrapped(NumRays, FPCGRayTraceCS::NumThreadsPerGroup));
		});
}
#endif // RHI_RAYTRACING
