// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Brushes/SlateColorBrush.h"
#include "Components/NativeWidgetHost.h"
#include "Components/RetainerBox.h"
#include "CoreGlobals.h"
#include "Engine/TextureRenderTarget2D.h"
#include "HAL/IConsoleManager.h"
#include "Input/HittestGrid.h"
#include "Misc/Optional.h"
#include "Misc/ScopedCVar.h"
#include "RHIGlobals.h"
#include "Rendering/DrawElements.h"
#include "RenderingThread.h"
#include "Slate/SRetainerWidget.h"
#include "Slate/WidgetRenderer.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SVirtualWindow.h"
#include "../../Components/Tests/UMGComponentTestHelpers.h"

// Tests for the phase based rendering of SRetainerWidget and URetainerBox: the retained content is painted again on the frames
// where GFrameCounter % PhaseCount == Phase, and a single phase (including an invalid phase count clamped to 1) paints every frame.
// The retainer is drawn offscreen with FWidgetRenderer once per simulated frame, and a leaf widget inside it counts its paints:
// it is only painted when the retainer renders its content again, otherwise the retained texture is reused.

namespace UE::UMG::Private::RetainerWidgetTests
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;
	constexpr const TCHAR* DeferRetainedRenderingCVarName = TEXT("Slate.DeferRetainedRenderingRenderThread");

	/** Counts how many times it is painted. */
	class SPaintCounter : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SPaintCounter) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
		}

		int32 GetNumPaints() const
		{
			return NumPaints;
		}

		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
		{
			++NumPaints;
			static const FSlateColorBrush WhiteBrush(FLinearColor::White);
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), &WhiteBrush);
			return LayerId;
		}

		virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override
		{
			return FVector2D(32.0, 32.0);
		}

	private:
		mutable int32 NumPaints = 0;
	};

	using UE::UMG::Private::ComponentTestHelpers::FRetainerBoxAccess;

	/**
	 * Draws Content in one virtual window once per simulated frame, from a frame that is a multiple of every phase count used here,
	 * and returns the frame offsets (0 = first frame) on which the counter was painted. GFrameCounter is restored afterwards.
	 */
	TArray<int32> DrawFramesAndCollectPaintedFrames(const TSharedRef<SWidget>& Content, const SPaintCounter& Counter, int32 NumFrames)
	{
		const FVector2D DrawSize(64.0, 64.0);
		TStrongObjectPtr<UTextureRenderTarget2D> RenderTarget(FWidgetRenderer::CreateTargetFor(DrawSize, TF_Bilinear, false));
		FWidgetRenderer WidgetRenderer(/*bUseGammaCorrection*/ false, /*bInClearTarget*/ true);
		FHittestGrid HitTestGrid;
		TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(DrawSize);
		Window->SetContent(Content);

		// iOS and Android defer retained rendering by default: the retainer's draw buffer is only released when the application draws its windows,
		// which this loop never does, so the retainer would run out of draw buffers after a few renders and block forever.
		// Only override a value that is not already 0: a 0 set from the console would reject the lower priority write with a warning.
		TOptional<FScopedCVar<int32>> ImmediateRetainedRendering;
		const IConsoleVariable* DeferredRenderingCVar = IConsoleManager::Get().FindConsoleVariable(DeferRetainedRenderingCVarName);
		if (DeferredRenderingCVar && DeferredRenderingCVar->GetInt() != 0)
		{
			ImmediateRetainedRendering.Emplace(DeferRetainedRenderingCVarName, 0, TEXT("SRetainerWidgetTests"));
		}

		const uint64 SavedFrameCounter = GFrameCounter;
		// Far from the real frame counter, so no frame matches one the retainer already rendered on.
		const uint64 FirstFrame = ((SavedFrameCounter / 60) + 1000) * 60;

		TArray<int32> PaintedFrames;
		for (int32 FrameOffset = 0; FrameOffset < NumFrames; ++FrameOffset)
		{
			GFrameCounter = FirstFrame + FrameOffset;
			const int32 NumPaintsBefore = Counter.GetNumPaints();
			WidgetRenderer.DrawWindow(RenderTarget.Get(), HitTestGrid, Window, /*Scale*/ 1.0f, DrawSize, /*DeltaTime*/ 0.0f);
			FlushRenderingCommands();
			if (Counter.GetNumPaints() != NumPaintsBefore)
			{
				PaintedFrames.Add(FrameOffset);
			}
		}

		GFrameCounter = SavedFrameCounter;
		return PaintedFrames;
	}

	FString FramesToString(const TArray<int32>& Frames)
	{
		return FString::JoinBy(Frames, TEXT(", "), [](int32 Frame) { return FString::FromInt(Frame); });
	}

	/** The phase tests need a renderer and retained rendering (Slate.EnableRetainedRendering). */
	bool CanRunRenderingTest(FAutomationTestBase& Test)
	{
		if (GUsingNullRHI)
		{
			Test.AddInfo(TEXT("Skipped: the retainer needs a real RHI to render its content."));
			return false;
		}

		IConsoleVariable* RetainedRenderingCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Slate.EnableRetainedRendering"));
		if (RetainedRenderingCVar && RetainedRenderingCVar->GetInt() == 0)
		{
			Test.AddInfo(TEXT("Skipped: Slate.EnableRetainedRendering is 0, so the retainer paints its content directly."));
			return false;
		}

		// A value set from the console outranks the temporary override in DrawFramesAndCollectPaintedFrames.
		IConsoleVariable* DeferredRenderingCVar = IConsoleManager::Get().FindConsoleVariable(DeferRetainedRenderingCVarName);
		if (DeferredRenderingCVar && DeferredRenderingCVar->GetInt() != 0 && (DeferredRenderingCVar->GetFlags() & ECVF_SetByMask) > ECVF_SetByTemp)
		{
			Test.AddError(TEXT("Slate.DeferRetainedRenderingRenderThread is set from the console and cannot be turned off for the test: "
				"the deferred draw buffers would never be released, as the test does not draw the application windows."));
			return false;
		}
		return true;
	}

	/** Builds a URetainerBox around the counter through a native widget host. */
	TStrongObjectPtr<URetainerBox> MakeRetainerBox(const TSharedRef<SPaintCounter>& Counter)
	{
		TStrongObjectPtr<URetainerBox> RetainerBox(NewObject<URetainerBox>(GetTransientPackage()));
		UNativeWidgetHost* Host = NewObject<UNativeWidgetHost>(RetainerBox.Get());
		Host->SetContent(Counter);
		RetainerBox->SetContent(Host);
		return RetainerBox;
	}
}

// With a valid phase, the content is painted on the first frame (render requested at construction) and then only on its phase.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRetainerWidgetPhaseRenderingRendersOnItsPhaseTest, "System.Engine.UMG.Slate.RetainerWidget.PhaseRendering.RendersOnItsPhase", UE::UMG::Private::RetainerWidgetTests::TestFlags)
bool FRetainerWidgetPhaseRenderingRendersOnItsPhaseTest::RunTest(const FString& Parameters)
{
	using namespace UE::UMG::Private::RetainerWidgetTests;
	if (!CanRunRenderingTest(*this))
	{
		return true;
	}

	TSharedRef<SPaintCounter> Counter = SNew(SPaintCounter);
	TSharedRef<SRetainerWidget> Retainer = SNew(SRetainerWidget)
		.RenderOnPhase(true)
		.RenderOnInvalidation(false)
		.Phase(1)
		.PhaseCount(3)
		[
			Counter
		];

	const TArray<int32> PaintedFrames = DrawFramesAndCollectPaintedFrames(Retainer, *Counter, 9);
	const TArray<int32> ExpectedFrames = { 0, 1, 4, 7 };
	TestTrue(FString::Printf(TEXT("Painted on frames [%s], expected [%s]"), *FramesToString(PaintedFrames), *FramesToString(ExpectedFrames)), PaintedFrames == ExpectedFrames);
	return true;
}

// Without phase rendering or invalidation rendering, the content is only painted once and then reused.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRetainerWidgetPhaseRenderingDisabledRendersOnceTest, "System.Engine.UMG.Slate.RetainerWidget.PhaseRendering.DisabledRendersOnce", UE::UMG::Private::RetainerWidgetTests::TestFlags)
bool FRetainerWidgetPhaseRenderingDisabledRendersOnceTest::RunTest(const FString& Parameters)
{
	using namespace UE::UMG::Private::RetainerWidgetTests;
	if (!CanRunRenderingTest(*this))
	{
		return true;
	}

	TSharedRef<SPaintCounter> Counter = SNew(SPaintCounter);
	TSharedRef<SRetainerWidget> Retainer = SNew(SRetainerWidget)
		.RenderOnPhase(false)
		.RenderOnInvalidation(false)
		[
			Counter
		];

	const TArray<int32> PaintedFrames = DrawFramesAndCollectPaintedFrames(Retainer, *Counter, 6);
	const TArray<int32> ExpectedFrames = { 0 };
	TestTrue(FString::Printf(TEXT("Painted on frames [%s], expected [%s]"), *FramesToString(PaintedFrames), *FramesToString(ExpectedFrames)), PaintedFrames == ExpectedFrames);
	return true;
}

// An invalid phase count is clamped to a single phase, which renders on phase 0, so on every frame.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRetainerWidgetPhaseRenderingInvalidPhaseCountTest, "System.Engine.UMG.Slate.RetainerWidget.PhaseRendering.InvalidPhaseCountRendersEveryFrame", UE::UMG::Private::RetainerWidgetTests::TestFlags)
bool FRetainerWidgetPhaseRenderingInvalidPhaseCountTest::RunTest(const FString& Parameters)
{
	using namespace UE::UMG::Private::RetainerWidgetTests;
	if (!CanRunRenderingTest(*this))
	{
		return true;
	}

	TSharedRef<SPaintCounter> Counter = SNew(SPaintCounter);
	TSharedRef<SRetainerWidget> Retainer = SNew(SRetainerWidget)
		.RenderOnPhase(true)
		.RenderOnInvalidation(false)
		.Phase(2)
		.PhaseCount(0)
		[
			Counter
		];

	const TArray<int32> PaintedFrames = DrawFramesAndCollectPaintedFrames(Retainer, *Counter, 5);
	const TArray<int32> ExpectedFrames = { 0, 1, 2, 3, 4 };
	TestTrue(FString::Printf(TEXT("Painted on frames [%s], expected [%s]"), *FramesToString(PaintedFrames), *FramesToString(ExpectedFrames)), PaintedFrames == ExpectedFrames);
	return true;
}

// URetainerBox::InitPhaseCount(0) after InitPhase(1): the clamped single phase must render on phase 0, so on every frame.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRetainerWidgetPhaseRenderingRetainerBoxInitPhaseCountTest, "System.Engine.UMG.Slate.RetainerWidget.PhaseRendering.RetainerBoxInvalidInitPhaseCountRendersEveryFrame", UE::UMG::Private::RetainerWidgetTests::TestFlags)
bool FRetainerWidgetPhaseRenderingRetainerBoxInitPhaseCountTest::RunTest(const FString& Parameters)
{
	using namespace UE::UMG::Private::RetainerWidgetTests;
	if (!CanRunRenderingTest(*this))
	{
		return true;
	}

	TSharedRef<SPaintCounter> Counter = SNew(SPaintCounter);
	TStrongObjectPtr<URetainerBox> RetainerBox = MakeRetainerBox(Counter);
	FRetainerBoxAccess::CallInitPhase(*RetainerBox, 1);
	FRetainerBoxAccess::CallInitPhaseCount(*RetainerBox, 0);

	const TArray<int32> PaintedFrames = DrawFramesAndCollectPaintedFrames(RetainerBox->TakeWidget(), *Counter, 5);
	const TArray<int32> ExpectedFrames = { 0, 1, 2, 3, 4 };
	TestTrue(FString::Printf(TEXT("Painted on frames [%s], expected [%s]"), *FramesToString(PaintedFrames), *FramesToString(ExpectedFrames)), PaintedFrames == ExpectedFrames);

	RetainerBox->ReleaseSlateResources(true);
	return true;
}

// URetainerBox::SetRenderingPhase with a phase count below 1 on a live widget: the clamped single phase renders on every frame.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRetainerWidgetPhaseRenderingRetainerBoxSetRenderingPhaseTest, "System.Engine.UMG.Slate.RetainerWidget.PhaseRendering.RetainerBoxInvalidSetRenderingPhaseRendersEveryFrame", UE::UMG::Private::RetainerWidgetTests::TestFlags)
bool FRetainerWidgetPhaseRenderingRetainerBoxSetRenderingPhaseTest::RunTest(const FString& Parameters)
{
	using namespace UE::UMG::Private::RetainerWidgetTests;
	if (!CanRunRenderingTest(*this))
	{
		return true;
	}

	TSharedRef<SPaintCounter> Counter = SNew(SPaintCounter);
	TStrongObjectPtr<URetainerBox> RetainerBox = MakeRetainerBox(Counter);
	const TSharedRef<SWidget> SlateWidget = RetainerBox->TakeWidget();
	RetainerBox->SetRenderingPhase(2, 0);

	const TArray<int32> PaintedFrames = DrawFramesAndCollectPaintedFrames(SlateWidget, *Counter, 5);
	const TArray<int32> ExpectedFrames = { 0, 1, 2, 3, 4 };
	TestTrue(FString::Printf(TEXT("Painted on frames [%s], expected [%s]"), *FramesToString(PaintedFrames), *FramesToString(ExpectedFrames)), PaintedFrames == ExpectedFrames);

	RetainerBox->ReleaseSlateResources(true);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
