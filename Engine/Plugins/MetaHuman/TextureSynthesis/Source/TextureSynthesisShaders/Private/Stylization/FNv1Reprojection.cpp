// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// GPU part of the FNv1 reprojection: the bilinear sampling through the map and the border passes.

#include "Stylization/FNv1Reprojection.h"

#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"
#include "Stylization/FNv1ReprojectionPrivate.h"
#include "Stylization/StylizationTypesPrivate.h"
#include "TextureSynthesisShaderUtils.h"

#define TEXTURESYNTHESIS_FNV1_SHADER_PATH "/Plugin/TextureSynthesis/Private/Stylization/FNv1Reprojection.usf"

namespace
{
class FFNv1ShaderBase : public FGlobalShader
{
public:
	FFNv1ShaderBase() = default;
	FFNv1ShaderBase(const ShaderMetaType::CompiledShaderInitializerType& Initializer) : FGlobalShader(Initializer) {}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return UE::TextureSynthesis::ShouldCompileTextureSynthesisShader(Parameters);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), UE::TextureSynthesis::Stylization::StylizationThreadGroupSize);
	}
};
}

BEGIN_SHADER_PARAMETER_STRUCT(FFNv1SampleParameters, )
	SHADER_PARAMETER(FIntPoint, InputSize)
	SHADER_PARAMETER(FIntPoint, OutputSize)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Prepared)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float2>, SourceUV)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, Coverage)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, SampledOut)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, CoverageOut)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisFNv1SampleCS : public FFNv1ShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisFNv1SampleCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisFNv1SampleCS, FFNv1ShaderBase);
	using FParameters = FFNv1SampleParameters;
};

BEGIN_SHADER_PARAMETER_STRUCT(FFNv1BorderParameters, )
	SHADER_PARAMETER(FIntPoint, OutputSize)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, PreviousImage)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, PreviousCoverage)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, NextImage)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, NextCoverage)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisFNv1BorderPassCS : public FFNv1ShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisFNv1BorderPassCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisFNv1BorderPassCS, FFNv1ShaderBase);
	using FParameters = FFNv1BorderParameters;
};

IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisFNv1SampleCS, TEXTURESYNTHESIS_FNV1_SHADER_PATH, "FNv1SampleCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisFNv1BorderPassCS, TEXTURESYNTHESIS_FNV1_SHADER_PATH, "FNv1BorderPassCS", SF_Compute);

namespace UE::TextureSynthesis::Stylization
{
bool IsFNv1SamplingMapComplete(const FFNv1SamplingMap& Map)
{
	if (Map.Size.X <= 0 || Map.Size.Y <= 0)
	{
		return false;
	}
	const int64 NumTexels = static_cast<int64>(Map.Size.X) * Map.Size.Y;
	return Map.SourceUV.Num() == NumTexels && Map.Coverage.Num() == NumTexels;
}

FFNv1SamplingMapRDG UploadFNv1SamplingMap(FRDGBuilder& GraphBuilder, const FFNv1SamplingMap& Map)
{
	checkf(IsFNv1SamplingMapComplete(Map), TEXT("The FNv1 sampling map of %d x %d holds %d source UVs and %d coverage values."), Map.Size.X, Map.Size.Y, Map.SourceUV.Num(),
		Map.Coverage.Num());
	const int32 NumTexels = Map.Size.X * Map.Size.Y;
	// The map's arrays outlive the graph, so the UV upload does not copy. The coverage goes up as 32-bit values.
	uint32* CoverageData = GraphBuilder.AllocPODArray<uint32>(NumTexels);
	for (int32 Index = 0; Index < NumTexels; ++Index)
	{
		CoverageData[Index] = Map.Coverage[Index];
	}
	FFNv1SamplingMapRDG Result;
	Result.Size = Map.Size;
	Result.SourceUV = CreateStructuredBuffer(GraphBuilder, TEXT("TextureSynthesis.FNv1.SourceUV"), sizeof(FVector2f), NumTexels, Map.SourceUV.GetData(), NumTexels * sizeof(FVector2f), ERDGInitialDataFlags::NoCopy);
	Result.Coverage = CreateStructuredBuffer(GraphBuilder, TEXT("TextureSynthesis.FNv1.Coverage"), sizeof(uint32), NumTexels, CoverageData, NumTexels * sizeof(uint32), ERDGInitialDataFlags::NoCopy);
	return Result;
}

FFNv1ReprojectionResult AddFNv1ReprojectionPasses(FRDGBuilder& GraphBuilder, const FRDGImage& PreparedBytes, const FFNv1SamplingMapRDG& Map)
{
	check(PreparedBytes.IsValid() && PreparedBytes.Values == EImageValues::Bytes && Map.Size.X > 0 && Map.Size.Y > 0 && Map.SourceUV && Map.Coverage);
	const FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
	const TShaderMapRef<FTextureSynthesisFNv1SampleCS> SampleShader(ShaderMap);
	const TShaderMapRef<FTextureSynthesisFNv1BorderPassCS> BorderShader(ShaderMap);
	const FRDGBufferSRVRef SourceUV = GraphBuilder.CreateSRV(Map.SourceUV);
	const FRDGBufferSRVRef Coverage = GraphBuilder.CreateSRV(Map.Coverage);

	FRDGImage Image = CreateImage(GraphBuilder, Map.Size, EImageValues::Bytes, TEXT("TextureSynthesis.FNv1.Sampled"));
	FRDGImage Covered = CreateImage(GraphBuilder, Map.Size, EImageValues::Unit, TEXT("TextureSynthesis.FNv1.SampledCoverage"));
	{
		FFNv1SampleParameters* Parameters = GraphBuilder.AllocParameters<FFNv1SampleParameters>();
		Parameters->InputSize = PreparedBytes.Size;
		Parameters->OutputSize = Map.Size;
		Parameters->Prepared = GraphBuilder.CreateSRV(PreparedBytes.Buffer);
		Parameters->SourceUV = SourceUV;
		Parameters->Coverage = Coverage;
		Parameters->SampledOut = GraphBuilder.CreateUAV(Image.Buffer);
		Parameters->CoverageOut = GraphBuilder.CreateUAV(Covered.Buffer);
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.FNv1.Sample"), ERDGPassFlags::Compute, SampleShader, Parameters, TexelGroupCount(Map.Size));
	}
	for (int32 Pass = 0; Pass < FNv1BorderPasses; ++Pass)
	{
		const FRDGImage NextImage = CreateImage(GraphBuilder, Map.Size, EImageValues::Bytes, TEXT("TextureSynthesis.FNv1.Expanded"));
		const FRDGImage NextCovered = CreateImage(GraphBuilder, Map.Size, EImageValues::Unit, TEXT("TextureSynthesis.FNv1.ExpandedCoverage"));
		FFNv1BorderParameters* Parameters = GraphBuilder.AllocParameters<FFNv1BorderParameters>();
		Parameters->OutputSize = Map.Size;
		Parameters->PreviousImage = GraphBuilder.CreateSRV(Image.Buffer);
		Parameters->PreviousCoverage = GraphBuilder.CreateSRV(Covered.Buffer);
		Parameters->NextImage = GraphBuilder.CreateUAV(NextImage.Buffer);
		Parameters->NextCoverage = GraphBuilder.CreateUAV(NextCovered.Buffer);
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.FNv1.Border%d", Pass + 1), ERDGPassFlags::Compute, BorderShader, Parameters, TexelGroupCount(Map.Size));
		Image = NextImage;
		Covered = NextCovered;
	}
	FFNv1ReprojectionResult Result;
	Result.Albedo = Image;
	Result.ExpandedCoverage = Covered;
	return Result;
}
}
