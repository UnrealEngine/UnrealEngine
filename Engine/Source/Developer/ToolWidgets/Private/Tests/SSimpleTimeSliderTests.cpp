// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SSimpleTimeSlider.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Layout/ArrangedChildren.h"
#include "Layout/Geometry.h"
#include "Layout/WidgetPath.h"
#include "Misc/ScopeExit.h"
#include "SlateGlobals.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SVirtualWindow.h"

namespace UE::ToolWidgets::SimpleTimeSliderTests
{
	class SContentTimeSlider : public SSimpleTimeSlider
	{
	public:
		void SetContent(const TSharedRef<SWidget>& Content)
		{
			ChildSlot[Content];
		}
	};

	class SCountingChild : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SCountingChild) {}
			SLATE_DEFAULT_SLOT(FArguments, Content)
		SLATE_END_ARGS()

		void Construct(const FArguments& Args)
		{
			ChildSlot[Args._Content.Widget];
		}

		virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override
		{
			++MouseDownCount;
			return FReply::Unhandled();
		}

		/** Marks this widget for the slider; its delegate counts presses and replies as configured */
		void Mark(const bool bHandlePress)
		{
			const TSharedRef<FSimpleTimeSliderInputMetaData> Metadata = MakeShared<FSimpleTimeSliderInputMetaData>();
			Metadata->OnMouseButtonDown = FSimpleTimeSliderInputMetaData::FOnMouseButtonDown::CreateSP(this, &SCountingChild::HandleMarkedPress, bHandlePress);
			AddMetadata(Metadata);
		}

		int32 MouseDownCount = 0;
		int32 MarkedPressCount = 0;
		FVector2f MarkedPressSize = FVector2f::ZeroVector;

	private:
		FReply HandleMarkedPress(const FGeometry& Geometry, const FPointerEvent& Event, const bool bHandlePress)
		{
			++MarkedPressCount;
			MarkedPressSize = Geometry.GetLocalSize();
			return bHandlePress ? FReply::Handled() : FReply::Unhandled();
		}
	};
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FSimpleTimeSliderMarkedChildInputTest, "System.SSimpleTimeSlider.MarkedChildInput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FSimpleTimeSliderMarkedChildInputTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	const TCHAR* const Cases[] =
	{
		TEXT("HandledMarkedChild"),
		TEXT("UnhandledMarkedChild"),
		TEXT("UnboundMarkedChild"),
		TEXT("UnmarkedChild"),
		TEXT("InnermostMarkedChildHandles"),
		TEXT("InnermostMarkedChildDeclines"),
	};

	for (const TCHAR* const Case : Cases)
	{
		OutBeautifiedNames.Add(Case);
		OutTestCommands.Add(Case);
	}
}

bool FSimpleTimeSliderMarkedChildInputTest::RunTest(const FString& Parameters)
{
	using namespace UE::ToolWidgets::SimpleTimeSliderTests;
	if (!TestTrue(TEXT("Slate is initialized"), FSlateApplication::IsInitialized()))
	{
		return false;
	}

	const TSharedRef<SCountingChild> Inner = SNew(SCountingChild);
	const TSharedRef<SCountingChild> Outer = SNew(SCountingChild)[Inner];
	const bool bInnermostCase = Parameters.StartsWith(TEXT("InnermostMarkedChild"));
	if (Parameters == TEXT("HandledMarkedChild"))
	{
		Outer->Mark(true);
	}
	else if (Parameters == TEXT("UnhandledMarkedChild"))
	{
		Outer->Mark(false);
	}
	else if (Parameters == TEXT("UnboundMarkedChild"))
	{
		Outer->AddMetadata(MakeShared<FSimpleTimeSliderInputMetaData>());
	}
	else if (bInnermostCase)
	{
		Outer->Mark(true);
		Inner->Mark(Parameters == TEXT("InnermostMarkedChildHandles"));
	}

	int32 ScrubCount = 0;
	const TGuardValue<bool> UseArrangedPaths(GSlateFastWidgetPath, false);
	const TSharedRef<SContentTimeSlider> Slider = SNew(SContentTimeSlider)
		.OnScrubPositionChanged_Lambda([&ScrubCount](double Time, bool bScrubbing)
		{
			++ScrubCount;
		});

	// The padding gives the marked widget a geometry that differs from the slider's
	Slider->SetContent(SNew(SBox).Padding(10.f)[Outer]);
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(200., 30.));
	Window->SetContent(Slider);
	Window->SlatePrepass(1.f);
	FSlateApplication& Application = FSlateApplication::Get();
	Application.RegisterVirtualWindow(Window);
	ON_SCOPE_EXIT
	{
		Application.UnregisterVirtualWindow(Window);
	};

	FArrangedChildren ArrangedWindow(EVisibility::Visible);
	ArrangedWindow.AddWidget(FArrangedWidget(Window, Window->GetWindowGeometryInScreen()));
	FWidgetPath ArrangedPath(Window, ArrangedWindow);
	if (!TestTrue(TEXT("The arranged hierarchy reaches the innermost child"), ArrangedPath.ExtendPathTo(FWidgetMatcher(Inner))))
	{
		return false;
	}

	const TOptional<FArrangedWidget> ArrangedOuter = ArrangedPath.FindArrangedWidget(Outer);
	const TOptional<FArrangedWidget> ArrangedSlider = ArrangedPath.FindArrangedWidget(Slider);
	if (!TestTrue(TEXT("The arranged hierarchy contains the slider and the outer child"), ArrangedOuter.IsSet() && ArrangedSlider.IsSet()))
	{
		return false;
	}

	const FVector2f OuterSize = ArrangedOuter->Geometry.GetLocalSize();
	TestFalse(TEXT("The outer child and the slider have different sizes"), OuterSize.Equals(ArrangedSlider->Geometry.GetLocalSize()));
	TArray<FWidgetAndPointer> WidgetsAndPointers;
	for (int32 WidgetIndex = 0; WidgetIndex < ArrangedPath.Widgets.Num(); ++WidgetIndex)
	{
		WidgetsAndPointers.Emplace(ArrangedPath.Widgets[WidgetIndex]);
	}

	const FWidgetPath WidgetPath(MakeArrayView(WidgetsAndPointers));
	const FKey Button = EKeys::LeftMouseButton;
	const FVector2f CursorPosition(40.f, 15.f);
	const FPointerEvent Pressed(0, CursorPosition, CursorPosition, TSet<FKey>{Button}, Button, 0.f, FModifierKeysState());
	const FReply Reply = Application.RoutePointerDownEvent(WidgetPath, Pressed);
	const bool bSliderCaptured = Reply.GetMouseCaptor() == Slider;
	TestTrue(TEXT("The press is handled"), Reply.IsEventHandled());

	if (Parameters == TEXT("HandledMarkedChild"))
	{
		TestEqual(TEXT("The marked child receives the press once"), Outer->MarkedPressCount, 1);
		TestTrue(TEXT("The marked child receives its own geometry"), Outer->MarkedPressSize.Equals(OuterSize));
		TestEqual(TEXT("A handled press does not scrub"), ScrubCount, 0);
		TestFalse(TEXT("A handled press does not capture the slider"), bSliderCaptured);
		TestEqual(TEXT("A handled press ends the routing"), Inner->MouseDownCount + Outer->MouseDownCount, 0);
	}
	else if (Parameters == TEXT("UnhandledMarkedChild"))
	{
		TestEqual(TEXT("The marked child receives the press once"), Outer->MarkedPressCount, 1);
		TestEqual(TEXT("A declined press scrubs"), ScrubCount, 1);
		TestTrue(TEXT("A declined press captures the slider"), bSliderCaptured);
	}
	else if (Parameters == TEXT("InnermostMarkedChildHandles"))
	{
		TestEqual(TEXT("The innermost marked child receives the press once"), Inner->MarkedPressCount, 1);
		TestEqual(TEXT("An outer marked child does not receive the press"), Outer->MarkedPressCount, 0);
		TestEqual(TEXT("A handled press does not scrub"), ScrubCount, 0);
		TestFalse(TEXT("A handled press does not capture the slider"), bSliderCaptured);
	}
	else if (Parameters == TEXT("InnermostMarkedChildDeclines"))
	{
		TestEqual(TEXT("The innermost marked child receives the press once"), Inner->MarkedPressCount, 1);
		TestEqual(TEXT("A declined press does not reach an outer marked child"), Outer->MarkedPressCount, 0);
		TestEqual(TEXT("A declined press scrubs"), ScrubCount, 1);
		TestTrue(TEXT("A declined press captures the slider"), bSliderCaptured);
	}
	else
	{
		TestEqual(TEXT("A press without a bound marked child scrubs"), ScrubCount, 1);
		TestTrue(TEXT("A press without a bound marked child captures the slider"), bSliderCaptured);
	}

	const FPointerEvent Released(0, CursorPosition, CursorPosition, TSet<FKey>(), Button, 0.f, FModifierKeysState());
	Application.RoutePointerUpEvent(WidgetPath, Released);
	TestFalse(TEXT("The release leaves the slider without capture"), Slider->HasMouseCapture());

	return !HasAnyErrors();
}

#endif // WITH_DEV_AUTOMATION_TESTS
