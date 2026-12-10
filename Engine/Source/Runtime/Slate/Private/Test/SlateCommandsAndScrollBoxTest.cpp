// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Framework/Commands/InputBindingManager.h"
#include "Framework/Commands/UICommandInfo.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Layout/Children.h"
#include "Layout/Geometry.h"
#include "Styling/AppStyle.h"
#include "Types/SlateAttributeMetaData.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::Slate::Test::CommandsAndScrollBox
{
	// The scroll bar tests need FSlateApplication (SScrollBar::SetState reads its time), so no Server or Commandlet context.
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::EngineFilter;

	/** Overwrites the stack region that the callee frames of the caller used (the dead temporaries of NewCommand). */
	FORCENOINLINE void ClobberStack()
	{
		volatile uint8 Buffer[32 * 1024];
		for (int32 Index = 0; Index < (int32)sizeof(Buffer); ++Index)
		{
			Buffer[Index] = 0xA5;
		}
	}

	FORCENOINLINE FUICommandInfoDecl MakeDecl(const TSharedRef<FBindingContext>& Context)
	{
		return Context->NewCommand(TEXT("SlateTestCommand"), FText::FromString(TEXT("Label")), FText::FromString(TEXT("Description")));
	}

	TSharedPtr<SScrollBar> FindScrollBar(const TSharedRef<SWidget>& Root)
	{
		if (Root->GetType() == FName(TEXT("SScrollBar")))
		{
			return StaticCastSharedRef<SScrollBar>(Root);
		}
		if (FChildren* Children = Root->GetChildren())
		{
			for (int32 Index = 0; Index < Children->Num(); ++Index)
			{
				if (TSharedPtr<SScrollBar> Found = FindScrollBar(Children->GetChildAt(Index)))
				{
					return Found;
				}
			}
		}
		return nullptr;
	}
}

// The declaration returned by FBindingContext::NewCommand keeps its binding context alive after NewCommand returns,
// although NewCommand constructs it from a temporary (AsShared()).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateUICommandInfoDeclNewCommandTest,
	"Slate.Commands.UICommandInfoDecl.NewCommandKeepsItsContext",
	UE::Slate::Test::CommandsAndScrollBox::TestFlags)
bool FSlateUICommandInfoDeclNewCommandTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::CommandsAndScrollBox;

	const FName ContextName(TEXT("SlateTestBindingContext"));
	TSharedRef<FBindingContext> Context = MakeShared<FBindingContext>(ContextName, FText::FromString(TEXT("Test context")), NAME_None,
		FAppStyle::GetAppStyleSetName());

	FUICommandInfoDecl Decl = MakeDecl(Context);
	ClobberStack();
	// The conversion must use the declaration's own context, not the clobbered stack that NewCommand used.
	TSharedPtr<FUICommandInfo> Info = Decl;

	TestTrue(TEXT("The command was created"), Info.IsValid());
	TestTrue(TEXT("The command belongs to the declaring context"), Info.IsValid() && Info->GetBindingContext() == ContextName);
	TestTrue(TEXT("The command was registered in its context"),
		FInputBindingManager::Get().FindCommandInContext(ContextName, TEXT("SlateTestCommand")).IsValid());

	FInputBindingManager::Get().RemoveContextByName(ContextName);
	return true;
}

// SScrollBox::SetOrientation recreates its internal scrollbar with the thickness, drag focus cause,
// user visibility and track-always-visible settings that Construct / the SetScrollBar* setters applied.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateScrollBoxSetOrientationKeepsSettingsTest,
	"Slate.Layout.ScrollBox.SetOrientationKeepsScrollBarSettings",
	UE::Slate::Test::CommandsAndScrollBox::TestFlags)
bool FSlateScrollBoxSetOrientationKeepsSettingsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::CommandsAndScrollBox;

	TSharedRef<SScrollBox> ScrollBox = SNew(SScrollBox)
		.Orientation(Orient_Vertical)
		.ScrollBarThickness(FVector2f(17.f, 17.f))
		.ScrollBarDragFocusCause(EFocusCause::Navigation)
		.ScrollBarVisibility(EVisibility::Hidden)
		+ SScrollBox::Slot()
		[
			SNew(STextBlock).Text(FText::FromString(TEXT("Content")))
		];
	ScrollBox->SetScrollBarTrackAlwaysVisible(false);

	TSharedPtr<SScrollBar> Before = FindScrollBar(ScrollBox);
	if (!TestTrue(TEXT("The scroll box has an internal scrollbar"), Before.IsValid()))
	{
		return false;
	}
	TestTrue(TEXT("The constructed scrollbar has the thickness"), Before->GetThickness().Get(FVector2D::ZeroVector).Equals(FVector2D(17., 17.)));

	ScrollBox->SetOrientation(Orient_Horizontal);

	TSharedPtr<SScrollBar> After = FindScrollBar(ScrollBox);
	if (!TestTrue(TEXT("The scroll box still has an internal scrollbar"), After.IsValid()))
	{
		return false;
	}
	TestTrue(TEXT("SetOrientation created a new scrollbar"), After != Before);
	TestTrue(TEXT("The thickness is kept"), After->GetThickness().Get(FVector2D::ZeroVector).Equals(FVector2D(17., 17.)));
	TestTrue(TEXT("The drag focus cause is kept"), After->GetDragFocusCause() == EFocusCause::Navigation);
	TestTrue(TEXT("The user visibility is kept"), After->GetUserVisibility() == EVisibility::Hidden);
	TestFalse(TEXT("The track-always-visible setting is kept"), After->AlwaysShowScrollbarTrack());
	return true;
}

// SScrollBox::SetOrientation re-applies the settings Construct applied to the recreated internal scrollbar,
// e.g. a ScrollBarAlwaysVisible scrollbar stays always visible after a runtime orientation change.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateScrollBoxSetOrientationKeepsAlwaysVisibleTest,
	"Slate.Layout.ScrollBox.SetOrientationKeepsScrollBarAlwaysVisible",
	UE::Slate::Test::CommandsAndScrollBox::TestFlags)
bool FSlateScrollBoxSetOrientationKeepsAlwaysVisibleTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::CommandsAndScrollBox;

	TSharedRef<SScrollBox> ScrollBox = SNew(SScrollBox)
		.Orientation(Orient_Vertical)
		.ScrollBarAlwaysVisible(true)
		+ SScrollBox::Slot()
		[
			SNew(STextBlock).Text(FText::FromString(TEXT("Content")))
		];

	{
		TSharedPtr<SScrollBar> ScrollBar = FindScrollBar(ScrollBox);
		if (!TestTrue(TEXT("The scroll box has an internal scrollbar"), ScrollBar.IsValid()))
		{
			return false;
		}
		TestTrue(TEXT("The scrollbar is always visible after construction"), ScrollBar->AlwaysShowScrollbar());
	}

	ScrollBox->SetOrientation(Orient_Horizontal);

	{
		TSharedPtr<SScrollBar> ScrollBar = FindScrollBar(ScrollBox);
		if (!TestTrue(TEXT("The scroll box still has an internal scrollbar after SetOrientation"), ScrollBar.IsValid()))
		{
			return false;
		}
		TestTrue(TEXT("The new scrollbar has the new orientation"), ScrollBar->GetOrientation() == Orient_Horizontal);
		TestTrue(TEXT("The scrollbar is still always visible after SetOrientation"), ScrollBar->AlwaysShowScrollbar());
	}

	return true;
}

// After SetOrientation, the scroll box rebinds its scrollbar visibility event. The new scrollbar must start from the old one's state:
// with a full-size thumb, overflowing content would be reported as a scrollbar that is no longer needed until the next Tick.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateScrollBoxSetOrientationKeepsScrollBarStateTest,
	"Slate.Layout.ScrollBox.SetOrientationKeepsScrollBarState",
	UE::Slate::Test::CommandsAndScrollBox::TestFlags)
bool FSlateScrollBoxSetOrientationKeepsScrollBarStateTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::CommandsAndScrollBox;

	TArray<EVisibility> ReportedVisibilities;
	TSharedRef<SScrollBox> ScrollBox = SNew(SScrollBox)
		.Orientation(Orient_Vertical)
		.OnScrollBarVisibilityChanged_Lambda([&ReportedVisibilities](EVisibility NewVisibility) { ReportedVisibilities.Add(NewVisibility); })
		+ SScrollBox::Slot()
		[
			SNew(STextBlock).Text(FText::FromString(TEXT("Content")))
		];

	TSharedPtr<SScrollBar> Before = FindScrollBar(ScrollBox);
	if (!TestTrue(TEXT("The scroll box has an internal scrollbar"), Before.IsValid()))
	{
		return false;
	}
	// What SScrollBox::Tick does when the content overflows: half of it is in view.
	Before->SetState(0.25f, 0.5f);
	FSlateAttributeMetaData::UpdateAllAttributes(*Before, FSlateAttributeMetaData::EInvalidationPermission::AllowInvalidation);
	if (!TestEqual(TEXT("Setup: the scrollbar of overflowing content is visible"), Before->GetVisibility(), EVisibility::Visible))
	{
		return false;
	}

	ReportedVisibilities.Reset();
	ScrollBox->SetOrientation(Orient_Horizontal);
	TSharedPtr<SScrollBar> After = FindScrollBar(ScrollBox);
	if (!TestTrue(TEXT("The scroll box still has an internal scrollbar"), After.IsValid()))
	{
		return false;
	}
	FSlateAttributeMetaData::UpdateAllAttributes(*After, FSlateAttributeMetaData::EInvalidationPermission::AllowInvalidation);

	TestTrue(TEXT("The new scrollbar keeps the thumb size"), FMath::IsNearlyEqual(After->ThumbSizeFraction(), 0.5f));
	TestTrue(TEXT("The new scrollbar keeps the offset"), FMath::IsNearlyEqual(After->DistanceFromTop(), 0.25f));
	TestEqual(TEXT("The scrollbar of overflowing content is still visible"), After->GetVisibility(), EVisibility::Visible);
	TestFalse(TEXT("No listener is told that the scrollbar is collapsed"), ReportedVisibilities.Contains(EVisibility::Collapsed));

	// The check above also passes when nothing is bound: content that now fits must reach the listener through the rebound event.
	After->SetState(0.f, 1.f);
	FSlateAttributeMetaData::UpdateAllAttributes(*After, FSlateAttributeMetaData::EInvalidationPermission::AllowInvalidation);
	TestTrue(TEXT("The rebound visibility event tells the listener that the scrollbar collapses"),
		ReportedVisibilities.Contains(EVisibility::Collapsed));
	return true;
}

// After an animated scroll, SScrollBox::Tick interpolates from the scrollbar's current offset. SetOrientation starts the new scrollbar
// from the old one's offset, a fraction of the old axis: the next Tick must not interpolate from it beyond the new axis's end.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateScrollBoxSetOrientationAfterAnimatedScrollTest,
	"Slate.Layout.ScrollBox.SetOrientationAfterAnimatedScrollStaysInRange",
	UE::Slate::Test::CommandsAndScrollBox::TestFlags)
bool FSlateScrollBoxSetOrientationAfterAnimatedScrollTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::CommandsAndScrollBox;

	// A 100x100 view on 150x500 content: the vertical axis can scroll to 0.8, the horizontal one only to 1/3.
	TSharedRef<SScrollBox> ScrollBox = SNew(SScrollBox)
		.Orientation(Orient_Vertical)
		.AnimateWheelScrolling(true)
		.ConsumeMouseWheel(EConsumeMouseWheel::Always)
		+ SScrollBox::Slot()
		[
			SNew(SBox).WidthOverride(150.f).HeightOverride(500.f)
		];
	const FGeometry Geometry = FGeometry::MakeRoot(FVector2f(100.f, 100.f), FSlateLayoutTransform());
	constexpr float DeltaTime = 1.f / 60.f;
	double CurrentTime = 0.;
	auto TickScrollBox = [&ScrollBox, &Geometry, &CurrentTime, DeltaTime](int32 NumTicks)
	{
		for (int32 Index = 0; Index < NumTicks; ++Index)
		{
			ScrollBox->SlatePrepass(1.f);
			CurrentTime += DeltaTime;
			ScrollBox->Tick(Geometry, CurrentTime, DeltaTime);
		}
	};
	TickScrollBox(1);

	// An animated wheel scroll to the end, until the animation settles.
	const FVector2f WheelPosition(50.f, 50.f);
	const FPointerEvent WheelEvent(0, WheelPosition, WheelPosition, TSet<FKey>(), EKeys::MouseWheelAxis, -1000.f, FModifierKeysState());
	ScrollBox->OnMouseWheel(Geometry, WheelEvent);
	TickScrollBox(300);

	TSharedPtr<SScrollBar> Before = FindScrollBar(ScrollBox);
	if (!TestTrue(TEXT("The scroll box has an internal scrollbar"), Before.IsValid())
		|| !TestTrue(*FString::Printf(TEXT("Setup: the animated scroll reached the end of the vertical axis (offset %f)"), Before->DistanceFromTop()),
			Before->DistanceFromTop() > 0.7f))
	{
		return false;
	}

	ScrollBox->SetOrientation(Orient_Horizontal);
	TickScrollBox(1);

	TSharedPtr<SScrollBar> After = FindScrollBar(ScrollBox);
	if (!TestTrue(TEXT("The scroll box still has an internal scrollbar"), After.IsValid())
		|| !TestTrue(*FString::Printf(TEXT("Setup: the horizontal axis ends before the old offset (thumb size %f)"), After->ThumbSizeFraction()),
			1.f - After->ThumbSizeFraction() < 0.5f))
	{
		return false;
	}
	TestTrue(*FString::Printf(TEXT("The first Tick after SetOrientation stays within the new axis (offset %f, thumb size %f)"),
		After->DistanceFromTop(), After->ThumbSizeFraction()), After->DistanceFromBottom() > -UE_KINDA_SMALL_NUMBER);
	return true;
}

// A click on a track that is not longer than the minimum thumb (35) reports no scroll: (track length - min thumb size) is 0 or negative.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateLayoutScrollBarMinimumTrackTest,
	"Slate.Layout.ScrollBar.ClickOnTrackNotLongerThanMinThumb",
	UE::Slate::Test::CommandsAndScrollBox::TestFlags)
bool FSlateLayoutScrollBarMinimumTrackTest::RunTest(const FString& Parameters)
{
	TArray<float> ReceivedOffsets;
	TSharedRef<SScrollBar> ScrollBar = SNew(SScrollBar)
		.Orientation(Orient_Vertical)
		.Padding(FMargin(0.0f))
		.OnUserScrolled_Lambda([&ReceivedOffsets](float InOffset) { ReceivedOffsets.Add(InOffset); });
	ScrollBar->SetState(0.0f, 0.5f);
	ScrollBar->SlatePrepass(1.0f);

	TSet<FKey> PressedButtons;
	PressedButtons.Add(EKeys::LeftMouseButton);
	auto ClickNearTrackEnd = [&ScrollBar, &PressedButtons](float TrackLength)
	{
		const FGeometry Geometry = FGeometry::MakeRoot(FVector2f(10.0f, TrackLength), FSlateLayoutTransform());
		const FVector2f Position(5.0f, TrackLength - 1.0f);
		const FPointerEvent MouseEvent(0, Position, Position, PressedButtons, EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
		ScrollBar->OnMouseButtonDown(Geometry, MouseEvent);
		ScrollBar->OnMouseButtonUp(Geometry, MouseEvent);
	};

	// Control: on a longer track the same click reaches OnUserScrolled, so the check below is not vacuous.
	ClickNearTrackEnd(100.0f);
	if (!TestTrue(TEXT("Setup: a click on a 100 unit track reports a finite offset"),
		ReceivedOffsets.Num() > 0 && FMath::IsFinite(ReceivedOffsets.Last())))
	{
		return false;
	}

	// The track is 35 units long, the minimum thumb size: there is no room to scroll.
	ReceivedOffsets.Reset();
	ScrollBar->SetState(0.0f, 0.5f);
	ClickNearTrackEnd(35.0f);
	TestEqual(TEXT("A click on a track as long as the minimum thumb reports no scroll"), ReceivedOffsets.Num(), 0);

	// The track is 20 units long, shorter than the minimum thumb: there is no room to scroll either.
	ReceivedOffsets.Reset();
	ScrollBar->SetState(0.0f, 0.5f);
	ClickNearTrackEnd(20.0f);
	TestEqual(TEXT("A click on a track shorter than the minimum thumb reports no scroll"), ReceivedOffsets.Num(), 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
