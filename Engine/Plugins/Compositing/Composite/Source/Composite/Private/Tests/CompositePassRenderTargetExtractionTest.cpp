// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"
#include "RenderGraphBuilder.h"
#include "RHI.h"
#include "ScreenPass.h"

#include "Passes/CompositePassRenderTargetExtraction.h"
#include "Tests/CompositeTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace UE::Composite::Tests
{

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_SHADER_PARAMETER_STRUCT(FRTExtractTestUploadParameters, )
	RDG_TEXTURE_ACCESS(InputTexture, ERHIAccess::CopyDest)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FRTExtractTestDownloadParameters, )
	RDG_TEXTURE_ACCESS(OutputTexture, ERHIAccess::CopySrc)
END_SHADER_PARAMETER_STRUCT()

namespace RTExtract  // unique name prevents symbol collision in unity builds
{
	struct FScenario
	{
		const TCHAR* Label;
		float        InputAlpha;
		bool         bInvertAlpha;
		uint32       SourceEncoding;  // 0 = none/linear, 1 = gamma, 2 = sRGB
		FIntPoint    OutputSize;
		float        ExpectedR;       // Expected linear red at the sampled center pixel (source R ~= 0.5).
		float        ExpectedAlpha;
	};

	// Input: horizontal gradient (R = col/(W-1), G=B=0, A=InputAlpha). The center column samples R ~= 0.5.
	// sRGB scenario expects sRGBToLinear(~0.5) ~= 0.214.
	static const FScenario GScenarios[] =
	{
		{ TEXT("AlphaPassThrough"),   0.25f, false, 0, GTestViewSize,                                       0.5f,   0.25f },
		{ TEXT("AlphaNormalized"),    0.25f, true,  0, GTestViewSize,                                       0.5f,   0.75f },
		{ TEXT("DownscalePassAlpha"), 1.0f,  false, 0, FIntPoint(GTestViewSize.X / 2, GTestViewSize.Y / 2), 0.5f,   1.0f  },
		{ TEXT("sRGBDecodeToLinear"), 1.0f,  false, 2, GTestViewSize,                                       0.214f, 1.0f  },
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCompositeRenderTargetExtractionPassTest, "Composite.UnitTests.RenderTargetExtractionPass",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FCompositeRenderTargetExtractionPassTest::RunTest(const FString& Parameter)
{
	using namespace UE::CompositeCore;
	using namespace RTExtract;

	const int32 NumScenarios = UE_ARRAY_COUNT(GScenarios);

	TArray<FLinearColor> ResultRDG;
	ResultRDG.SetNumZeroed(NumScenarios);

	FCompositeTestView TestView;
	DispatchAndWait(TestView.Get(),
		[&ResultRDG, NumScenarios](FRDGBuilder& GraphBuilder, const FSceneView& View)
		{
			const FIntRect InputRect(0, 0, GTestViewSize.X, GTestViewSize.Y);

			for (int32 i = 0; i < NumScenarios; ++i)
			{
				const FScenario& S = GScenarios[i];

				const FRDGTextureDesc InputDesc = FRDGTextureDesc::Create2D(
					GTestViewSize, PF_A32B32G32R32F, FClearValueBinding::Black, ETextureCreateFlags::None);
				FRDGTextureRef InputTexture = GraphBuilder.CreateTexture(InputDesc, TEXT("RTExtractTest.Input"));

				const FRDGTextureDesc OutputDesc = FRDGTextureDesc::Create2D(
					S.OutputSize, PF_A32B32G32R32F, FClearValueBinding::Black, ETextureCreateFlags::RenderTargetable);
				FRDGTextureRef OutputTexture = GraphBuilder.CreateTexture(OutputDesc, TEXT("RTExtractTest.Output"));

				{
					FRTExtractTestUploadParameters* Params = GraphBuilder.AllocParameters<FRTExtractTestUploadParameters>();
					Params->InputTexture = InputTexture;
					const float Alpha = S.InputAlpha;

					GraphBuilder.AddPass(
						RDG_EVENT_NAME("RTExtractTest.Upload[%d]", i), Params,
						ERDGPassFlags::Copy,
						[Params, Alpha](FRHICommandListImmediate& RHICmdList)
						{
							uint32 Stride = 0;
							void* Data = RHICmdList.LockTexture2D(Params->InputTexture->GetRHI(), 0, RLM_WriteOnly, Stride, false);
							for (int32 Row = 0; Row < GTestViewSize.Y; ++Row)
							{
								FLinearColor* RowPtr = reinterpret_cast<FLinearColor*>(static_cast<uint8*>(Data) + Row * Stride);
								for (int32 Col = 0; Col < GTestViewSize.X; ++Col)
								{
									RowPtr[Col] = FLinearColor(Col / (GTestViewSize.X - 1.0f), 0.0f, 0.0f, Alpha);
								}
							}
							RHICmdList.UnlockTexture2D(Params->InputTexture->GetRHI(), 0, false);
						});
				}

				FScreenPassTexture Input(InputTexture, InputRect);
				const FIntRect OutputRect(FIntPoint::ZeroValue, S.OutputSize);
				FScreenPassRenderTarget Output(FScreenPassTexture(OutputTexture, OutputRect), ERenderTargetLoadAction::ENoAction);

				UE::Composite::Private::AddRenderTargetExtractionPass(
					GraphBuilder, View, Input, TStaticSamplerState<SF_Bilinear>::GetRHI(),
					S.bInvertAlpha, S.SourceEncoding, FVector2f(2.2f, 1.0f / 2.2f), Output);

				{
					FRTExtractTestDownloadParameters* Params = GraphBuilder.AllocParameters<FRTExtractTestDownloadParameters>();
					Params->OutputTexture = OutputTexture;
					FLinearColor* ResultPtr = &ResultRDG[i];
					const FIntPoint Size = S.OutputSize;

					GraphBuilder.AddPass(
						RDG_EVENT_NAME("RTExtractTest.Download[%d]", i), Params,
						ERDGPassFlags::Readback,
						[ResultPtr, Params, Size](FRHICommandListImmediate& RHICmdList)
						{
							uint32 Stride = 0;
							const void* Data = RHICmdList.LockTexture2D(Params->OutputTexture->GetRHI(), 0, RLM_ReadOnly, Stride, false);
							const FLinearColor* RowPtr = reinterpret_cast<const FLinearColor*>(static_cast<const uint8*>(Data) + (Size.Y / 2) * Stride);
							FMemory::Memcpy(ResultPtr, &RowPtr[Size.X / 2], sizeof(FLinearColor));
							RHICmdList.UnlockTexture2D(Params->OutputTexture->GetRHI(), 0, false);
						});
				}
			}
		});

	constexpr float Tolerance = 1e-3f;
	for (int32 i = 0; i < NumScenarios; ++i)
	{
		const FScenario&    S      = GScenarios[i];
		const FLinearColor& Actual = ResultRDG[i];

		// Red is sampled at the center column; tolerance is generous to absorb the gradient step and sRGB-decode curvature.
		UTEST_EQUAL_TOLERANCE(S.Label, Actual.R, S.ExpectedR, 2.5e-2f);
		UTEST_EQUAL_TOLERANCE(S.Label, Actual.G, 0.0f, Tolerance);
		UTEST_EQUAL_TOLERANCE(S.Label, Actual.A, S.ExpectedAlpha, Tolerance);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

} // namespace UE::Composite::Tests
