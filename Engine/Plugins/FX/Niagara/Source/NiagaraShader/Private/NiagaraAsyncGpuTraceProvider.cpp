// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraAsyncGpuTraceProvider.h"

#include "Containers/StridedView.h"
#include "GlobalShader.h"
#include "NiagaraAsyncGpuTraceProviderGsdf.h"
#include "NiagaraAsyncGpuTraceProviderHwrt.h"
#include "NiagaraSettings.h"

#include "PrimitiveSceneInfo.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"
#include "SceneInterface.h"
#include "ProfilingDebugging/RealtimeGPUProfiler.h"

////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////

class FNiagaraClearAsyncGpuTraceCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FNiagaraClearAsyncGpuTraceCS);
	SHADER_USE_PARAMETER_STRUCT(FNiagaraClearAsyncGpuTraceCS, FGlobalShader);

	static constexpr uint32 kThreadGroupSizeX = 32;

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_X"), kThreadGroupSizeX);
	}

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, NIAGARASHADER_API)
		SHADER_PARAMETER_UAV(StructuredBuffer<FNiagaraAsyncGpuTraceResult>, Results)
		SHADER_PARAMETER(uint32, TraceCount)
		SHADER_PARAMETER(uint32, ResultsOffset)
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FNiagaraClearAsyncGpuTraceCS, "/Plugin/FX/Niagara/Private/NiagaraAsyncGpuTraceUtils.usf", "NiagaraClearAsyncGpuTraceCS", SF_Compute);

////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////

class FNiagaraUpdateCollisionGroupMapCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FNiagaraUpdateCollisionGroupMapCS);
	SHADER_USE_PARAMETER_STRUCT(FNiagaraUpdateCollisionGroupMapCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, RWHashTable)
		SHADER_PARAMETER(uint32, HashTableSize)
		SHADER_PARAMETER_UAV(Buffer<UINT>, RWHashToCollisionGroups)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<UINT>, NewPrimIdCollisionGroupPairs)
		SHADER_PARAMETER(uint32, NumNewPrims)
	END_SHADER_PARAMETER_STRUCT()

public:
	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREAD_COUNT"), THREAD_COUNT);
	}

	static constexpr uint32 THREAD_COUNT = 64;
};

IMPLEMENT_GLOBAL_SHADER(FNiagaraUpdateCollisionGroupMapCS, "/Plugin/FX/Niagara/Private/NiagaraRayTraceCollisionGroupShaders.usf", "UpdatePrimIdToCollisionGroupMap", SF_Compute);

////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////

FNiagaraAsyncGpuTraceProvider::EProviderType FNiagaraAsyncGpuTraceProvider::ResolveSupportedType(EProviderType InType, const FProviderPriorityArray& Priorities)
{
	switch (InType)
	{
#if RHI_RAYTRACING
		case ENDICollisionQuery_AsyncGpuTraceProvider::HWRT:
			return FNiagaraAsyncGpuTraceProviderHwrt::IsSupported() ? InType : ENDICollisionQuery_AsyncGpuTraceProvider::None;
#endif

		case ENDICollisionQuery_AsyncGpuTraceProvider::GSDF:
			return FNiagaraAsyncGpuTraceProviderGsdf::IsSupported() ? InType : ENDICollisionQuery_AsyncGpuTraceProvider::None;

		case ENDICollisionQuery_AsyncGpuTraceProvider::Default:
		{
			ENDICollisionQuery_AsyncGpuTraceProvider::Type CurrentType = ENDICollisionQuery_AsyncGpuTraceProvider::None;

			for (auto ProviderType : Priorities)
			{
				if (ENDICollisionQuery_AsyncGpuTraceProvider::Default == ProviderType)
				{
					continue;
				}

				EProviderType ResolvedType = ResolveSupportedType(ProviderType, Priorities);
				if (ResolvedType != ENDICollisionQuery_AsyncGpuTraceProvider::None)
				{
					if (CurrentType == ENDICollisionQuery_AsyncGpuTraceProvider::None)
					{
						CurrentType = ResolvedType;
					}
					else if (CurrentType != ResolvedType)
					{
						// we've got multiple valid types so just return 'Default'
						return ENDICollisionQuery_AsyncGpuTraceProvider::Default;
					}
				}
			}

			return CurrentType;
		}
	}

	return ENDICollisionQuery_AsyncGpuTraceProvider::None;
}

template<typename T>
bool CheckProviderIsRequestedAndSupported(FNiagaraAsyncGpuTraceProvider::EProviderType InType, const FNiagaraAsyncGpuTraceProvider::FProviderPriorityArray& Priorities)
{
	if ((InType == T::Type) ||
		(InType == ENDICollisionQuery_AsyncGpuTraceProvider::Default && Priorities.Contains(T::Type)))
	{
		return T::IsSupported();
	}

	return false;
}

bool FNiagaraAsyncGpuTraceProvider::RequiresGlobalDistanceField(EProviderType InType, const FProviderPriorityArray& Priorities)
{
	return CheckProviderIsRequestedAndSupported<FNiagaraAsyncGpuTraceProviderGsdf>(InType, Priorities);
}

bool FNiagaraAsyncGpuTraceProvider::RequiresRayTracingScene(EProviderType InType, const FProviderPriorityArray& Priorities)
{
#if RHI_RAYTRACING
	return CheckProviderIsRequestedAndSupported<FNiagaraAsyncGpuTraceProviderHwrt>(InType, Priorities);
#else
	return false;
#endif
}

TArray<TUniquePtr<FNiagaraAsyncGpuTraceProvider>> FNiagaraAsyncGpuTraceProvider::CreateSupportedProviders(EShaderPlatform ShaderPlatform, FNiagaraGpuComputeDispatchInterface* Dispatcher, const FProviderPriorityArray& Priorities)
{
	TArray<TUniquePtr<FNiagaraAsyncGpuTraceProvider>> Providers;

	for (auto ProviderType : Priorities)
	{
		switch (ProviderType)
		{
#if RHI_RAYTRACING
		case ENDICollisionQuery_AsyncGpuTraceProvider::HWRT:
				if (FNiagaraAsyncGpuTraceProviderHwrt::IsSupported())
				{
					Providers.Emplace(MakeUnique<FNiagaraAsyncGpuTraceProviderHwrt>(ShaderPlatform, Dispatcher));
				}
				break;
#endif

			case ENDICollisionQuery_AsyncGpuTraceProvider::GSDF:
				if (FNiagaraAsyncGpuTraceProviderGsdf::IsSupported())
				{
					Providers.Emplace(MakeUnique<FNiagaraAsyncGpuTraceProviderGsdf>(ShaderPlatform, Dispatcher));
				}
				break;
		}
	}

	return Providers;
}

void FNiagaraAsyncGpuTraceProvider::ClearResults(FRDGBuilder& GraphBuilder, EShaderPlatform ShaderPlatform, const FDispatchRequest& Request)
{
	if (Request.MaxTraceCount == 0)
	{
		return;
	}

	TShaderMapRef<FNiagaraClearAsyncGpuTraceCS> TraceShader(GetGlobalShaderMap(ShaderPlatform));

	FNiagaraClearAsyncGpuTraceCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FNiagaraClearAsyncGpuTraceCS::FParameters>();
	PassParameters->Results = Request.ResultsBuffer->UAV;
	PassParameters->ResultsOffset = Request.ResultsOffset;
	PassParameters->TraceCount = Request.MaxTraceCount;

	const FIntVector ThreadGroupCount = FComputeShaderUtils::GetGroupCount(Request.MaxTraceCount, FNiagaraClearAsyncGpuTraceCS::kThreadGroupSizeX);
	FComputeShaderUtils::AddPass(
		GraphBuilder,
		RDG_EVENT_NAME("NiagaraClearAsyncGpuTraceResults"),
		ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
		TraceShader,
		PassParameters,
		ThreadGroupCount);
}

void FNiagaraAsyncGpuTraceProvider::BuildCollisionGroupHashMap(FRDGBuilder& GraphBuilder, EShaderPlatform ShaderPlatform, FSceneInterface* Scene, const TMap<FPrimitiveComponentId, uint32>& CollisionGroupMap, FCollisionGroupHashMap& Result)
{
	const int32 CollisionMapEntryCount = CollisionGroupMap.Num();

	if (!CollisionMapEntryCount)
	{
		Result.HashTableSize = 0;
		Result.PrimIdHashTable.Release();
		Result.HashToCollisionGroups.Release();
		return;
	}

	RDG_EVENT_SCOPE(GraphBuilder, "NiagaraUpdateCollisionGroupsMap");

	const uint32 MinBufferInstances = FNiagaraUpdateCollisionGroupMapCS::THREAD_COUNT;
	const uint32 NeededInstances = FMath::Max(static_cast<uint32>(CollisionMapEntryCount), MinBufferInstances);
	const uint32 AllocInstances = Align(NeededInstances, FNiagaraUpdateCollisionGroupMapCS::THREAD_COUNT);

	TArrayView<FUintVector2> PairsData = GraphBuilder.AllocPODArrayView<FUintVector2>(AllocInstances);
	uint32 WriteIndex = 0;
	for (const TPair<FPrimitiveComponentId, uint32>& Entry : CollisionGroupMap)
	{
		const FPrimitiveSceneInfo* const PrimitiveSceneInfo = Scene->GetPrimitiveSceneInfo(Entry.Key);
		const uint32 ScenePrimitiveId = PrimitiveSceneInfo ? static_cast<uint32>(PrimitiveSceneInfo->GetSceneDataId().Index) : static_cast<uint32>(INDEX_NONE);
		PairsData[WriteIndex] = FUintVector2(ScenePrimitiveId, Entry.Value);
		++WriteIndex;
	}

	for (; WriteIndex < AllocInstances; ++WriteIndex)
	{
		PairsData[WriteIndex] = FUintVector2(0u, 0u);
	}

	FRDGBufferRef NewPairsBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateBufferDesc(sizeof(uint32) * 2, AllocInstances),
		TEXT("NewPrimIdCollisionGroupPairs"));
	GraphBuilder.QueueBufferUpload(NewPairsBuffer, PairsData.GetData(), AllocInstances * sizeof(FUintVector2), ERDGInitialDataFlags::NoCopy);

	if (Result.HashTableSize < AllocInstances)
	{
		Result.HashTableSize = AllocInstances;

		Result.PrimIdHashTable.Release();
		Result.PrimIdHashTable.Initialize(GraphBuilder.RHICmdList, TEXT("NiagaraPrimIdHashTable"), sizeof(uint32), AllocInstances, BUF_Static);

		Result.HashToCollisionGroups.Release();
		Result.HashToCollisionGroups.Initialize(GraphBuilder.RHICmdList, TEXT("NiagaraPrimIdHashToCollisionGroups"), sizeof(uint32), AllocInstances, EPixelFormat::PF_R32_UINT, BUF_Static);
	}

	FRHIUnorderedAccessView* PrimIdHashTableUAV = Result.PrimIdHashTable.UAV.GetReference();
	FRHIUnorderedAccessView* HashToCollisionGroupsUAV = Result.HashToCollisionGroups.UAV.GetReference();

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("NiagaraClearCollisionGroupHashMap"),
		ERDGPassFlags::None,
		[PrimIdHashTableUAV, HashToCollisionGroupsUAV](FRDGAsyncTask, FRHICommandList& RHICmdList)
	{
		const FRHITransitionInfo PreClearTransitions[] =
		{
			FRHITransitionInfo(PrimIdHashTableUAV, ERHIAccess::Unknown, ERHIAccess::UAVCompute),
			FRHITransitionInfo(HashToCollisionGroupsUAV, ERHIAccess::Unknown, ERHIAccess::UAVCompute),
		};
		RHICmdList.Transition(PreClearTransitions);

		RHICmdList.ClearUAVUint(PrimIdHashTableUAV, FUintVector4(0u, 0u, 0u, 0u));
		RHICmdList.ClearUAVUint(HashToCollisionGroupsUAV, FUintVector4(static_cast<uint32>(INDEX_NONE)));

		const FRHITransitionInfo PostClearTransitions[] =
		{
			FRHITransitionInfo(PrimIdHashTableUAV, ERHIAccess::UAVCompute, ERHIAccess::UAVCompute),
			FRHITransitionInfo(HashToCollisionGroupsUAV, ERHIAccess::UAVCompute, ERHIAccess::UAVCompute),
		};
		RHICmdList.Transition(PostClearTransitions);
	});

	// To simplify the shader code, the size of the table must be a multiple of the thread count.
	check(Result.HashTableSize % FNiagaraUpdateCollisionGroupMapCS::THREAD_COUNT == 0);

	TShaderMapRef<FNiagaraUpdateCollisionGroupMapCS> ComputeShader(GetGlobalShaderMap(ShaderPlatform));
	FNiagaraUpdateCollisionGroupMapCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FNiagaraUpdateCollisionGroupMapCS::FParameters>();
	PassParameters->RWHashTable = PrimIdHashTableUAV;
	PassParameters->HashTableSize = Result.HashTableSize;
	PassParameters->RWHashToCollisionGroups = HashToCollisionGroupsUAV;
	PassParameters->NewPrimIdCollisionGroupPairs = GraphBuilder.CreateSRV(NewPairsBuffer, PF_R32G32_UINT);
	PassParameters->NumNewPrims = static_cast<uint32>(CollisionMapEntryCount);

	const FIntVector GroupCount(FMath::DivideAndRoundUp(CollisionMapEntryCount, static_cast<int32>(FNiagaraUpdateCollisionGroupMapCS::THREAD_COUNT)), 1, 1);
	FComputeShaderUtils::AddPass(
		GraphBuilder,
		RDG_EVENT_NAME("NiagaraUpdateCollisionGroupHashMap"),
		ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
		ComputeShader,
		PassParameters,
		GroupCount);

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("NiagaraTransitionCollisionGroupHashMap"),
		ERDGPassFlags::None,
		[PrimIdHashTableUAV, HashToCollisionGroupsUAV](FRDGAsyncTask, FRHICommandList& RHICmdList)
	{
		const FRHITransitionInfo PostUpdateTransitions[] =
		{
			FRHITransitionInfo(PrimIdHashTableUAV, ERHIAccess::UAVCompute, ERHIAccess::SRVCompute),
			FRHITransitionInfo(HashToCollisionGroupsUAV, ERHIAccess::UAVCompute, ERHIAccess::SRVCompute),
		};
		RHICmdList.Transition(PostUpdateTransitions);
	});
}

void FNiagaraAsyncGpuTraceProvider::PostRenderOpaque(FRDGBuilder& GraphBuilder, TConstStridedView<FSceneView> Views, TRDGUniformBufferRef<FSceneUniformParameters> SceneUniformBuffer, FCollisionGroupHashMap* CollisionGroupHash)
{
}
