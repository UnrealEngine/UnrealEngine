// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Stylization/GuidedFilter.h"

#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"
#include "Stylization/ImageFilters.h"
#include "Stylization/StylizationTypesPrivate.h"
#include "TextureSynthesisShaderUtils.h"

#define TEXTURESYNTHESIS_GUIDED_SHADER_PATH "/Plugin/TextureSynthesis/Private/Stylization/GuidedFilter.usf"

namespace
{
class FGuidedShaderBase : public FGlobalShader
{
public:
	FGuidedShaderBase() = default;
	FGuidedShaderBase(const ShaderMetaType::CompiledShaderInitializerType& Initializer) : FGlobalShader(Initializer) {}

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

BEGIN_SHADER_PARAMETER_STRUCT(FGuidedProductsParameters, )
	SHADER_PARAMETER(FIntPoint, Size)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Source)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Guide)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, CenteredGuide)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, CenteredSource)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, GuideGuide0)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, GuideGuide1)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, GuideSource0)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, GuideSource1)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, GuideSource2)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisGuidedProductsCS : public FGuidedShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisGuidedProductsCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisGuidedProductsCS, FGuidedShaderBase);
	using FParameters = FGuidedProductsParameters;
};

BEGIN_SHADER_PARAMETER_STRUCT(FGuidedSolveParameters, )
	SHADER_PARAMETER(FIntPoint, Size)
	SHADER_PARAMETER(float, Epsilon)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, MeanGuide)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, MeanSource)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, MeanGuideGuide0)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, MeanGuideGuide1)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, MeanGuideSource0)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, MeanGuideSource1)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, MeanGuideSource2)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, Slopes0)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, Slopes1)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, Slopes2)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, Intercept)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisGuidedSolveCS : public FGuidedShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisGuidedSolveCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisGuidedSolveCS, FGuidedShaderBase);
	using FParameters = FGuidedSolveParameters;
};

BEGIN_SHADER_PARAMETER_STRUCT(FGuidedCombineParameters, )
	SHADER_PARAMETER(FIntPoint, Size)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, CenteredGuideIn)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, MeanSlopes0)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, MeanSlopes1)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, MeanSlopes2)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, MeanIntercept)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, Output)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisGuidedCombineCS : public FGuidedShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisGuidedCombineCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisGuidedCombineCS, FGuidedShaderBase);
	using FParameters = FGuidedCombineParameters;
};

IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisGuidedProductsCS, TEXTURESYNTHESIS_GUIDED_SHADER_PATH, "GuidedProductsCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisGuidedSolveCS, TEXTURESYNTHESIS_GUIDED_SHADER_PATH, "GuidedSolveCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisGuidedCombineCS, TEXTURESYNTHESIS_GUIDED_SHADER_PATH, "GuidedCombineCS", SF_Compute);

namespace UE::TextureSynthesis::Stylization
{
FRDGImage AddGuidedFilterPasses(FRDGBuilder& GraphBuilder, const FRDGImage& Source, const FRDGImage& Guide, int32 Radius, float Epsilon, const TCHAR* Name)
{
	check(Source.IsValid() && Guide.IsValid() && Source.Size == Guide.Size && Radius >= 1 && Epsilon > 0.0f);
	const FIntPoint Size = Source.Size;
	const FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
	const TShaderMapRef<FTextureSynthesisGuidedProductsCS> ProductsShader(ShaderMap);
	const TShaderMapRef<FTextureSynthesisGuidedSolveCS> SolveShader(ShaderMap);
	const TShaderMapRef<FTextureSynthesisGuidedCombineCS> CombineShader(ShaderMap);
	const auto Image = [&GraphBuilder, Size](const TCHAR* ImageName) { return CreateImage(GraphBuilder, Size, EImageValues::Unit, ImageName); };

	// Products.
	const FRDGImage CenteredGuide = Image(TEXT("TextureSynthesis.Guided.CenteredGuide"));
	const FRDGImage CenteredSource = Image(TEXT("TextureSynthesis.Guided.CenteredSource"));
	const FRDGImage GuideGuide0 = Image(TEXT("TextureSynthesis.Guided.GuideGuide0"));
	const FRDGImage GuideGuide1 = Image(TEXT("TextureSynthesis.Guided.GuideGuide1"));
	const FRDGImage GuideSource0 = Image(TEXT("TextureSynthesis.Guided.GuideSource0"));
	const FRDGImage GuideSource1 = Image(TEXT("TextureSynthesis.Guided.GuideSource1"));
	const FRDGImage GuideSource2 = Image(TEXT("TextureSynthesis.Guided.GuideSource2"));
	{
		FGuidedProductsParameters* Parameters = GraphBuilder.AllocParameters<FGuidedProductsParameters>();
		Parameters->Size = Size;
		Parameters->Source = GraphBuilder.CreateSRV(Source.Buffer);
		Parameters->Guide = GraphBuilder.CreateSRV(Guide.Buffer);
		Parameters->CenteredGuide = GraphBuilder.CreateUAV(CenteredGuide.Buffer);
		Parameters->CenteredSource = GraphBuilder.CreateUAV(CenteredSource.Buffer);
		Parameters->GuideGuide0 = GraphBuilder.CreateUAV(GuideGuide0.Buffer);
		Parameters->GuideGuide1 = GraphBuilder.CreateUAV(GuideGuide1.Buffer);
		Parameters->GuideSource0 = GraphBuilder.CreateUAV(GuideSource0.Buffer);
		Parameters->GuideSource1 = GraphBuilder.CreateUAV(GuideSource1.Buffer);
		Parameters->GuideSource2 = GraphBuilder.CreateUAV(GuideSource2.Buffer);
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("%s.Products", Name), ERDGPassFlags::Compute, ProductsShader, Parameters, TexelGroupCount(Size));
	}

	// Box means of the seven product images.
	const FRDGImage MeanGuide = AddBoxMeanPasses(GraphBuilder, CenteredGuide, Radius, TEXT("TextureSynthesis.Guided.MeanGuide"));
	const FRDGImage MeanSource = AddBoxMeanPasses(GraphBuilder, CenteredSource, Radius, TEXT("TextureSynthesis.Guided.MeanSource"));
	const FRDGImage MeanGuideGuide0 = AddBoxMeanPasses(GraphBuilder, GuideGuide0, Radius, TEXT("TextureSynthesis.Guided.MeanGuideGuide0"));
	const FRDGImage MeanGuideGuide1 = AddBoxMeanPasses(GraphBuilder, GuideGuide1, Radius, TEXT("TextureSynthesis.Guided.MeanGuideGuide1"));
	const FRDGImage MeanGuideSource0 = AddBoxMeanPasses(GraphBuilder, GuideSource0, Radius, TEXT("TextureSynthesis.Guided.MeanGuideSource0"));
	const FRDGImage MeanGuideSource1 = AddBoxMeanPasses(GraphBuilder, GuideSource1, Radius, TEXT("TextureSynthesis.Guided.MeanGuideSource1"));
	const FRDGImage MeanGuideSource2 = AddBoxMeanPasses(GraphBuilder, GuideSource2, Radius, TEXT("TextureSynthesis.Guided.MeanGuideSource2"));

	// Solve.
	const FRDGImage Slopes0 = Image(TEXT("TextureSynthesis.Guided.Slopes0"));
	const FRDGImage Slopes1 = Image(TEXT("TextureSynthesis.Guided.Slopes1"));
	const FRDGImage Slopes2 = Image(TEXT("TextureSynthesis.Guided.Slopes2"));
	const FRDGImage Intercept = Image(TEXT("TextureSynthesis.Guided.Intercept"));
	{
		FGuidedSolveParameters* Parameters = GraphBuilder.AllocParameters<FGuidedSolveParameters>();
		Parameters->Size = Size;
		Parameters->Epsilon = Epsilon;
		Parameters->MeanGuide = GraphBuilder.CreateSRV(MeanGuide.Buffer);
		Parameters->MeanSource = GraphBuilder.CreateSRV(MeanSource.Buffer);
		Parameters->MeanGuideGuide0 = GraphBuilder.CreateSRV(MeanGuideGuide0.Buffer);
		Parameters->MeanGuideGuide1 = GraphBuilder.CreateSRV(MeanGuideGuide1.Buffer);
		Parameters->MeanGuideSource0 = GraphBuilder.CreateSRV(MeanGuideSource0.Buffer);
		Parameters->MeanGuideSource1 = GraphBuilder.CreateSRV(MeanGuideSource1.Buffer);
		Parameters->MeanGuideSource2 = GraphBuilder.CreateSRV(MeanGuideSource2.Buffer);
		Parameters->Slopes0 = GraphBuilder.CreateUAV(Slopes0.Buffer);
		Parameters->Slopes1 = GraphBuilder.CreateUAV(Slopes1.Buffer);
		Parameters->Slopes2 = GraphBuilder.CreateUAV(Slopes2.Buffer);
		Parameters->Intercept = GraphBuilder.CreateUAV(Intercept.Buffer);
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("%s.Solve", Name), ERDGPassFlags::Compute, SolveShader, Parameters, TexelGroupCount(Size));
	}

	// Box means of the model, then the combination.
	const FRDGImage MeanSlopes0 = AddBoxMeanPasses(GraphBuilder, Slopes0, Radius, TEXT("TextureSynthesis.Guided.MeanSlopes0"));
	const FRDGImage MeanSlopes1 = AddBoxMeanPasses(GraphBuilder, Slopes1, Radius, TEXT("TextureSynthesis.Guided.MeanSlopes1"));
	const FRDGImage MeanSlopes2 = AddBoxMeanPasses(GraphBuilder, Slopes2, Radius, TEXT("TextureSynthesis.Guided.MeanSlopes2"));
	const FRDGImage MeanIntercept = AddBoxMeanPasses(GraphBuilder, Intercept, Radius, TEXT("TextureSynthesis.Guided.MeanIntercept"));
	const FRDGImage Output = Image(Name);
	{
		FGuidedCombineParameters* Parameters = GraphBuilder.AllocParameters<FGuidedCombineParameters>();
		Parameters->Size = Size;
		Parameters->CenteredGuideIn = GraphBuilder.CreateSRV(CenteredGuide.Buffer);
		Parameters->MeanSlopes0 = GraphBuilder.CreateSRV(MeanSlopes0.Buffer);
		Parameters->MeanSlopes1 = GraphBuilder.CreateSRV(MeanSlopes1.Buffer);
		Parameters->MeanSlopes2 = GraphBuilder.CreateSRV(MeanSlopes2.Buffer);
		Parameters->MeanIntercept = GraphBuilder.CreateSRV(MeanIntercept.Buffer);
		Parameters->Output = GraphBuilder.CreateUAV(Output.Buffer);
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("%s.Combine", Name), ERDGPassFlags::Compute, CombineShader, Parameters, TexelGroupCount(Size));
	}
	return Output;
}
}
