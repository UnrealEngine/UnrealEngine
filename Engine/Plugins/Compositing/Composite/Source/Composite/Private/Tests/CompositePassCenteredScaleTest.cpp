// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"
#include "RenderGraphBuilder.h"
#include "RHI.h"
#include "ScreenPass.h"

#include "Passes/CompositePassCenteredScale.h"
#include "Tests/CompositeTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace UE::Composite::Tests
{

#if WITH_DEV_AUTOMATION_TESTS

// -- Upload/download parameter structs --

BEGIN_SHADER_PARAMETER_STRUCT(FCenteredScaleTestUploadParameters, )
	RDG_TEXTURE_ACCESS(InputTexture, ERHIAccess::CopyDest)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FCenteredScaleTestDownloadParameters, )
	RDG_TEXTURE_ACCESS(OutputTexture, ERHIAccess::CopySrc)
END_SHADER_PARAMETER_STRUCT()

namespace CenteredScale  // unique name prevents symbol collision in unity builds
{

// -- CPU reference --

// Input: horizontal gradient (Red = col/(W-1), G=B=0, A=1).
// Bilinear-sample the output pixel at SampleCol after a centered scale of ScaleX.
// Formula: u_in = (u_out - 0.5)*ScaleX + 0.5, where u_out = (SampleCol+0.5)/W.
// Bilinear on a linear gradient: red = clamp(u_in*W - 0.5, 0, W-1) / (W-1).
static float CenteredScaleExpectedR(float ScaleX, int32 SampleCol, int32 W)
{
	const float UOut = (SampleCol + 0.5f) / W;
	const float UIn  = (UOut - 0.5f) * ScaleX + 0.5f;
	return FMath::Clamp(UIn * W - 0.5f, 0.0f, float(W - 1)) / (W - 1);
}

// -- Test scenarios --

struct FCenteredScaleScenario
{
	const TCHAR* Label;
	FVector2f    ScaleUV;
};

// Input: horizontal gradient (Red = col/(W-1), G=B=0, A=1).
// Sampled at column W/4 - offset from center so the scale factor shifts the sample point.
static const FCenteredScaleScenario GScenarios[] =
{
	{ TEXT("Identity"),       FVector2f(1.0f,  1.0f)  },
	{ TEXT("ZoomIn"),         FVector2f(0.5f,  0.5f)  },
	{ TEXT("ZoomOut"),        FVector2f(2.0f,  2.0f)  },
	{ TEXT("HorizontalOnly"), FVector2f(0.75f, 1.0f)  },
};

}  // namespace CenteredScale

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCompositeCenteredScalePassTest, "Composite.UnitTests.CenteredScalePass",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FCompositeCenteredScalePassTest::RunTest(const FString& Parameter)
{
	using namespace UE::Composite::Private;
	using namespace UE::CompositeCore;
	using namespace CenteredScale;

	const int32 NumScenarios = UE_ARRAY_COUNT(GScenarios);

	TArray<FLinearColor> ResultRDG;
	ResultRDG.SetNumZeroed(NumScenarios);

	TArray<FCenteredScalePassProxy> Proxies;
	Proxies.Reserve(NumScenarios);
	for (int32 i = 0; i < NumScenarios; ++i)
	{
		const FCenteredScaleScenario& S = GScenarios[i];
		FCenteredScalePassProxy Proxy(GetDefaultInputDeclArray());
		Proxy.ScaleUV = S.ScaleUV;
		Proxies.Emplace(MoveTemp(Proxy));
	}

	FCompositeTestView TestView;
	DispatchAndWait(TestView.Get(),
		[&ResultRDG, NumScenarios, Proxies = MoveTemp(Proxies)](FRDGBuilder& GraphBuilder, const FSceneView& View) mutable
		{
			const FIntRect PixelRect(0, 0, GTestViewSize.X, GTestViewSize.Y);

			for (int32 i = 0; i < NumScenarios; ++i)
			{
				const FRDGTextureDesc InputDesc = FRDGTextureDesc::Create2D(
					GTestViewSize, PF_A32B32G32R32F,
					FClearValueBinding::Black, ETextureCreateFlags::None);
				FRDGTextureRef InputTexture = GraphBuilder.CreateTexture(InputDesc, TEXT("CenteredScaleTest.Input"));

				const FRDGTextureDesc OutputDesc = FRDGTextureDesc::Create2D(
					GTestViewSize, PF_A32B32G32R32F,
					FClearValueBinding::Black, ETextureCreateFlags::RenderTargetable);
				FRDGTextureRef OutputTexture = GraphBuilder.CreateTexture(OutputDesc, TEXT("CenteredScaleTest.Output"));

				{
					FCenteredScaleTestUploadParameters* Params = GraphBuilder.AllocParameters<FCenteredScaleTestUploadParameters>();
					Params->InputTexture = InputTexture;

					GraphBuilder.AddPass(
						RDG_EVENT_NAME("CenteredScaleTest.Upload[%d]", i), Params,
						ERDGPassFlags::Readback,
						[Params](FRHICommandListImmediate& RHICmdList)
						{
							uint32 Stride = 0;
							void* Data = RHICmdList.LockTexture2D(Params->InputTexture->GetRHI(), 0, RLM_WriteOnly, Stride, false);
							for (int32 Row = 0; Row < GTestViewSize.Y; ++Row)
							{
								FLinearColor* RowPtr = reinterpret_cast<FLinearColor*>(static_cast<uint8*>(Data) + Row * Stride);
								for (int32 Col = 0; Col < GTestViewSize.X; ++Col)
								{
									RowPtr[Col] = FLinearColor(Col / (GTestViewSize.X - 1.0f), 0.0f, 0.0f, 1.0f);
								}
							}
							RHICmdList.UnlockTexture2D(Params->InputTexture->GetRHI(), 0, false);
						});
				}

				FPassInputArray Inputs;
				{
					FPassInput& In = Inputs.GetArray().AddDefaulted_GetRef();
					In.Texture         = FScreenPassTexture{ InputTexture, PixelRect };
					In.Metadata.Filter = SF_Bilinear;
				}
				Inputs.OverrideOutput = FScreenPassRenderTarget{
					FScreenPassTexture{ OutputTexture, PixelRect }, ERenderTargetLoadAction::ENoAction };

				FPassContext PassContext;
				PassContext.OutputViewRect = PixelRect;

				Proxies[i].Add(GraphBuilder, View, Inputs, PassContext);

				{
					FCenteredScaleTestDownloadParameters* Params = GraphBuilder.AllocParameters<FCenteredScaleTestDownloadParameters>();
					Params->OutputTexture = OutputTexture;

					FLinearColor* ResultPtr = &ResultRDG[i];
					GraphBuilder.AddPass(
						RDG_EVENT_NAME("CenteredScaleTest.Download[%d]", i), Params,
						ERDGPassFlags::Readback,
						[ResultPtr, Params](FRHICommandListImmediate& RHICmdList)
						{
							uint32 Stride = 0;
							const void* Data = RHICmdList.LockTexture2D(Params->OutputTexture->GetRHI(), 0, RLM_ReadOnly, Stride, false);
							const FLinearColor* RowPtr = reinterpret_cast<const FLinearColor*>(
								static_cast<const uint8*>(Data) + (GTestViewSize.Y / 2) * Stride);
							FMemory::Memcpy(ResultPtr, &RowPtr[GTestViewSize.X / 4], sizeof(FLinearColor));
							RHICmdList.UnlockTexture2D(Params->OutputTexture->GetRHI(), 0, false);
						});
				}
			}
		});

	constexpr float Tolerance = 1e-4f;
	const int32 SampleCol = GTestViewSize.X / 4;
	for (int32 i = 0; i < NumScenarios; ++i)
	{
		const FCenteredScaleScenario& S  = GScenarios[i];
		const FLinearColor&           Actual = ResultRDG[i];

		UTEST_EQUAL_TOLERANCE(S.Label, Actual.R, CenteredScaleExpectedR(S.ScaleUV.X, SampleCol, GTestViewSize.X), Tolerance);
		UTEST_EQUAL_TOLERANCE(S.Label, Actual.G, 0.0f, Tolerance);
		UTEST_EQUAL_TOLERANCE(S.Label, Actual.B, 0.0f, Tolerance);
		UTEST_EQUAL_TOLERANCE(S.Label, Actual.A, 1.0f, Tolerance);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

} // namespace UE::Composite::Tests
