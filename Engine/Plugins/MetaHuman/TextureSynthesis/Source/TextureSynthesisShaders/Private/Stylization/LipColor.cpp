// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Stylization/LipColor.h"

#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"
#include "Stylization/LipColorPrivate.h"
#include "Stylization/StylizationTypesPrivate.h"
#include "TextureSynthesisShaderUtils.h"

#define TEXTURESYNTHESIS_LIP_SHADER_PATH "/Plugin/TextureSynthesis/Private/Stylization/LipColor.usf"

namespace
{
class FLipShaderBase : public FGlobalShader
{
public:
	FLipShaderBase() = default;
	FLipShaderBase(const ShaderMetaType::CompiledShaderInitializerType& Initializer) : FGlobalShader(Initializer) {}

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

BEGIN_SHADER_PARAMETER_STRUCT(FLipFeatherParameters, )
	SHADER_PARAMETER(FIntPoint, Size)
	SHADER_PARAMETER(float, Radius)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, Coverage)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, SignedDistance)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, FeatherOut)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisLipFeatherCS : public FLipShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisLipFeatherCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisLipFeatherCS, FLipShaderBase);
	using FParameters = FLipFeatherParameters;
};

BEGIN_SHADER_PARAMETER_STRUCT(FLipComposeParameters, )
	SHADER_PARAMETER(FIntPoint, Size)
	SHADER_PARAMETER(float, Opacity)
	SHADER_PARAMETER(FVector3f, Color)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Prepared)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Feather)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, Output)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisLipComposeCS : public FLipShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisLipComposeCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisLipComposeCS, FLipShaderBase);
	using FParameters = FLipComposeParameters;
};

IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisLipFeatherCS, TEXTURESYNTHESIS_LIP_SHADER_PATH, "LipFeatherCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisLipComposeCS, TEXTURESYNTHESIS_LIP_SHADER_PATH, "LipComposeCS", SF_Compute);

namespace UE::TextureSynthesis::Stylization
{
bool FLipColorSettings::Validate(const FLipCoverage& Coverage, FString& OutError) const
{
	// source_state.py validate_rgb_bytes and validate_lip_settings, lip_colour.py feather and compose.
	for (int32 Channel = 0; Channel < 3; ++Channel)
	{
		if (RGB[Channel] < 0 || RGB[Channel] > 255)
		{
			OutError = TEXT("A color requires three integer RGB values from 0 to 255.");
			return false;
		}
	}
	if (!FMath::IsFinite(Feather) || Feather < 0.0f || Feather > 16.0f)
	{
		OutError = TEXT("Lip feather must be between 0 and 16 DHI reference pixels.");
		return false;
	}
	if (Feather > Coverage.MaximumCoreRadius)
	{
		OutError = TEXT("Lip feather must be nonnegative and retain an opaque core.");
		return false;
	}
	if (!FMath::IsFinite(Opacity) || Opacity < 0.0f || Opacity > 1.0f)
	{
		OutError = TEXT("Lip opacity must be between zero and one.");
		return false;
	}
	return true;
}

FLipCoverageRDG UploadLipCoverage(FRDGBuilder& GraphBuilder, const FLipCoverage& Coverage)
{
	FLipCoverageRDG Result;
	Result.Size = Coverage.Size;
	Result.Coverage = UploadScalarImage(GraphBuilder, Coverage.Coverage, Coverage.Size, TEXT("TextureSynthesis.Lip.Coverage"));
	Result.SignedDistance = UploadScalarImage(GraphBuilder, Coverage.SignedDistance, Coverage.Size, TEXT("TextureSynthesis.Lip.SignedDistance"));
	return Result;
}

FRDGImage AddLipFeatherPass(FRDGBuilder& GraphBuilder, const FLipCoverageRDG& Coverage, float Feather)
{
	const TShaderMapRef<FTextureSynthesisLipFeatherCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	const FRDGImage Output = CreateImage(GraphBuilder, Coverage.Size, EImageValues::Unit, TEXT("TextureSynthesis.Lip.Feather"));
	FLipFeatherParameters* Parameters = GraphBuilder.AllocParameters<FLipFeatherParameters>();
	Parameters->Size = Coverage.Size;
	Parameters->Radius = Feather;
	Parameters->Coverage = GraphBuilder.CreateSRV(Coverage.Coverage.Buffer);
	Parameters->SignedDistance = GraphBuilder.CreateSRV(Coverage.SignedDistance.Buffer);
	Parameters->FeatherOut = GraphBuilder.CreateUAV(Output.Buffer);
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.Lip.Feather"), ERDGPassFlags::Compute, Shader, Parameters, TexelGroupCount(Coverage.Size));
	return Output;
}

FRDGImage AddLipComposePass(FRDGBuilder& GraphBuilder, const FRDGImage& PreparedBytes, const FRDGImage& Feather, const FLipColorSettings& Settings)
{
	check(PreparedBytes.IsValid() && PreparedBytes.Values == EImageValues::Bytes && Feather.IsValid() && PreparedBytes.Size == Feather.Size);
	const TShaderMapRef<FTextureSynthesisLipComposeCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	const FRDGImage Output = CreateImage(GraphBuilder, PreparedBytes.Size, EImageValues::Bytes, TEXT("TextureSynthesis.Lip.Composed"));
	FLipComposeParameters* Parameters = GraphBuilder.AllocParameters<FLipComposeParameters>();
	Parameters->Size = PreparedBytes.Size;
	Parameters->Opacity = Settings.Opacity;
	Parameters->Color = FVector3f(static_cast<float>(Settings.RGB.X), static_cast<float>(Settings.RGB.Y), static_cast<float>(Settings.RGB.Z));
	Parameters->Prepared = GraphBuilder.CreateSRV(PreparedBytes.Buffer);
	Parameters->Feather = GraphBuilder.CreateSRV(Feather.Buffer);
	Parameters->Output = GraphBuilder.CreateUAV(Output.Buffer);
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.Lip.Compose"), ERDGPassFlags::Compute, Shader, Parameters, TexelGroupCount(PreparedBytes.Size));
	return Output;
}
}
