// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Stylization/ImageFilters.h"

#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"
#include "Stylization/StylizationTypesPrivate.h"
#include "TextureSynthesisShaderUtils.h"

BEGIN_SHADER_PARAMETER_STRUCT(FSeparableFilterParameters, )
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Input)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, Weights)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, Output)
	SHADER_PARAMETER(FIntPoint, Size)
	SHADER_PARAMETER(int32, Radius)
	SHADER_PARAMETER(FIntPoint, Step)
	SHADER_PARAMETER(float, Scale)
	SHADER_PARAMETER(uint32, UseWeights)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisSeparableFilterCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisSeparableFilterCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisSeparableFilterCS, FGlobalShader);
	using FParameters = FSeparableFilterParameters;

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

IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisSeparableFilterCS, "/Plugin/TextureSynthesis/Private/Stylization/ImageFilters.usf", "SeparableFilterCS", SF_Compute);

namespace UE::TextureSynthesis::Stylization
{
namespace Private
{
/** Two passes of the separable filter, horizontal then vertical, as OpenCV's sepFilter2D applies a row kernel then a column kernel. */
FRDGImage AddSeparablePasses(FRDGBuilder& GraphBuilder, const FRDGImage& Input, int32 Radius, FRDGBufferSRVRef Weights, float Scale, const TCHAR* Name)
{
	check(Input.IsValid() && Radius >= 0);
	const TShaderMapRef<FTextureSynthesisSeparableFilterCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	// The shader declares the weights buffer, so a box pass binds a one-element dummy, made once for both axes.
	FRDGBufferSRVRef AxisWeights = Weights;
	if (AxisWeights == nullptr)
	{
		const float Dummy = 1.0f;
		AxisWeights = GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, TEXT("TextureSynthesis.Stylization.DummyWeights"), sizeof(float), 1, &Dummy, sizeof(float), ERDGInitialDataFlags::None));
	}
	FRDGImage Current = Input;
	for (int32 Axis = 0; Axis < 2; ++Axis)
	{
		const FRDGImage Next = CreateImage(GraphBuilder, Input.Size, Input.Values, Name);
		FSeparableFilterParameters* Parameters = GraphBuilder.AllocParameters<FSeparableFilterParameters>();
		Parameters->Input = GraphBuilder.CreateSRV(Current.Buffer);
		Parameters->Weights = AxisWeights;
		Parameters->Output = GraphBuilder.CreateUAV(Next.Buffer);
		Parameters->Size = Input.Size;
		Parameters->Radius = Radius;
		Parameters->Step = Axis == 0 ? FIntPoint(1, 0) : FIntPoint(0, 1);
		Parameters->Scale = Scale;
		Parameters->UseWeights = Weights != nullptr ? 1 : 0;
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("%s.%s", Name, Axis == 0 ? TEXT("Horizontal") : TEXT("Vertical")), ERDGPassFlags::Compute, Shader, Parameters, TexelGroupCount(Input.Size));
		Current = Next;
	}
	return Current;
}
}

FGaussianKernel BuildOpenCVGaussianKernel(double Sigma)
{
	check(Sigma > 0.0);
	// cv2.GaussianBlur with ksize (0, 0): ksize = cvRound(sigma * 4 * 2 + 1) | 1 for a float image. cvRound rounds half to even.
	const int32 KernelSize = static_cast<int32>(FMath::RoundHalfToEven(Sigma * 8.0 + 1.0)) | 1;
	FGaussianKernel Kernel;
	Kernel.Radius = KernelSize / 2;
	// cv2.getGaussianKernel in double: t = exp(-0.5 x^2 / sigma^2) with x = i - (n - 1) / 2, then divide by the sum.
	TArray<double> Values;
	Values.SetNumUninitialized(KernelSize);
	const double Scale2X = -0.5 / (Sigma * Sigma);
	double Sum = 0.0;
	for (int32 Index = 0; Index < KernelSize; ++Index)
	{
		const double X = Index - (KernelSize - 1) * 0.5;
		Values[Index] = FMath::Exp(Scale2X * X * X);
		Sum += Values[Index];
	}
	const double Normalization = 1.0 / Sum;
	Kernel.Weights.SetNumUninitialized(KernelSize);
	for (int32 Index = 0; Index < KernelSize; ++Index)
	{
		Kernel.Weights[Index] = static_cast<float>(Values[Index] * Normalization);
	}
	return Kernel;
}

FRDGImage AddGaussianBlurPasses(FRDGBuilder& GraphBuilder, const FRDGImage& Input, double Sigma, const TCHAR* Name)
{
	check(Sigma >= 0.0);
	if (Sigma == 0.0)
	{
		return Input;
	}
	const FGaussianKernel Kernel = BuildOpenCVGaussianKernel(Sigma);
	float* Weights = GraphBuilder.AllocPODArray<float>(Kernel.Weights.Num());
	FMemory::Memcpy(Weights, Kernel.Weights.GetData(), Kernel.Weights.Num() * sizeof(float));
	const FRDGBufferSRVRef WeightsSRV = GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, TEXT("TextureSynthesis.Stylization.GaussianWeights"), sizeof(float), Kernel.Weights.Num(), Weights, Kernel.Weights.Num() * sizeof(float), ERDGInitialDataFlags::NoCopy));
	return Private::AddSeparablePasses(GraphBuilder, Input, Kernel.Radius, WeightsSRV, 1.0f, Name);
}

FRDGImage AddBoxMeanPasses(FRDGBuilder& GraphBuilder, const FRDGImage& Input, int32 Radius, const TCHAR* Name)
{
	check(Radius >= 1);
	return Private::AddSeparablePasses(GraphBuilder, Input, Radius, nullptr, 1.0f / static_cast<float>(2 * Radius + 1), Name);
}
}
