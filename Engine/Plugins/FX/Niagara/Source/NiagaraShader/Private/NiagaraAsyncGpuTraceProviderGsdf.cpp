// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraAsyncGpuTraceProviderGsdf.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "FXRenderingUtils.h"
#include "GlobalShader.h"
#include "NiagaraDistanceFieldHelper.h"
#include "NiagaraGpuComputeDispatchInterface.h"
#include "NiagaraSettings.h"
#include "ProfilingDebugging/RealtimeGPUProfiler.h"
#include "RenderGraphUtils.h"
#include "SceneInterface.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "ShaderParameterStruct.h"

static int GNiagaraAsyncGpuTraceGsdfEnabled = 1;
static FAutoConsoleVariableRef CVarNiagaraAsyncGpuTraceGsdfEnabled(
	TEXT("fx.Niagara.AsyncGpuTrace.GlobalSdfEnabled"),
	GNiagaraAsyncGpuTraceGsdfEnabled,
	TEXT("If disabled AsyncGpuTrace will not be supported against Global SDF."),
	ECVF_Default
);

class FNiagaraRayMarchGlobalSdfCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FNiagaraRayMarchGlobalSdfCS);
	SHADER_USE_PARAMETER_STRUCT(FNiagaraRayMarchGlobalSdfCS, FGlobalShader);

	static constexpr uint32 kMaxMarchCount = 16;
	static constexpr uint32 kThreadGroupSizeX = 32;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		if (!FGlobalShader::ShouldCompilePermutation(Parameters))
		{
			return false;
		}

		if (!ShouldCompileDistanceFieldShaders(Parameters.Platform))
		{
			return false;
		}

		// the GSDF sampling is only supported with SM5+
		if (!IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5))
		{
			return false;
		}

		return true;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("MAX_MARCH_COUNT"), kMaxMarchCount);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_X"), kThreadGroupSizeX);
	}

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, NIAGARASHADER_API)
		SHADER_PARAMETER_SRV(StructuredBuffer<FNiagaraAsyncGpuTrace>, Traces)
		SHADER_PARAMETER_SRV(Buffer<uint>, TraceCounts)
		SHADER_PARAMETER_UAV(StructuredBuffer<FNiagaraAsyncGpuTraceResult>, Results)

		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT_INCLUDE(FGlobalDistanceFieldParameters2, GlobalDistanceFieldParameters)
		SHADER_PARAMETER(uint32, TracesOffset)
		SHADER_PARAMETER(uint32, TraceCountsOffset)
		SHADER_PARAMETER(uint32, ResultsOffset)
		SHADER_PARAMETER(uint32, MaxTraceCount)
		SHADER_PARAMETER(float, DistanceThreshold)
		END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FNiagaraRayMarchGlobalSdfCS, "/Plugin/FX/Niagara/Private/NiagaraRayMarchingShaders.usf", "NiagaraRayMarchGlobalSdfCS", SF_Compute);

////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////

const FNiagaraAsyncGpuTraceProvider::EProviderType FNiagaraAsyncGpuTraceProviderGsdf::Type = ENDICollisionQuery_AsyncGpuTraceProvider::GSDF;

FNiagaraAsyncGpuTraceProviderGsdf::FNiagaraAsyncGpuTraceProviderGsdf(EShaderPlatform InShaderPlatform, FNiagaraGpuComputeDispatchInterface* Dispatcher)
	: FNiagaraAsyncGpuTraceProvider(InShaderPlatform, Dispatcher)
{
}

bool FNiagaraAsyncGpuTraceProviderGsdf::IsSupported()
{
	return GNiagaraAsyncGpuTraceGsdfEnabled
		&& DoesProjectSupportDistanceFields();
}

bool FNiagaraAsyncGpuTraceProviderGsdf::IsAvailable() const
{
	if (!GNiagaraAsyncGpuTraceGsdfEnabled)
	{
		return false;
	}

	// check the feature level of the scene.  Gsdf sampling requires SM5+
	if (Dispatcher->GetSceneInterface()->GetFeatureLevel() < ERHIFeatureLevel::SM5)
	{
		return false;
	}

	return true;
}

void FNiagaraAsyncGpuTraceProviderGsdf::PostRenderOpaque(FRDGBuilder& GraphBuilder, TConstStridedView<FSceneView> Views, TRDGUniformBufferRef<FSceneUniformParameters> SceneUniformBuffer, FCollisionGroupHashMap* CollisionGroupHash)
{
	if (const FGlobalDistanceFieldParameterData* DistanceFieldData = UE::FXRenderingUtils::GetGlobalDistanceFieldParameterData(Views))
	{
		m_DistanceFieldData = *DistanceFieldData;
	}
	else
	{
		m_DistanceFieldData = {};
	}

	m_ViewUniformBuffer = Views[0].ViewUniformBuffer;
}

void FNiagaraAsyncGpuTraceProviderGsdf::IssueTraces(FRDGBuilder& GraphBuilder, const FDispatchRequest& Request, TRDGUniformBufferRef<FSceneUniformParameters> SceneUniformBuffer, FCollisionGroupHashMap* CollisionHashMap, const FFXRayTracingSceneParameters& RayTracingScene)
{
	check(IsAvailable());

	if (Request.MaxTraceCount == 0)
	{
		return;
	}

	TShaderMapRef<FNiagaraRayMarchGlobalSdfCS> TraceShader(GetGlobalShaderMap(ShaderPlatform));

	FNiagaraRayMarchGlobalSdfCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FNiagaraRayMarchGlobalSdfCS::FParameters>();
	PassParameters->View = GetShaderBinding(m_ViewUniformBuffer);
	PassParameters->Traces = Request.TracesBuffer->SRV;
	PassParameters->TraceCounts = Request.TraceCountsBuffer->SRV;
	PassParameters->Results = Request.ResultsBuffer->UAV;
	FNiagaraDistanceFieldHelper::SetGlobalDistanceFieldParameters(&m_DistanceFieldData, PassParameters->GlobalDistanceFieldParameters);
	PassParameters->TracesOffset = Request.TracesOffset;
	PassParameters->TraceCountsOffset = Request.TraceCountsOffset;
	PassParameters->ResultsOffset = Request.ResultsOffset;
	PassParameters->MaxTraceCount = Request.MaxTraceCount;
	PassParameters->DistanceThreshold = 1.0f;

	const FIntVector ThreadGroupCount = FComputeShaderUtils::GetGroupCount(Request.MaxTraceCount, FNiagaraRayMarchGlobalSdfCS::kThreadGroupSizeX);
	FComputeShaderUtils::AddPass(
		GraphBuilder,
		RDG_EVENT_NAME("NiagaraIssueTracesGsdf"),
		ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
		TraceShader,
		PassParameters,
		ThreadGroupCount);
}

void FNiagaraAsyncGpuTraceProviderGsdf::Reset()
{
	m_DistanceFieldData = FGlobalDistanceFieldParameterData();
	m_ViewUniformBuffer = TUniformBufferRef<FViewUniformShaderParameters>();
}
