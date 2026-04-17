// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHI.h"
#include "RHIGPUReadback.h"
#include "ScreenPass.h"

#include "Passes/CompositePassDilation.h"
#include "Tests/CompositeTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace UE::Composite::Tests
{

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_SHADER_PARAMETER_STRUCT(FDilationTestUploadParameters, )
	RDG_TEXTURE_ACCESS(InputTexture, ERHIAccess::CopyDest)
END_SHADER_PARAMETER_STRUCT()

namespace Dilation  // unique name prevents symbol collision in unity builds
{
using namespace UE::Composite::Private;
using namespace UE::CompositeCore;

// Fill a texture with vertical strips: left half = opaque red, right half = transparent black.
// bInvertedAlpha=true  (UE convention): opaque=A=0, transparent=A=1.
// bInvertedAlpha=false (standard):      opaque=A=1, transparent=A=0.
void UploadVerticalStrip(FRDGBuilder& GraphBuilder, FRDGTextureRef Tex, bool bInvertedAlpha, const TCHAR* PassName)
{
	const int32 HalfWidth        = GTestViewSize.X / 2;
	const float OpaqueAlpha      = bInvertedAlpha ? 0.0f : 1.0f;
	const float TransparentAlpha = 1.0f - OpaqueAlpha;

	// Build pixel data on the CPU before the pass. UpdateTexture2D handles the staging
	// buffer internally; LockTexture2D is not safe on RDG textures without CPU-writable flags.
	TArray<FLinearColor> PixelData;
	PixelData.SetNumUninitialized(GTestViewSize.X * GTestViewSize.Y);
	for (int32 Row = 0; Row < GTestViewSize.Y; ++Row)
	{
		for (int32 Col = 0; Col < GTestViewSize.X; ++Col)
		{
			PixelData[Row * GTestViewSize.X + Col] = (Col < HalfWidth)
				? FLinearColor(1.0f, 0.0f, 0.0f, OpaqueAlpha)
				: FLinearColor(0.0f, 0.0f, 0.0f, TransparentAlpha);
		}
	}

	FDilationTestUploadParameters* Params = GraphBuilder.AllocParameters<FDilationTestUploadParameters>();
	Params->InputTexture = Tex;

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("DilationTest.Upload(%s)", PassName), Params,
		ERDGPassFlags::Copy | ERDGPassFlags::NeverCull,
		[Params, PixelData = MoveTemp(PixelData)](FRHICommandListImmediate& RHICmdList)
		{
			const uint32 SrcPitch = GTestViewSize.X * sizeof(FLinearColor);
			RHICmdList.UpdateTexture2D(
				Params->InputTexture->GetRHI(),
				0,
				FUpdateTextureRegion2D(0, 0, 0, 0, GTestViewSize.X, GTestViewSize.Y),
				SrcPitch,
				reinterpret_cast<const uint8*>(PixelData.GetData())
			);
		});
}

// Create textures, upload the vertical strip, run the proxy, and schedule a GPU readback.
// Readback must be locked AFTER GraphBuilder.Execute() + BlockUntilGPUIdle() - use the
// PostWork callback of DispatchAndWait.
void RunAndSample(
	FRDGBuilder& GraphBuilder, const FSceneView& View,
	FCompositePassDilationProxy& Proxy, bool bInvertedAlpha,
	FRHIGPUTextureReadback& Readback, const TCHAR* Tag)
{
	const FIntRect PixelRect(0, 0, GTestViewSize.X, GTestViewSize.Y);

	const FRDGTextureDesc InputDesc = FRDGTextureDesc::Create2D(
		GTestViewSize, PF_A32B32G32R32F, FClearValueBinding::Black, ETextureCreateFlags::ShaderResource);
	const FRDGTextureDesc OutputDesc = FRDGTextureDesc::Create2D(
		GTestViewSize, PF_A32B32G32R32F, FClearValueBinding::Black,
		ETextureCreateFlags::RenderTargetable | ETextureCreateFlags::UAV);

	FRDGTextureRef InputTex  = GraphBuilder.CreateTexture(InputDesc,  *FString::Printf(TEXT("%s.Input"),  Tag));
	FRDGTextureRef OutputTex = GraphBuilder.CreateTexture(OutputDesc, *FString::Printf(TEXT("%s.Output"), Tag));
	UploadVerticalStrip(GraphBuilder, InputTex, bInvertedAlpha, Tag);

	FPassInputArray Inputs;
	FPassInput& In = Inputs.GetInputs().AddDefaulted_GetRef();
	In.Texture              = FScreenPassTexture{ InputTex, PixelRect };
	In.Metadata.Filter      = SF_Point;
	In.Metadata.bInvertedAlpha = bInvertedAlpha;
	Inputs.OverrideOutput = FScreenPassRenderTarget{
		FScreenPassTexture{ OutputTex, PixelRect }, ERenderTargetLoadAction::ENoAction };

	FPassContext PassContext;
	PassContext.OutputViewRect = PixelRect;
	Proxy.Add(GraphBuilder, View, Inputs, PassContext);

	// Schedule the GPU→staging copy. The actual readback data is only valid after
	// GraphBuilder.Execute() + BlockUntilGPUIdle() - call Readback.Lock() in PostWork.
	AddEnqueueCopyPass(GraphBuilder, &Readback, OutputTex);
}

// Extract pixels at the given columns from the center row of a readback.
// Must be called after BlockUntilGPUIdle() (i.e., from DispatchAndWait's PostWork callback).
void ExtractColumns(FRHIGPUTextureReadback& Readback, const TArray<int32>& Cols, FLinearColor* Out)
{
	const int32 CenterRow = GTestViewSize.Y / 2;
	int32 RowPitchInPixels = 0;
	const FLinearColor* Pixels = static_cast<const FLinearColor*>(Readback.Lock(RowPitchInPixels));
	checkf(Pixels != nullptr, TEXT("GPU readback Lock() returned null — staging texture may not have been enqueued or a GPU error occurred"));
	for (int32 i = 0; i < Cols.Num(); ++i)
	{
		Out[i] = Pixels[CenterRow * RowPitchInPixels + Cols[i]];
	}
	Readback.Unlock();
}

}  // namespace Dilation

// ============================================================================
// Test 1: Size=1 - dilation expands by 1 pixel, erosion shrinks by 1 pixel
// ============================================================================
//
// Input: cols 0..31 = opaque red (A=0), cols 32..63 = transparent black (A=1).
//
// Dilation (Size=1): only the first transparent column (32) becomes opaque.
//   col 30: A=0 (opaque, far from boundary)
//   col 31: A=0 (boundary opaque - unchanged)
//   col 32: A=0 (first transparent, dilated by left neighbor)
//   col 33: A=1 (still transparent - onestep beyond dilation reach)
//
// Erosion (Size=1): only the last opaque column (31) becomes transparent.
//   col 30: A=0 (opaque, one step in from boundary)
//   col 31: A=1 (boundary opaque - eroded by right transparent neighbor)
//   col 32: A=1 (transparent - unchanged)
//   col 33: A=1 (transparent - unchanged)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCompositeDilationPassTest, "Composite.UnitTests.DilationPass",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FCompositeDilationPassTest::RunTest(const FString& Parameter)
{
	using namespace Dilation;

	TArray<FLinearColor> Results;
	Results.SetNumZeroed(8);

	FCompositePassDilationProxy DilateProxy(GetDefaultInputDeclArray());
	DilateProxy.Size   = 1;
	DilateProxy.bErode = false;

	FCompositePassDilationProxy ErodeProxy(GetDefaultInputDeclArray());
	ErodeProxy.Size   = 1;
	ErodeProxy.bErode = true;

	FRHIGPUTextureReadback DilateRB(TEXT("DilateS1")), ErodeRB(TEXT("ErodeS1"));

	FCompositeTestView TestView;
	DispatchAndWait(TestView.Get(),
		[&, DProxy = MoveTemp(DilateProxy), EProxy = MoveTemp(ErodeProxy)]
		(FRDGBuilder& GraphBuilder, const FSceneView& View) mutable
		{
			RunAndSample(GraphBuilder, View, DProxy, true, DilateRB, TEXT("DilateS1"));
			RunAndSample(GraphBuilder, View, EProxy, true, ErodeRB,  TEXT("ErodeS1"));
		},
		[&](FRHICommandListImmediate&)
		{
			ExtractColumns(DilateRB, {30, 31, 32, 33}, &Results[0]);
			ExtractColumns(ErodeRB,  {30, 31, 32, 33}, &Results[4]);
		});

	constexpr float Tol = 1e-3f;

	// Dilation Size=1
	UTEST_TRUE("Dilate S1 col30: stays opaque",       Results[0].A < Tol);
	UTEST_TRUE("Dilate S1 col31: stays opaque",       Results[1].A < Tol);
	UTEST_TRUE("Dilate S1 col32: becomes opaque",     Results[2].A < Tol);
	UTEST_TRUE("Dilate S1 col33: stays transparent",  Results[3].A > 1.0f - Tol);

	// Erosion Size=1
	UTEST_TRUE("Erode S1 col30: stays opaque",        Results[4].A < Tol);
	UTEST_TRUE("Erode S1 col31: becomes transparent", Results[5].A > 1.0f - Tol);
	UTEST_TRUE("Erode S1 col32: stays transparent",   Results[6].A > 1.0f - Tol);
	UTEST_TRUE("Erode S1 col33: stays transparent",   Results[7].A > 1.0f - Tol);

	return true;
}

// ============================================================================
// Test 2: Size=4 - dilation expands by 4 pixels, erosion shrinks by 4 pixels
// ============================================================================
//
// Same input layout. Size=4 is dispatched as 2 × DILATION_SIZE=2 passes (greedy dispatch),
// covering 4 pixels total across 2 GPU iterations (Input → PingPong[0] → Output).
//
// Dilation (Size=4): transparent columns 32–35 become opaque.
//   col 30: A=0 (unchanged)
//   col 32: A=0 (within reach of iteration 1 - 2-pixel step)
//   col 35: A=0 (within reach of iteration 2 - stresses the full 2-pass chain)
//   col 36: A=1 (still transparent - onebeyond reach)
//
// Erosion (Size=4): opaque columns 31–28 become transparent.
//   col 27: A=0 (unchanged - first pixel beyond erosion reach, survives)
//   col 28: A=1 (within reach of iteration 2 - stresses the full 2-pass chain)
//   col 31: A=1 (within reach of iteration 1 - 2-pixel step)
//   col 32: A=1 (unchanged)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCompositeDilationPassSize4Test, "Composite.UnitTests.DilationPassSize4",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FCompositeDilationPassSize4Test::RunTest(const FString& Parameter)
{
	using namespace Dilation;

	TArray<FLinearColor> Results;
	Results.SetNumZeroed(8);

	FCompositePassDilationProxy DilateProxy(GetDefaultInputDeclArray());
	DilateProxy.Size   = 4;
	DilateProxy.bErode = false;

	FCompositePassDilationProxy ErodeProxy(GetDefaultInputDeclArray());
	ErodeProxy.Size   = 4;
	ErodeProxy.bErode = true;

	FRHIGPUTextureReadback DilateRB(TEXT("DilateS4")), ErodeRB(TEXT("ErodeS4"));

	FCompositeTestView TestView;
	DispatchAndWait(TestView.Get(),
		[&, DProxy = MoveTemp(DilateProxy), EProxy = MoveTemp(ErodeProxy)]
		(FRDGBuilder& GraphBuilder, const FSceneView& View) mutable
		{
			RunAndSample(GraphBuilder, View, DProxy, true, DilateRB, TEXT("DilateS4"));
			RunAndSample(GraphBuilder, View, EProxy, true, ErodeRB,  TEXT("ErodeS4"));
		},
		[&](FRHICommandListImmediate&)
		{
			ExtractColumns(DilateRB, {30, 32, 35, 36}, &Results[0]);
			ExtractColumns(ErodeRB,  {27, 28, 31, 32}, &Results[4]);
		});

	constexpr float Tol = 1e-3f;

	// Dilation Size=4
	UTEST_TRUE("Dilate S4 col30: stays opaque",       Results[0].A < Tol);
	UTEST_TRUE("Dilate S4 col32: becomes opaque",     Results[1].A < Tol);
	UTEST_TRUE("Dilate S4 col35: becomes opaque",     Results[2].A < Tol);
	UTEST_TRUE("Dilate S4 col36: stays transparent",  Results[3].A > 1.0f - Tol);

	// Erosion Size=4
	UTEST_TRUE("Erode S4 col27: stays opaque",        Results[4].A < Tol);
	UTEST_TRUE("Erode S4 col28: becomes transparent", Results[5].A > 1.0f - Tol);
	UTEST_TRUE("Erode S4 col31: becomes transparent", Results[6].A > 1.0f - Tol);
	UTEST_TRUE("Erode S4 col32: stays transparent",   Results[7].A > 1.0f - Tol);

	return true;
}

// ============================================================================
// Test 3: Standard alpha (bInvertedAlpha=false) - Size=1 dilation and erosion
// ============================================================================
//
// Same boundary geometry but standard alpha convention: A=1=opaque, A=0=transparent.
// Assertions are the mirror of Test 1 - opaque pixels have A near 1, transparent near 0.
//
// Dilation (Size=1):
//   col 30: A=1 (opaque, far from boundary)
//   col 31: A=1 (boundary opaque - unchanged)
//   col 32: A=1 (first transparent, dilated by left neighbor)
//   col 33: A=0 (still transparent - onestep beyond dilation reach)
//
// Erosion (Size=1):
//   col 30: A=1 (opaque, one step in from boundary)
//   col 31: A=0 (boundary opaque - eroded by right transparent neighbor)
//   col 32: A=0 (transparent - unchanged)
//   col 33: A=0 (transparent - unchanged)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCompositeDilationPassStdAlphaTest, "Composite.UnitTests.DilationPassStdAlpha",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FCompositeDilationPassStdAlphaTest::RunTest(const FString& Parameter)
{
	using namespace Dilation;

	TArray<FLinearColor> Results;
	Results.SetNumZeroed(8);

	FCompositePassDilationProxy DilateProxy(GetDefaultInputDeclArray());
	DilateProxy.Size   = 1;
	DilateProxy.bErode = false;

	FCompositePassDilationProxy ErodeProxy(GetDefaultInputDeclArray());
	ErodeProxy.Size   = 1;
	ErodeProxy.bErode = true;

	FRHIGPUTextureReadback DilateRB(TEXT("DilateStd")), ErodeRB(TEXT("ErodeStd"));

	FCompositeTestView TestView;
	DispatchAndWait(TestView.Get(),
		[&, DProxy = MoveTemp(DilateProxy), EProxy = MoveTemp(ErodeProxy)]
		(FRDGBuilder& GraphBuilder, const FSceneView& View) mutable
		{
			RunAndSample(GraphBuilder, View, DProxy, false, DilateRB, TEXT("DilateStd"));
			RunAndSample(GraphBuilder, View, EProxy, false, ErodeRB,  TEXT("ErodeStd"));
		},
		[&](FRHICommandListImmediate&)
		{
			ExtractColumns(DilateRB, {30, 31, 32, 33}, &Results[0]);
			ExtractColumns(ErodeRB,  {30, 31, 32, 33}, &Results[4]);
		});

	constexpr float Tol = 1e-3f;

	// Standard alpha: opaque = A > 1-Tol, transparent = A < Tol
	// Dilation Size=1
	UTEST_TRUE("Dilate StdAlpha col30: stays opaque",       Results[0].A > 1.0f - Tol);
	UTEST_TRUE("Dilate StdAlpha col31: stays opaque",       Results[1].A > 1.0f - Tol);
	UTEST_TRUE("Dilate StdAlpha col32: becomes opaque",     Results[2].A > 1.0f - Tol);
	UTEST_TRUE("Dilate StdAlpha col33: stays transparent",  Results[3].A < Tol);

	// Erosion Size=1
	UTEST_TRUE("Erode StdAlpha col30: stays opaque",        Results[4].A > 1.0f - Tol);
	UTEST_TRUE("Erode StdAlpha col31: becomes transparent", Results[5].A < Tol);
	UTEST_TRUE("Erode StdAlpha col32: stays transparent",   Results[6].A < Tol);
	UTEST_TRUE("Erode StdAlpha col33: stays transparent",   Results[7].A < Tol);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

} // namespace UE::Composite::Tests
