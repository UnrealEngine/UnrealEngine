// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Stylization/BaseStylization.h"

#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"
#include "Stylization/BaseStylizationSettingsPrivate.h"
#include "Stylization/GuidedFilter.h"
#include "Stylization/ImageFilters.h"
#include "Stylization/StylizationTypesPrivate.h"
#include "TextureSynthesisShaderUtils.h"

#define TEXTURESYNTHESIS_BASE_SHADER_PATH "/Plugin/TextureSynthesis/Private/Stylization/BaseStylization.usf"

namespace
{
class FBaseShaderBase : public FGlobalShader
{
public:
	FBaseShaderBase() = default;
	FBaseShaderBase(const ShaderMetaType::CompiledShaderInitializerType& Initializer) : FGlobalShader(Initializer) {}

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

BEGIN_SHADER_PARAMETER_STRUCT(FUnaryParameters, )
	SHADER_PARAMETER(FIntPoint, Size)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Input)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, Output)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisBytesToUnitCS : public FBaseShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisBytesToUnitCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisBytesToUnitCS, FBaseShaderBase);
	using FParameters = FUnaryParameters;
};

class FTextureSynthesisRoundTo8BitCS : public FBaseShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisRoundTo8BitCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisRoundTo8BitCS, FBaseShaderBase);
	using FParameters = FUnaryParameters;
};

BEGIN_SHADER_PARAMETER_STRUCT(FCandidateParameters, )
	SHADER_PARAMETER(FIntPoint, Size)
	SHADER_PARAMETER(float, RemoveFine)
	SHADER_PARAMETER(float, RemoveMedium)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Source)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Fine)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Coarse)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, Output)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisCandidateCS : public FBaseShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisCandidateCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisCandidateCS, FBaseShaderBase);
	using FParameters = FCandidateParameters;
};

BEGIN_SHADER_PARAMETER_STRUCT(FLinearDifferenceParameters, )
	SHADER_PARAMETER(FIntPoint, Size)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Source)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Candidate)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, Output)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisLinearDifferenceCS : public FBaseShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisLinearDifferenceCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisLinearDifferenceCS, FBaseShaderBase);
	using FParameters = FLinearDifferenceParameters;
};

BEGIN_SHADER_PARAMETER_STRUCT(FPreservationCombineParameters, )
	SHADER_PARAMETER(FIntPoint, Size)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Candidate)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Correction)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, Output)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisPreservationCombineCS : public FBaseShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisPreservationCombineCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisPreservationCombineCS, FBaseShaderBase);
	using FParameters = FPreservationCombineParameters;
};

IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisBytesToUnitCS, TEXTURESYNTHESIS_BASE_SHADER_PATH, "BytesToUnitCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisRoundTo8BitCS, TEXTURESYNTHESIS_BASE_SHADER_PATH, "RoundTo8BitCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisCandidateCS, TEXTURESYNTHESIS_BASE_SHADER_PATH, "CandidateCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisLinearDifferenceCS, TEXTURESYNTHESIS_BASE_SHADER_PATH, "LinearDifferenceCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisPreservationCombineCS, TEXTURESYNTHESIS_BASE_SHADER_PATH, "PreservationCombineCS", SF_Compute);

namespace UE::TextureSynthesis::Stylization
{
namespace Private
{
template <typename TShader>
FRDGImage AddUnaryPass(FRDGBuilder& GraphBuilder, const FRDGImage& Input, EImageValues OutputValues, const TCHAR* Name)
{
	check(Input.IsValid());
	const TShaderMapRef<TShader> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	const FRDGImage Output = CreateImage(GraphBuilder, Input.Size, OutputValues, Name);
	FUnaryParameters* Parameters = GraphBuilder.AllocParameters<FUnaryParameters>();
	Parameters->Size = Input.Size;
	Parameters->Input = GraphBuilder.CreateSRV(Input.Buffer);
	Parameters->Output = GraphBuilder.CreateUAV(Output.Buffer);
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("%s", Name), ERDGPassFlags::Compute, Shader, Parameters, TexelGroupCount(Input.Size));
	return Output;
}
}

FRDGImage AddBytesToUnitPass(FRDGBuilder& GraphBuilder, const FRDGImage& Bytes, const TCHAR* Name)
{
	check(Bytes.Values == EImageValues::Bytes);
	return Private::AddUnaryPass<FTextureSynthesisBytesToUnitCS>(GraphBuilder, Bytes, EImageValues::Unit, Name);
}

FRDGImage AddRoundTo8BitPass(FRDGBuilder& GraphBuilder, const FRDGImage& Unit, const TCHAR* Name)
{
	check(Unit.Values == EImageValues::Unit);
	return Private::AddUnaryPass<FTextureSynthesisRoundTo8BitCS>(GraphBuilder, Unit, EImageValues::Bytes, Name);
}

FRDGImage AddMultiscaleDetailSuppressionPasses(FRDGBuilder& GraphBuilder, const FRDGImage& SourceUnit, const FMultiscaleSettings& Settings)
{
	check(SourceUnit.IsValid() && SourceUnit.Values == EImageValues::Unit);
	const FResolvedMultiscale Resolved = Resolve(Settings);
	if (Resolved.bBypass)
	{
		return SourceUnit;
	}
	const FRDGImage Guide = AddGaussianBlurPasses(GraphBuilder, SourceUnit, Resolved.GuideSigma, TEXT("TextureSynthesis.Multiscale.Guide"));
	const FRDGImage Fine = AddGuidedFilterPasses(GraphBuilder, SourceUnit, Guide, Resolved.SmallRadius, Resolved.Epsilon, TEXT("TextureSynthesis.Multiscale.Fine"));
	const FRDGImage Coarse = AddGuidedFilterPasses(GraphBuilder, SourceUnit, Guide, Resolved.LargeRadius, Resolved.Epsilon, TEXT("TextureSynthesis.Multiscale.Coarse"));
	const TShaderMapRef<FTextureSynthesisCandidateCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	const FRDGImage Candidate = CreateImage(GraphBuilder, SourceUnit.Size, EImageValues::Unit, TEXT("TextureSynthesis.Multiscale.Candidate"));
	FCandidateParameters* Parameters = GraphBuilder.AllocParameters<FCandidateParameters>();
	Parameters->Size = SourceUnit.Size;
	Parameters->RemoveFine = Resolved.RemoveFine;
	Parameters->RemoveMedium = Resolved.RemoveMedium;
	Parameters->Source = GraphBuilder.CreateSRV(SourceUnit.Buffer);
	Parameters->Fine = GraphBuilder.CreateSRV(Fine.Buffer);
	Parameters->Coarse = GraphBuilder.CreateSRV(Coarse.Buffer);
	Parameters->Output = GraphBuilder.CreateUAV(Candidate.Buffer);
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.Multiscale.Candidate"), ERDGPassFlags::Compute, Shader, Parameters, TexelGroupCount(SourceUnit.Size));
	return Candidate;
}

FRDGImage AddColorPreservationPasses(FRDGBuilder& GraphBuilder, const FRDGImage& SourceUnit, const FRDGImage& CandidateUnit, double Sigma)
{
	check(SourceUnit.IsValid() && CandidateUnit.IsValid() && SourceUnit.Size == CandidateUnit.Size && Sigma >= 0.0);
	if (Sigma == 0.0)
	{
		return SourceUnit;
	}
	const FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
	const TShaderMapRef<FTextureSynthesisLinearDifferenceCS> DifferenceShader(ShaderMap);
	const TShaderMapRef<FTextureSynthesisPreservationCombineCS> CombineShader(ShaderMap);
	const FRDGImage Difference = CreateImage(GraphBuilder, SourceUnit.Size, EImageValues::Unit, TEXT("TextureSynthesis.Preservation.LinearDifference"));
	{
		FLinearDifferenceParameters* Parameters = GraphBuilder.AllocParameters<FLinearDifferenceParameters>();
		Parameters->Size = SourceUnit.Size;
		Parameters->Source = GraphBuilder.CreateSRV(SourceUnit.Buffer);
		Parameters->Candidate = GraphBuilder.CreateSRV(CandidateUnit.Buffer);
		Parameters->Output = GraphBuilder.CreateUAV(Difference.Buffer);
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.Preservation.LinearDifference"), ERDGPassFlags::Compute, DifferenceShader, Parameters, TexelGroupCount(SourceUnit.Size));
	}
	const FRDGImage Correction = AddGaussianBlurPasses(GraphBuilder, Difference, Sigma, TEXT("TextureSynthesis.Preservation.Correction"));
	const FRDGImage Output = CreateImage(GraphBuilder, SourceUnit.Size, EImageValues::Unit, TEXT("TextureSynthesis.Preservation.Preserved"));
	{
		FPreservationCombineParameters* Parameters = GraphBuilder.AllocParameters<FPreservationCombineParameters>();
		Parameters->Size = SourceUnit.Size;
		Parameters->Candidate = GraphBuilder.CreateSRV(CandidateUnit.Buffer);
		Parameters->Correction = GraphBuilder.CreateSRV(Correction.Buffer);
		Parameters->Output = GraphBuilder.CreateUAV(Output.Buffer);
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.Preservation.Combine"), ERDGPassFlags::Compute, CombineShader, Parameters, TexelGroupCount(SourceUnit.Size));
	}
	return Output;
}

FRDGImage AddBaseStylizationStages(FRDGBuilder& GraphBuilder, const FBaseStylizationSettings& Settings, const FRDGImage& SourceBytes)
{
	check(SourceBytes.IsValid() && SourceBytes.Values == EImageValues::Bytes);
	if (Resolve(Settings.Multiscale).bBypass)
	{
		// is_zero_strength: the Base stylization view shows the input pixels themselves.
		return SourceBytes;
	}
	const FRDGImage SourceUnit = AddBytesToUnitPass(GraphBuilder, SourceBytes, TEXT("TextureSynthesis.Pipeline.SourceUnit"));
	const FRDGImage Candidate = AddMultiscaleDetailSuppressionPasses(GraphBuilder, SourceUnit, Settings.Multiscale);
	const FRDGImage Preserved = AddColorPreservationPasses(GraphBuilder, SourceUnit, Candidate, Settings.PreservationSigma);
	return AddRoundTo8BitPass(GraphBuilder, Preserved, TEXT("TextureSynthesis.Pipeline.Base8Bit"));
}
}
