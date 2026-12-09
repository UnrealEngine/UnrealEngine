// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHI.h"
#include "RHIGPUReadback.h"
#include "ScreenPass.h"
#include "Templates/UniquePtr.h"

#include "Passes/CompositePassRenderTargetExtraction.h"
#include "Passes/CompositePassMasking.h"
#include "Tests/CompositeTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace UE::Composite::Tests
{

#if WITH_DEV_AUTOMATION_TESTS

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
		bool         bStripes = false;
		bool         bRows = false;
		float        ExpectedGreen = 0.0f;
		ESamplerFilter Filter = SF_Bilinear;
	};

	// Input: horizontal gradient (R = col/(W-1), G=B=0, A=InputAlpha). The center column samples R ~= 0.5.
	// sRGB scenario expects sRGBToLinear(~0.5) ~= 0.214.
	static const FScenario GScenarios[] =
	{
		{ TEXT("AlphaPassThrough"),   0.25f, false, 0, GTestViewSize,                                       0.5f,   0.25f },
		{ TEXT("AlphaNormalized"),    0.25f, true,  0, GTestViewSize,                                       0.5f,   0.75f },
		{ TEXT("DownscalePassAlpha"), 1.0f,  false, 0, FIntPoint(GTestViewSize.X / 2, GTestViewSize.Y / 2), 0.5f,   1.0f  },
		{ TEXT("sRGBDecodeToLinear"), 1.0f,  false, 2, GTestViewSize,                                       0.214f, 1.0f  },
		{ TEXT("GammaResizeX"), 0.25f, true, 1, FIntPoint(32, 32), 0.3205284f, 0.75f, true, false, -0.3205284f },
		{ TEXT("GammaResizeY"), 0.25f, true, 1, FIntPoint(64, 16), 0.3205284f, 0.75f, true, true, -0.3205284f },
		{ TEXT("GammaResizeXY"), 0.25f, false, 1, FIntPoint(32, 16), 0.3205284f, 0.25f, true, false, -0.3205284f },
		{ TEXT("sRGBResizeX"), 1.0f, false, 2, FIntPoint(32, 32), 0.3184661f, 1.0f, true },
		{ TEXT("GammaPointResize"), 1.0f, false, 1, FIntPoint(48, 16), 0.0289912f, 1.0f, true, false, -0.0289912f, SF_Point },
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
	ResultRDG.SetNumZeroed(NumScenarios * 2);

	TArray<TUniquePtr<FRHIGPUTextureReadback>> Readbacks;

	FCompositeTestView TestView;
	DispatchAndWait(TestView.Get(),
		[&Readbacks, NumScenarios](FRDGBuilder& GraphBuilder, const FSceneView& View)
		{
			const FIntRect InputRect(FIntPoint(2, 3), GTestViewSize + FIntPoint(2, 3));
			const FIntPoint InputExtent = GTestViewSize + FIntPoint(4, 6);

			for (int32 i = 0; i < NumScenarios * 2; ++i)
			{
				const FScenario& S = GScenarios[i % NumScenarios];

				const FRDGTextureDesc InputDesc = FRDGTextureDesc::Create2D(
					InputExtent, PF_A32B32G32R32F, FClearValueBinding::Black, ETextureCreateFlags::None);
				FRDGTextureRef InputTexture = GraphBuilder.CreateTexture(InputDesc, TEXT("RTExtractTest.Input"));

				const FRDGTextureDesc OutputDesc = FRDGTextureDesc::Create2D(
					S.OutputSize, PF_A32B32G32R32F, FClearValueBinding::Black, ETextureCreateFlags::RenderTargetable);
				FRDGTextureRef OutputTexture = GraphBuilder.CreateTexture(OutputDesc, TEXT("RTExtractTest.Output"));

				{
					const float Alpha = S.InputAlpha;
					const bool bStripes = S.bStripes;
					const bool bRows = S.bRows;

					UploadPixels(GraphBuilder, InputTexture,
						[Alpha, bStripes, bRows, InputRect](int32 Row, int32 Col)
						{
							const int32 X = Col - InputRect.Min.X;
							const int32 Y = Row - InputRect.Min.Y;
							const float Red = bStripes
								? (((bRows ? Y : X) & 1) ? 0.8f : 0.2f)
								: X / (GTestViewSize.X - 1.0f);

							return InputRect.Contains(FIntPoint(Col, Row))
								? FLinearColor(Red, bStripes ? -Red : 0.0f, 0.0f, Alpha)
								: FLinearColor(100.0f, 100.0f, 100.0f, 100.0f);
						}, TEXT("RTExtractTest"));
				}

				FScreenPassTexture Input(InputTexture, InputRect);
				const FIntRect OutputRect(FIntPoint::ZeroValue, S.OutputSize);
				FScreenPassRenderTarget Output(FScreenPassTexture(OutputTexture, OutputRect), ERenderTargetLoadAction::ENoAction);

				FScreenPassTexture ExtractionInput = Input;
				if (i >= NumScenarios)
				{
					FRDGTextureRef MaskedTexture = GraphBuilder.CreateTexture(OutputDesc, TEXT("RTExtractTest.Masked"));
					FPassInputArray Inputs;
					FPassInput& Main = Inputs.GetInputs().AddDefaulted_GetRef();
					Main.Texture = Input;
					Main.Metadata.Encoding = static_cast<EEncoding>(S.SourceEncoding);
					Main.Metadata.Filter = S.Filter;
					Main.Metadata.bInvertedAlpha = S.bInvertAlpha;

					FPassInput& Mask = Inputs.GetInputs().AddDefaulted_GetRef();
					Mask.Texture = Input;
					Mask.Metadata.Filter = S.Filter;
					Inputs.OverrideOutput = FScreenPassRenderTarget(
						FScreenPassTexture(MaskedTexture, OutputRect), ERenderTargetLoadAction::ENoAction);

					UE::Composite::Private::FMaskingPassProxy Proxy(FPassInputDeclArray{ MakeInternalInput(), MakeInternalInput(1) });
					Proxy.MaskSourceChannel = 3;
					Proxy.bInputIsPremultiplied = false;

					FPassContext PassContext;
					PassContext.OutputViewRect = OutputRect;

					ExtractionInput = Proxy.Add(GraphBuilder, View, Inputs, PassContext).Texture;
				}

				UE::Composite::Private::AddRenderTargetExtractionPass(
					GraphBuilder, View, ExtractionInput, S.Filter,
					S.bInvertAlpha, S.SourceEncoding, FVector2f(2.2f, 1.0f / 2.2f), Output);

				FRHIGPUTextureReadback* Readback = Readbacks.Add_GetRef(MakeUnique<FRHIGPUTextureReadback>(TEXT("RTExtractTest.Download"))).Get();
				AddEnqueueCopyPass(GraphBuilder, Readback, OutputTexture);
			}
		},
		[&ResultRDG, &Readbacks, NumScenarios](FRHICommandListImmediate&)
		{
			for (int32 i = 0; i < Readbacks.Num(); ++i)
			{
				const FIntPoint Size = GScenarios[i % NumScenarios].OutputSize;
				ResultRDG[i] = ReadbackTexel(*Readbacks[i], Size / 2);
			}
		});

	constexpr float Tolerance = 1e-3f;
	for (int32 i = 0; i < NumScenarios * 2; ++i)
	{
		const FScenario&    S      = GScenarios[i % NumScenarios];
		const FLinearColor& Actual = ResultRDG[i];

		// Red is sampled at the center column; tolerance is generous to absorb the gradient step and sRGB-decode curvature.
		const FString Label = FString::Printf(
			TEXT("%s %s"), i >= NumScenarios ? TEXT("Masking+Extraction") : TEXT("Extraction"), S.Label);

		UTEST_EQUAL_TOLERANCE(Label, Actual.R, S.ExpectedR, S.bStripes ? Tolerance : 2.5e-2f);
		UTEST_EQUAL_TOLERANCE(Label, Actual.G, S.SourceEncoding == 2 && S.bStripes ? -0.5f / 12.92f : S.ExpectedGreen, Tolerance);
		UTEST_EQUAL_TOLERANCE(Label, Actual.A, S.ExpectedAlpha * (i >= NumScenarios ? S.InputAlpha : 1.0f), Tolerance);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

} // namespace UE::Composite::Tests
