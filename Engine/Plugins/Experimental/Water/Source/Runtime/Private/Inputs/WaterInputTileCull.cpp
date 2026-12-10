// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Inputs/WaterInputTileCull.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "Inputs/WaterInputProxy.h"

class FWaterDenseInputTileCullCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FWaterDenseInputTileCullCS);
	SHADER_USE_PARAMETER_STRUCT(FWaterDenseInputTileCullCS, FGlobalShader);
	using FParameters = FWaterInputRenderTargetTileCullParameters;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& Environment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, Environment);
		Environment.SetDefine(TEXT("WATER_INPUT_TILE_ATLAS"), 0);
	}
};

class FWaterAtlasInputTileCullCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FWaterAtlasInputTileCullCS);
	SHADER_USE_PARAMETER_STRUCT(FWaterAtlasInputTileCullCS, FGlobalShader);
	using FParameters = FWaterInputAtlasTileCullParameters;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& Environment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, Environment);
		Environment.SetDefine(TEXT("WATER_INPUT_TILE_ATLAS"), 1);
	}
};

IMPLEMENT_GLOBAL_SHADER(FWaterDenseInputTileCullCS, "/Plugin/Water/Private/DynamicData/WaterInputCull.usf", "MainCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FWaterAtlasInputTileCullCS, "/Plugin/Water/Private/DynamicData/WaterInputCull.usf", "MainCS", SF_Compute);

void FWaterInputProxy::CullTiles_RenderThread(FRDGBuilder& GraphBuilder, const FWaterInputTileCullData& CullData) const
{
	check(IsInRenderingThread());

	if (TileCuller && TileCuller->TryCullTiles_RenderThread(GraphBuilder, CullData))
	{
		return;
	}

	if (CullData.Parameters.IsType<FWaterInputAtlasTileCullParameters>())
	{
		FWaterInputAtlasTileCullParameters* Parameters = GraphBuilder.AllocParameters<FWaterInputAtlasTileCullParameters>();
		*Parameters = CullData.Parameters.Get<FWaterInputAtlasTileCullParameters>();
		TShaderMapRef<FWaterAtlasInputTileCullCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("WaterAtlasInputTileCull"), Shader, Parameters, Parameters->CandidateArgs, CullData.CandidateArgsOffset);
	}
	else
	{
		FWaterInputRenderTargetTileCullParameters* Parameters = GraphBuilder.AllocParameters<FWaterInputRenderTargetTileCullParameters>();
		*Parameters = CullData.Parameters.Get<FWaterInputRenderTargetTileCullParameters>();
		TShaderMapRef<FWaterDenseInputTileCullCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
		const uint32 NumCandidates = Parameters->CandidateTileCount.X * Parameters->CandidateTileCount.Y;

		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("WaterDenseInputTileCull"), Shader, Parameters, FComputeShaderUtils::GetGroupCountWrapped(NumCandidates, 64));
	}
}
