// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraAsyncGpuTraceProviderHwrt.h"
#include "RenderUtils.h"
#include "NiagaraGpuComputeDispatchInterface.h"

#include "SceneView.h"

#if RHI_RAYTRACING

#include "Containers/StridedView.h"
#include "FXRenderingUtils.h"
#include "GlobalShader.h"
#include "GlobalRenderResources.h"
#include "MeshPassProcessor.h"
#include "RayTracingMeshDrawCommands.h"
#include "NiagaraSettings.h"
#include "PipelineStateCache.h"
#include "ProfilingDebugging/RealtimeGPUProfiler.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterMacros.h"
#include "ShaderParameterStruct.h"
#include "SystemTextures.h"
#include "Templates/Function.h"
#include "RayTracingPayloadType.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "ShaderCompilerCore.h"

static int GNiagaraAsyncGpuTraceHwrtEnabled = 1;
static FAutoConsoleVariableRef CVarNiagaraAsyncGpuTraceHwrtEnabled(
	TEXT("fx.Niagara.AsyncGpuTrace.HWRayTraceEnabled"),
	GNiagaraAsyncGpuTraceHwrtEnabled,
	TEXT("If disabled AsyncGpuTrace will not be supported against the HW ray tracing scene."),
	ECVF_Default
);

static int GNiagaraAsyncGpuTraceHwrtInline = 1;
static FAutoConsoleVariableRef CVarNiagaraAsyncGpuTraceHwrtInline(
	TEXT("fx.Niagara.AsyncGpuTrace.HWRayTrace.Inline"),
	GNiagaraAsyncGpuTraceHwrtInline,
	TEXT("If disabled AsyncGpuTrace will not be supported against the HW ray tracing scene."),
	ECVF_Default);

bool SupportsNiagaraAsyncGpuTraceHwrtInline()
{
	return GRHISupportsInlineRayTracing && GNiagaraAsyncGpuTraceHwrtInline;
}

bool PlatformRequiresInlineSBTForAsyncGpuTraceHwrtInline(EShaderPlatform Platform)
{
	// PC can only fetch normals if InlineRayTracingBindingDataBuffer is valid. Otherwise we will fetch garbage
	// Other platforms can query the normal by pulling verts directly from the RT BVH
	return IsPCPlatform(Platform);
}

/// TODO
///  -get geometry masking working when an environmental mask is implemented

// c++ mirror of the struct defined in RayTracingCommon.ush
struct FVFXTracePayload
{
	float HitT;
	uint32 GPUSceneInstanceId;
	float Barycentrics[2];
	float WorldPosition[3];
	float WorldNormal[3];
};

IMPLEMENT_RT_PAYLOAD_TYPE(ERayTracingPayloadType::VFX, sizeof(FVFXTracePayload));

class FNiagaraCollisionRayTrace : public FGlobalShader
{
public:
	FNiagaraCollisionRayTrace() = default;
	FNiagaraCollisionRayTrace(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: FGlobalShader(Initializer)
	{}\

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters, Scene)

		SHADER_PARAMETER_SRV(StructuredBuffer<uint>, HashTable)
		SHADER_PARAMETER_SRV(Buffer<UINT>, HashToCollisionGroups)
		SHADER_PARAMETER(uint32, HashTableSize)

		SHADER_PARAMETER_RDG_BUFFER_SRV(RaytracingAccelerationStructure, TLAS)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer, RayTracingSceneMetadata)

		SHADER_PARAMETER_SRV(Buffer<FNiagaraAsyncGpuTrace>, Rays)
		SHADER_PARAMETER(uint32, RaysOffset)
		SHADER_PARAMETER_UAV(Buffer<FNiagaraAsyncGpuTraceResult>, CollisionOutput)
		SHADER_PARAMETER(uint32, CollisionOutputOffset)
		SHADER_PARAMETER_SRV(Buffer<UINT>, RayTraceCounts)
		SHADER_PARAMETER(uint32, RayTraceCountsOffset)
		SHADER_PARAMETER(uint32, MaxRetraces)
		END_SHADER_PARAMETER_STRUCT()
};

class FNiagaraCollisionRayTraceRG : public FNiagaraCollisionRayTrace
{
	DECLARE_GLOBAL_SHADER(FNiagaraCollisionRayTraceRG)
	SHADER_USE_ROOT_PARAMETER_STRUCT(FNiagaraCollisionRayTraceRG, FNiagaraCollisionRayTrace)

		class FFakeIndirectDispatch : SHADER_PERMUTATION_BOOL("NIAGARA_RAYTRACE_FAKE_INDIRECT");
	class FSupportsCollisionGroups : SHADER_PERMUTATION_BOOL("NIAGARA_SUPPORTS_COLLISION_GROUPS");
	using FPermutationDomain = TShaderPermutationDomain<FFakeIndirectDispatch, FSupportsCollisionGroups>;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters);
	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment);
	static ERayTracingPayloadType GetRayTracingPayloadType(const int32 PermutationId)
	{
		return ERayTracingPayloadType::VFX;
	}

	static TShaderRef< FNiagaraCollisionRayTraceRG> GetShader(FGlobalShaderMap* ShaderMap, bool SupportsCollisionGroups);
	static FRHIRayTracingShader* GetRayTracingShader(FGlobalShaderMap* ShaderMap, bool SupportCollisionGroups);
	static bool SupportsIndirectDispatch();
};

class FNiagaraCollisionRayTraceCS : public FNiagaraCollisionRayTrace
{
	DECLARE_GLOBAL_SHADER(FNiagaraCollisionRayTraceCS)
	SHADER_USE_PARAMETER_STRUCT(FNiagaraCollisionRayTraceCS, FNiagaraCollisionRayTrace);

	class FSupportsCollisionGroups : SHADER_PERMUTATION_BOOL("NIAGARA_SUPPORTS_COLLISION_GROUPS");
	using FPermutationDomain = TShaderPermutationDomain<FSupportsCollisionGroups>;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters);
	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment);

	static const uint32 DispatchSize = 32;
};

class FNiagaraCollisionRayTraceCH : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FNiagaraCollisionRayTraceCH);

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters);
	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment);
	static ERayTracingPayloadType GetRayTracingPayloadType(const int32 PermutationId)
	{
		return ERayTracingPayloadType::VFX;
	}

	FNiagaraCollisionRayTraceCH() = default;
	FNiagaraCollisionRayTraceCH(const ShaderMetaType::CompiledShaderInitializerType& Initializer);
};

class FNiagaraCollisionRayTraceMiss : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FNiagaraCollisionRayTraceMiss);

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters);
	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment);
	static ERayTracingPayloadType GetRayTracingPayloadType(const int32 PermutationId)
	{
		return ERayTracingPayloadType::VFX;
	}

	FNiagaraCollisionRayTraceMiss() = default;
	FNiagaraCollisionRayTraceMiss(const ShaderMetaType::CompiledShaderInitializerType& Initializer);
};

bool FNiagaraCollisionRayTraceRG::ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
{
	return ShouldCompileRayTracingShadersForProject(Parameters.Platform);
}

void FNiagaraCollisionRayTraceRG::ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
{
	FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	OutEnvironment.SetDefine(TEXT("NIAGARA_SUPPORTS_RAY_TRACING"), 1);
	OutEnvironment.SetDefine(TEXT("VF_SUPPORTS_PRIMITIVE_SCENE_DATA"), 1);
}

bool FNiagaraCollisionRayTraceCS::ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
{
	return IsRayTracingEnabledForProject(Parameters.Platform) && RHISupportsRayTracing(Parameters.Platform) && RHISupportsInlineRayTracing(Parameters.Platform);
}

void FNiagaraCollisionRayTraceCS::ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
{
	FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	OutEnvironment.CompilerFlags.Add(CFLAG_InlineRayTracing);
	OutEnvironment.CompilerFlags.Add(CFLAG_Wave32);

	OutEnvironment.SetDefine(TEXT("RAY_TRACING_THREAD_GROUP_SIZE_X"), FNiagaraCollisionRayTraceCS::DispatchSize);
	OutEnvironment.SetDefine(TEXT("NIAGARA_SUPPORTS_RAY_TRACING"), 1);
	OutEnvironment.SetDefine(TEXT("VF_SUPPORTS_PRIMITIVE_SCENE_DATA"), 1);
	OutEnvironment.SetDefine(TEXT("NIAGARA_RAYTRACE_FAKE_INDIRECT"), 0);
}

TShaderRef<FNiagaraCollisionRayTraceRG> FNiagaraCollisionRayTraceRG::GetShader(FGlobalShaderMap* ShaderMap, bool SupportsCollisionGroups)
{
	FPermutationDomain PermutationVector;
	PermutationVector.Set<FFakeIndirectDispatch>(!SupportsIndirectDispatch());
	PermutationVector.Set<FSupportsCollisionGroups>(SupportsCollisionGroups);

	return ShaderMap->GetShader<FNiagaraCollisionRayTraceRG>(PermutationVector);
}

FRHIRayTracingShader* FNiagaraCollisionRayTraceRG::GetRayTracingShader(FGlobalShaderMap* ShaderMap, bool SupportCollisionGroups)
{
	return GetShader(ShaderMap, SupportCollisionGroups).GetRayTracingShader();
}

bool FNiagaraCollisionRayTraceRG::SupportsIndirectDispatch()
{
	return GRHISupportsRayTracingDispatchIndirect;
}

bool FNiagaraCollisionRayTraceCH::ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
{
	return ShouldCompileRayTracingShadersForProject(Parameters.Platform);
}

void FNiagaraCollisionRayTraceCH::ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
{
	FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	OutEnvironment.SetDefine(TEXT("NIAGARA_SUPPORTS_RAY_TRACING"), 1);
}

FNiagaraCollisionRayTraceCH::FNiagaraCollisionRayTraceCH(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
	: FGlobalShader(Initializer)
{}

bool FNiagaraCollisionRayTraceMiss::ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
{
	return ShouldCompileRayTracingShadersForProject(Parameters.Platform);
}

void FNiagaraCollisionRayTraceMiss::ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
{
	FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	OutEnvironment.SetDefine(TEXT("NIAGARA_SUPPORTS_RAY_TRACING"), 1);
}

FNiagaraCollisionRayTraceMiss::FNiagaraCollisionRayTraceMiss(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
	: FGlobalShader(Initializer)
{}

IMPLEMENT_GLOBAL_SHADER(FNiagaraCollisionRayTraceCS, "/Plugin/FX/Niagara/Private/NiagaraRayTracingShaders.usf", "NiagaraCollisionRayTraceCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FNiagaraCollisionRayTraceRG, "/Plugin/FX/Niagara/Private/NiagaraRayTracingShaders.usf", "NiagaraCollisionRayTraceRG", SF_RayGen);
IMPLEMENT_GLOBAL_SHADER(FNiagaraCollisionRayTraceCH, "/Plugin/FX/Niagara/Private/NiagaraRayTracingShaders.usf", "NiagaraCollisionRayTraceCH", SF_RayHitGroup);
IMPLEMENT_GLOBAL_SHADER(FNiagaraCollisionRayTraceMiss, "/Plugin/FX/Niagara/Private/NiagaraRayTracingShaders.usf", "NiagaraCollisionRayTraceMiss", SF_RayMiss);

////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////

static FRayTracingPipelineState* CreateNiagaraRayTracingPipelineState(
	EShaderPlatform Platform,
	FRHICommandList& RHICmdList,
	FRHIRayTracingShader* RayGenShader,
	FRHIRayTracingShader* ClosestHitShader,
	FRHIRayTracingShader* MissShader,
	uint32& OutMaxLocalBindingDataSize)
{
	FRayTracingPipelineStateInitializer Initializer;
	Initializer.MaxPayloadSizeInBytes = sizeof(FVFXTracePayload);
	Initializer.bAllowOpacityMicromaps = AreOpacityMicromapsEnabled();

	FRHIRayTracingShader* RayGenShaderTable[] = { RayGenShader };
	Initializer.SetRayGenShaderTable(RayGenShaderTable);

	FRHIRayTracingShader* HitGroupTable[] = { ClosestHitShader };
	Initializer.SetHitGroupTable(HitGroupTable);

	FRHIRayTracingShader* MissTable[] = { MissShader };
	Initializer.SetMissShaderTable(MissTable);

	OutMaxLocalBindingDataSize = Initializer.GetMaxLocalBindingDataSize();

	return PipelineStateCache::GetAndOrCreateRayTracingPipelineState(RHICmdList, Initializer);
}

static void BindNiagaraRayTracingMeshCommands(
	FRDGBuilder& GraphBuilder,
	FRHIShaderBindingTable* SBT,
	FRHIUniformBuffer* ViewUniformBuffer,
	TConstArrayView<FRayTracingShaderBindingData> DirtyShaderBindings,
	const FRayTracingMeshCommandStorage& MeshCommands,
	FRayTracingPipelineState* Pipeline,
	TFunctionRef<uint32(const FRayTracingMeshCommand&)> PackUserData)
{
	const int32 NumTotalBindings = DirtyShaderBindings.Num();
	const uint32 NumUniformBuffers = 1;

	TArrayView<FRayTracingLocalShaderBindings> Bindings = GraphBuilder.AllocPODArrayView<FRayTracingLocalShaderBindings>(NumTotalBindings);
	FRHIUniformBuffer** UniformBufferArray = GraphBuilder.AllocPODArray<FRHIUniformBuffer*>(NumUniformBuffers);
	UniformBufferArray[0] = ViewUniformBuffer;

	uint32 BindingIndex = 0;
	for (const FRayTracingShaderBindingData DirtyShaderBinding : DirtyShaderBindings)
	{
		const FRayTracingMeshCommand& MeshCommand = DirtyShaderBinding.GetRayTracingMeshCommand(MeshCommands);

		FRayTracingLocalShaderBindings Binding = {};
		Binding.RecordIndex = DirtyShaderBinding.SBTRecordIndex;
		Binding.Geometry = DirtyShaderBinding.RayTracingGeometry;
		Binding.SegmentIndex = MeshCommand.GeometrySegmentIndex;
		Binding.UserData = PackUserData(MeshCommand);
		Binding.UniformBuffers = UniformBufferArray;
		Binding.NumUniformBuffers = NumUniformBuffers;

		Bindings[BindingIndex] = Binding;
		++BindingIndex;
	}

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("NiagaraBindRayTracingMeshCommands"),
		ERDGPassFlags::None,
		[SBT, Pipeline, Bindings](FRDGAsyncTask, FRHICommandList& RHICmdList)
	{
		const bool bCopyDataToInlineStorage = true;
		RHICmdList.SetRayTracingHitGroups(
			SBT,
			Pipeline,
			Bindings.Num(),
			Bindings.GetData(),
			bCopyDataToInlineStorage);
		RHICmdList.SetRayTracingMissShader(SBT, 0, Pipeline, 0 /* ShaderIndexInPipeline */, 0, nullptr, 0);
		RHICmdList.CommitShaderBindingTable(SBT);
	});
}

////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////

const FNiagaraAsyncGpuTraceProvider::EProviderType FNiagaraAsyncGpuTraceProviderHwrt::Type = ENDICollisionQuery_AsyncGpuTraceProvider::HWRT;

FNiagaraAsyncGpuTraceProviderHwrt::FNiagaraAsyncGpuTraceProviderHwrt(EShaderPlatform InShaderPlatform, FNiagaraGpuComputeDispatchInterface* Dispatcher)
	: FNiagaraAsyncGpuTraceProvider(InShaderPlatform, Dispatcher)
{
}

bool FNiagaraAsyncGpuTraceProviderHwrt::IsSupported()
{
	return GNiagaraAsyncGpuTraceHwrtEnabled && IsRayTracingEnabled();
}

bool FNiagaraAsyncGpuTraceProviderHwrt::IsAvailable() const
{
	// Never allow HWRT to run if the dispatcher is outside of the scene renderer. The TLAS is only expected to be valid for a single frame 
	// and this risks using a stale TLAS from many frames ago which can contain pointers to resources that no longer exist
	if (!GNiagaraAsyncGpuTraceHwrtEnabled ||Dispatcher->IsOutsideSceneRenderer())
	{
		return false;
	}

	if (!Dispatcher->RequiresRayTracingScene())
	{
		return false;
	}

	if (PlatformRequiresInlineSBTForAsyncGpuTraceHwrtInline(GMaxRHIShaderPlatform))
	{
		FSceneInterface* Scene = Dispatcher->GetSceneInterface();
		if (!UE::FXRenderingUtils::RayTracing::HasInlineRayTracingBindingDataBuffer(*Scene))
		{
			return false;
		}
	}

	return UE::FXRenderingUtils::RayTracing::HasRayTracingScene(*Dispatcher->GetSceneInterface());
}

void FNiagaraAsyncGpuTraceProviderHwrt::PostRenderOpaque(FRDGBuilder& GraphBuilder, TConstStridedView<FSceneView> Views, TRDGUniformBufferRef<FSceneUniformParameters> SceneUniformBuffer, FCollisionGroupHashMap* CollisionGroupHash)
{
	check(IsAvailable());
	check(Views.Num() > 0);

	const FSceneView& ReferenceView = Views[0]; // TODO: Should use appropriate view instead
	FSceneInterface* Scene = Dispatcher->GetSceneInterface();

	if (UE::FXRenderingUtils::RayTracing::HasRayTracingScene(*Scene))
	{
		ViewUniformBuffer = ReferenceView.ViewUniformBuffer;

		if (!SupportsNiagaraAsyncGpuTraceHwrtInline() && CanUseRayTracingShaders(ShaderPlatform))
		{
			FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(ShaderPlatform);
			auto RayGenShader = FNiagaraCollisionRayTraceRG::GetRayTracingShader(ShaderMap, CollisionGroupHash != nullptr);
			auto ClosestHitShader = ShaderMap->GetShader<FNiagaraCollisionRayTraceCH>().GetRayTracingShader();
			auto MissShader = ShaderMap->GetShader<FNiagaraCollisionRayTraceMiss>().GetRayTracingShader();

			uint32 MaxLocalBindingDataSize = 0;
			RayTracingPipelineState = CreateNiagaraRayTracingPipelineState(
				ShaderPlatform,
				GraphBuilder.RHICmdList,
				RayGenShader,
				ClosestHitShader,
				MissShader,
				MaxLocalBindingDataSize);

			RayTracingSBT = UE::FXRenderingUtils::RayTracing::CreateShaderBindingTable(GraphBuilder.RHICmdList, Scene, MaxLocalBindingDataSize);

			auto BakeDefault = [](const FRayTracingMeshCommand& MeshCommand) { return 0u; };

			BindNiagaraRayTracingMeshCommands(
				GraphBuilder,
				RayTracingSBT.GetReference(),
				ViewUniformBuffer.GetReference(),
				UE::FXRenderingUtils::RayTracing::GetVisibleRayTracingShaderBindings(ReferenceView),
				*UE::FXRenderingUtils::RayTracing::GetRayTracingMeshCommands(Scene),
				RayTracingPipelineState,
				BakeDefault);
		}
	}
	else
	{
		Reset();
	}
}

void FNiagaraAsyncGpuTraceProviderHwrt::IssueTraces(FRDGBuilder& GraphBuilder, const FDispatchRequest& Request, TRDGUniformBufferRef<FSceneUniformParameters> SceneUniformBuffer, FCollisionGroupHashMap* CollisionGroupHash, const FFXRayTracingSceneParameters& RayTracingScene)
{
	check(IsAvailable());

	if (Request.MaxTraceCount == 0)
	{
		return;
	}

	const bool bSupportsInline = SupportsNiagaraAsyncGpuTraceHwrtInline();
	const bool bRequiresInlineRayTracingBindingData = bSupportsInline && PlatformRequiresInlineSBTForAsyncGpuTraceHwrtInline(GMaxRHIShaderPlatform);

	if (!RayTracingScene.TLAS || (bRequiresInlineRayTracingBindingData && !RayTracingScene.RayTracingSceneMetadata))
	{
		ClearResults(GraphBuilder, ShaderPlatform, Request);
		return;
	}

	FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(ShaderPlatform);

	FNiagaraCollisionRayTrace::FParameters* PassParameters = GraphBuilder.AllocParameters<FNiagaraCollisionRayTrace::FParameters>();
	PassParameters->View = GetShaderBinding(ViewUniformBuffer);
	PassParameters->Scene = SceneUniformBuffer;

	if (CollisionGroupHash)
	{
		PassParameters->HashTable = CollisionGroupHash->PrimIdHashTable.SRV;
		PassParameters->HashTableSize = CollisionGroupHash->HashTableSize;
		PassParameters->HashToCollisionGroups = CollisionGroupHash->HashToCollisionGroups.SRV;
	}

	PassParameters->TLAS = RayTracingScene.TLAS;
	PassParameters->Rays = Request.TracesBuffer->SRV;
	PassParameters->RaysOffset = Request.TracesOffset;
	PassParameters->CollisionOutput = Request.ResultsBuffer->UAV;
	PassParameters->CollisionOutputOffset = Request.ResultsOffset;
	PassParameters->MaxRetraces = Request.MaxRetraceCount;
	PassParameters->RayTraceCountsOffset = Request.TraceCountsOffset;

	if (RayTracingScene.RayTracingSceneMetadata)
	{
		PassParameters->RayTracingSceneMetadata = RayTracingScene.RayTracingSceneMetadata;
	}
	else
	{
		PassParameters->RayTracingSceneMetadata = GraphBuilder.CreateSRV(GSystemTextures.GetDefaultStructuredBuffer<uint32>(GraphBuilder));
	}

	const bool bSupportsCollisionGroups = CollisionGroupHash != nullptr;
	if (bSupportsInline)
	{
		FNiagaraCollisionRayTraceCS::FPermutationDomain PermutationVector;
		PermutationVector.Set<FNiagaraCollisionRayTraceCS::FSupportsCollisionGroups>(bSupportsCollisionGroups);
		TShaderRef<FNiagaraCollisionRayTraceCS> Shader = ShaderMap->GetShader<FNiagaraCollisionRayTraceCS>(PermutationVector);

		PassParameters->RayTraceCounts = Request.TraceCountsBuffer->SRV;

		const FIntVector GroupCount(FMath::DivideAndRoundUp(Request.MaxTraceCount, FNiagaraCollisionRayTraceCS::DispatchSize), 1, 1);
		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("NiagaraIssueTracesHwrt"),
			ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
			Shader,
			PassParameters,
			GroupCount);
	}
	else if (CanUseRayTracingShaders(ShaderPlatform))
	{
		check(RayTracingPipelineState);

		TShaderRef<FNiagaraCollisionRayTraceRG> RGShader = FNiagaraCollisionRayTraceRG::GetShader(ShaderMap, bSupportsCollisionGroups);
		const bool bSupportsIndirect = FNiagaraCollisionRayTraceRG::SupportsIndirectDispatch();
		if (!bSupportsIndirect)
		{
			PassParameters->RayTraceCounts = Request.TraceCountsBuffer->SRV;
		}

		FRayTracingPipelineState* Pipeline = RayTracingPipelineState;
		FRHIShaderBindingTable* SBT = RayTracingSBT.GetReference();
		FRHIBuffer* TraceCountsBuffer = Request.TraceCountsBuffer->Buffer.GetReference();
		const uint32 TraceCountsByteOffset = Request.TraceCountsOffset * sizeof(uint32);
		const uint32 MaxTraceCount = Request.MaxTraceCount;

		GraphBuilder.AddPass(
			RDG_EVENT_NAME("NiagaraIssueTracesHwrt"),
			PassParameters,
			ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
			[PassParameters, RGShader, Pipeline, SBT, bSupportsIndirect, TraceCountsBuffer, TraceCountsByteOffset, MaxTraceCount](FRDGAsyncTask, FRHICommandList& RHICmdList)
		{
			FRHIBatchedShaderParameters& GlobalResources = RHICmdList.GetScratchShaderParameters();
			SetShaderParameters(GlobalResources, RGShader, *PassParameters);

			FRHIRayTracingShader* RayGenShaderRHI = RGShader.GetRayTracingShader();
			if (bSupportsIndirect)
			{
				RHICmdList.RayTraceDispatchIndirect(
					Pipeline,
					RayGenShaderRHI,
					SBT,
					GlobalResources,
					TraceCountsBuffer,
					TraceCountsByteOffset);
			}
			else
			{
				RHICmdList.RayTraceDispatch(
					Pipeline,
					RayGenShaderRHI,
					SBT,
					GlobalResources,
					MaxTraceCount,
					1);
			}
		});
	}
}

void FNiagaraAsyncGpuTraceProviderHwrt::Reset()
{
	RayTracingPipelineState = nullptr;
	RayTracingSBT.SafeRelease();
	ViewUniformBuffer = TUniformBufferRef<FViewUniformShaderParameters>();
}

#endif // RHI_RAYTRACING
