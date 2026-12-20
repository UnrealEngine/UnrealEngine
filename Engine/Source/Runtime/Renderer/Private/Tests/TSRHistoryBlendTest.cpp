// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "Misc/AutomationTest.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RenderUtils.h"
#include "RHICommandList.h"
#include "RHIGPUReadback.h"
#include "ShaderCompilerCore.h"
#include "ShaderParameterStruct.h"

namespace UE::Renderer::Private::TSRHistoryBlendTest
{

static bool SupportsFP16History(EShaderPlatform Platform)
{
	// Match FTSRShader::Supports16BitVALU, including the Vulkan exclusion (UE-254365).
	return SupportsTSR(Platform) && !IsVulkanPlatform(Platform)
		&& FDataDrivenShaderPlatformInfo::GetSupportsRealTypes(Platform) != ERHIFeatureSupport::Unsupported;
}

class FTSRHistoryBlendTestCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FTSRHistoryBlendTestCS);
	SHADER_USE_PARAMETER_STRUCT(FTSRHistoryBlendTestCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(FVector4f, Weights)
		SHADER_PARAMETER(FVector4f, ToneWeights)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, OutputWeights)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return SupportsFP16History(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("DIM_16BIT_VALU"), 1);
		OutEnvironment.CompilerFlags.Add(CFLAG_AllowRealTypes);
		OutEnvironment.CompilerFlags.Add(CFLAG_HLSL2021);
	}
};

IMPLEMENT_GLOBAL_SHADER(FTSRHistoryBlendTestCS, "/Engine/Private/TemporalSuperResolution/TSRHistoryBlendTest.usf", "MainCS", SF_Compute);

class FHistoryBlendTestBase : public FAutomationTestBase
{
public:
	using FAutomationTestBase::FAutomationTestBase;

	virtual bool CanRunInEnvironment(const FString& TestParams, FString* OutReason, bool* OutWarn) const override
	{
		if (SupportsFP16History(GMaxRHIShaderPlatform) &&
			(GRHIGlobals.SupportsNative16BitOps || FDataDrivenShaderPlatformInfo::GetSupportsRealTypes(GMaxRHIShaderPlatform) == ERHIFeatureSupport::RuntimeGuaranteed))
		{
			return true;
		}

		if (OutReason)
		{
			*OutReason = TEXT("This test requires TSR with native FP16 support.");
		}
		if (OutWarn)
		{
			*OutWarn = false;
		}
		return false;
	}
};

} // namespace UE::Renderer::Private::TSRHistoryBlendTest

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FTSRHistoryBlendPrecisionTest, UE::Renderer::Private::TSRHistoryBlendTest::FHistoryBlendTestBase,
	"System.Renderer.TSR.HistoryBlendPrecision", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FTSRHistoryBlendPrecisionTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::TSRHistoryBlendTest;

	// The first three products round to zero in FP16 even though their inputs are normal.
	// W must round to 0.5 on input so the test also detects a silent switch to FP32 inputs.
	const FVector4f Weights(1.0f / 16384, 1.0f / 16384, 1.0f / 8192, 0.5f + 1.0f / 8192);
	const FVector4f ToneWeights(1.0f / 4096, 1.0f / 16384, 1.0f / 16384, 0.25f);
	TOptional<FVector4f> Result;

	ENQUEUE_RENDER_COMMAND(TSRHistoryBlendPrecision)(
		[Weights, ToneWeights, &Result](FRHICommandListImmediate& RHICmdList)
		{
			TOptionalShaderMapRef<FTSRHistoryBlendTestCS> Shader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
			if (!Shader.IsValid())
			{
				return;
			}

			FRHIGPUBufferReadback Readback(TEXT("TSR.HistoryBlendWeights"));
			FRDGBuilder GraphBuilder(RHICmdList);
			FRDGBufferDesc Desc = FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), 1);
			Desc.Usage |= EBufferUsageFlags::SourceCopy;
			FRDGBufferRef Output = GraphBuilder.CreateBuffer(Desc, TEXT("TSR.HistoryBlendWeights"));

			auto* PassParameters = GraphBuilder.AllocParameters<FTSRHistoryBlendTestCS::FParameters>();
			PassParameters->Weights = Weights;
			PassParameters->ToneWeights = ToneWeights;
			PassParameters->OutputWeights = GraphBuilder.CreateUAV(FRDGBufferUAVDesc(Output));
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TSRHistoryBlendPrecision"), Shader, PassParameters, FIntVector(1, 1, 1));
			AddEnqueueCopyPass(GraphBuilder, &Readback, Output, sizeof(FVector4f));
			GraphBuilder.Execute();
			RHICmdList.SubmitAndBlockUntilGPUIdle();

			if (const void* Data = Readback.Lock(sizeof(FVector4f)))
			{
				FMemory::Memcpy(&Result.Emplace(), Data, sizeof(FVector4f));
				Readback.Unlock();
			}
		});
	FlushRenderingCommands();

	UTEST_TRUE(TEXT("The FP16 shader was available and returned blend weights"), Result.IsSet());

	// These powers of two are exact in FP32. The default float tolerance would accept zero.
	const TCHAR* Labels[] = { TEXT("Previous history X"), TEXT("Previous history Y"), TEXT("Filtered input X"), TEXT("Filtered input Y") };
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const float Expected = Index == 3 ? 0.125f : Weights[Index] * ToneWeights[Index];
		const float Actual = Result.GetValue()[Index];
		if (Actual != Expected)
		{
			AddError(FString::Printf(TEXT("%s expected %g, got %g"), Labels[Index], Expected, Actual));
		}
	}

	return !HasAnyErrors();
}

#endif // WITH_DEV_AUTOMATION_TESTS
