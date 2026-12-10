// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubstrateMaterialSampling.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RendererUtils.h"
#include "SceneRendering.h"
#include "SceneTextures.h"
#include "ShaderParameterStruct.h"
#include "Substrate/Substrate.h"

namespace Substrate
{
class FSubstrateMaterialSampleCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FSubstrateMaterialSampleCS);
	SHADER_USE_PARAMETER_STRUCT(FSubstrateMaterialSampleCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTexturesStruct)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSubstratePublicGlobalUniformParameters, SubstratePublic)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<int2>, Coordinates)
		SHADER_PARAMETER(uint32, SampleCount)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<FMaterialSample>, OutSamples)
	END_SHADER_PARAMETER_STRUCT()

	static constexpr int32 ThreadGroupSize = 64;

	/** Adaptive Substrate material data exists only without the blendable GBuffer. */
	static bool IsSupported(EShaderPlatform Platform)
	{
		return IsSubstrateEnabled()
			&& !IsSubstrateBlendableGBufferEnabled(Platform)
			&& IsFeatureLevelSupported(Platform, ERHIFeatureLevel::SM5);
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsSupported(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
	}
};
IMPLEMENT_GLOBAL_SHADER(FSubstrateMaterialSampleCS, "/Engine/Private/Substrate/SubstrateMaterialProperties.usf", "MainCS", SF_Compute);

FRDGBufferRef AddMaterialSamplePass(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures,
	TConstArrayView<FIntPoint> Coordinates)
{
	check(IsInRenderingThread());
	// Views below SM5 use the mobile shading path.
	if (Coordinates.IsEmpty() || !SceneTextures || !View.bIsViewInfo
		|| FMath::DivideAndRoundUp(Coordinates.Num(), FSubstrateMaterialSampleCS::ThreadGroupSize) > GRHIMaxDispatchThreadGroupsPerDimension.X
		|| View.GetFeatureLevel() < ERHIFeatureLevel::SM5
		|| !FSubstrateMaterialSampleCS::IsSupported(View.GetShaderPlatform()))
	{
		return nullptr;
	}

	const FViewInfo& ViewInfo = static_cast<const FViewInfo&>(View);
	TArray<FIntPoint> ValidatedCoordinates;
	ValidatedCoordinates.Reserve(Coordinates.Num());
	for (FIntPoint Coordinate : Coordinates)
	{
		ValidatedCoordinates.Add(ViewInfo.ViewRect.Contains(Coordinate) ? Coordinate : FIntPoint(-1, -1));
	}
	FRDGBufferRef Output = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateStructuredDesc(sizeof(FMaterialSample), Coordinates.Num()), TEXT("SubstrateMaterialSamples"));
	auto* Parameters = GraphBuilder.AllocParameters<FSubstrateMaterialSampleCS::FParameters>();
	Parameters->View = View.ViewUniformBuffer;
	Parameters->SceneTexturesStruct = SceneTextures;
	Parameters->SubstratePublic = GetPublicGlobalUniformBuffer(GraphBuilder, *ViewInfo.GetSceneTexturesChecked());
	Parameters->Coordinates = GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, TEXT("SubstrateMaterialSampleCoordinates"), ValidatedCoordinates));
	Parameters->SampleCount = Coordinates.Num();
	Parameters->OutSamples = GraphBuilder.CreateUAV(Output);
	TShaderMapRef<FSubstrateMaterialSampleCS> Shader(GetGlobalShaderMap(View.GetShaderPlatform()));
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("SubstrateMaterialSamples"), Shader, Parameters,
		FComputeShaderUtils::GetGroupCount(Coordinates.Num(), FSubstrateMaterialSampleCS::ThreadGroupSize));
	return Output;
}
}
