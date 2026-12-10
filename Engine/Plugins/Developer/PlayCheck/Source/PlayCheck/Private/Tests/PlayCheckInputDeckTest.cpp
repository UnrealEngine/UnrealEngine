// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Algo/Reverse.h"
#include "Layout/ArrangedChildren.h"
#include "Layout/Geometry.h"
#include "SPlayCheckInputDeck.h"
#include "Widgets/Layout/SBox.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace PlayCheckInputDeckTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

	FPlayCheckDeckControl MakeControl(const TCHAR* const Name, const EPlayCheckInputValueType ValueType, const int32 DeclarationIndex,
		const bool bTriggerAxis = false)
	{
		FPlayCheckDeckControl Control;
		Control.InputName = Name;
		Control.Label = Name;
		Control.ValueType = ValueType;
		Control.bTriggerAxis = bTriggerAxis;
		Control.DeclarationIndex = DeclarationIndex;
		return Control;
	}

	const FPlayCheckDeckPlacedControl* FindPlaced(const FPlayCheckDeckLayout& Layout, const int32 ControlIndex)
	{
		return Layout.Placed.FindByPredicate([ControlIndex](const FPlayCheckDeckPlacedControl& Placed) { return Placed.ControlIndex == ControlIndex; });
	}

	bool SameRect(const FSlateRect& First, const FSlateRect& Second)
	{
		return FMath::IsNearlyEqual(First.Left, Second.Left) && FMath::IsNearlyEqual(First.Top, Second.Top)
			&& FMath::IsNearlyEqual(First.Right, Second.Right) && FMath::IsNearlyEqual(First.Bottom, Second.Bottom);
	}

	int32 GroupOf(const FPlayCheckDeckControl& Control)
	{
		FPlayCheckRecordedInputDesc Desc;
		Desc.ValueType = Control.ValueType;
		Desc.bTriggerAxis = Control.bTriggerAxis;
		return UE::PlayCheck::GetInputDisplayGroup(Desc);
	}
}

// Controls are placed by display group (2D, trigger, other 1D, Boolean) then declaration index, whatever order they arrive in.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckInputDeckOrderTest, "PlayCheck.Input.DeckOrder", PlayCheckInputDeckTest::Flags)

bool FPlayCheckInputDeckOrderTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckInputDeckTest;
	const TArray<FPlayCheckDeckControl> Controls = {
		MakeControl(TEXT("IA_Jump"), EPlayCheckInputValueType::Boolean, 2),
		MakeControl(TEXT("IA_Zoom"), EPlayCheckInputValueType::Axis1D, 3),
		MakeControl(TEXT("IA_Look"), EPlayCheckInputValueType::Axis2D, 1),
		MakeControl(TEXT("IA_Crouch"), EPlayCheckInputValueType::Boolean, 0),
		MakeControl(TEXT("IA_Throttle"), EPlayCheckInputValueType::Axis1D, 5, true),
		MakeControl(TEXT("IA_Fly"), EPlayCheckInputValueType::Axis3D, 6),
		MakeControl(TEXT("IA_Move"), EPlayCheckInputValueType::Axis2D, 0),
	};
	const FPlayCheckDeckLayout Layout = UE::PlayCheck::BuildDeckLayout(Controls, FVector2f(1920.0f, 1080.0f), FPlayCheckDeckSettings());
	TArray<FString> PlacedNames;
	TArray<EPlayCheckDeckWidget> PlacedWidgets;
	for (const FPlayCheckDeckPlacedControl& Placed : Layout.Placed)
	{
		PlacedNames.Add(Controls[Placed.ControlIndex].InputName);
		PlacedWidgets.Add(Placed.Widget);
	}
	TestEqual(TEXT("every control placed once"), Layout.Placed.Num(), Controls.Num());
	TestEqual(TEXT("order"), FString::Join(PlacedNames, TEXT(",")), FString(TEXT("IA_Move,IA_Look,IA_Fly,IA_Throttle,IA_Zoom,IA_Crouch,IA_Jump")));
	TestTrue(TEXT("discs, then sliders, then chips"), PlacedWidgets == TArray<EPlayCheckDeckWidget>({ EPlayCheckDeckWidget::Disc,
		EPlayCheckDeckWidget::Disc, EPlayCheckDeckWidget::Disc, EPlayCheckDeckWidget::Slider, EPlayCheckDeckWidget::Slider,
		EPlayCheckDeckWidget::Chip, EPlayCheckDeckWidget::Chip }));
	for (int32 PlacedIndex = 1; PlacedIndex < 5; ++PlacedIndex)
	{
		TestTrue(FString::Printf(TEXT("analog control %d is right of the one before"), PlacedIndex),
			Layout.Placed[PlacedIndex].Rect.Left >= Layout.Placed[PlacedIndex - 1].Rect.Right - KINDA_SMALL_NUMBER);
	}
	TestTrue(TEXT("chips fill a column top to bottom"), FMath::IsNearlyEqual(Layout.Placed[5].Rect.Left, Layout.Placed[6].Rect.Left)
		&& Layout.Placed[6].Rect.Top > Layout.Placed[5].Rect.Top);
	TestFalse(TEXT("every control inside the panel"), Layout.Placed.ContainsByPredicate([&Layout](const FPlayCheckDeckPlacedControl& Placed)
		{
			return Placed.Rect.Left < 0.0f || Placed.Rect.Top < 0.0f || Placed.Rect.Right > Layout.Size.X + KINDA_SMALL_NUMBER
				|| Placed.Rect.Bottom > Layout.Size.Y + KINDA_SMALL_NUMBER;
		}));

	// The same controls in another arrival order give the same placement per input.
	TArray<FPlayCheckDeckControl> Reversed = Controls;
	Algo::Reverse(Reversed);
	const FPlayCheckDeckLayout ReversedLayout = UE::PlayCheck::BuildDeckLayout(Reversed, FVector2f(1920.0f, 1080.0f), FPlayCheckDeckSettings());
	for (int32 PlacedIndex = 0; PlacedIndex < Layout.Placed.Num(); ++PlacedIndex)
	{
		TestEqual(*FString::Printf(TEXT("arrival order does not matter at %d"), PlacedIndex),
			Reversed[ReversedLayout.Placed[PlacedIndex].ControlIndex].InputName, Controls[Layout.Placed[PlacedIndex].ControlIndex].InputName);
		TestTrue(FString::Printf(TEXT("same rect at %d"), PlacedIndex), SameRect(ReversedLayout.Placed[PlacedIndex].Rect, Layout.Placed[PlacedIndex].Rect));
	}
	return true;
}

// Appending a control to a group never moves a control of that group or of an earlier group.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckInputDeckAppendTest, "PlayCheck.Input.DeckAppendKeepsPlaces", PlayCheckInputDeckTest::Flags)

bool FPlayCheckInputDeckAppendTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckInputDeckTest;
	const TArray<FPlayCheckDeckControl> Base = {
		MakeControl(TEXT("IA_Move"), EPlayCheckInputValueType::Axis2D, 0),
		MakeControl(TEXT("IA_Look"), EPlayCheckInputValueType::Axis2D, 1),
		MakeControl(TEXT("IA_Jump"), EPlayCheckInputValueType::Boolean, 2),
		MakeControl(TEXT("IA_Throttle"), EPlayCheckInputValueType::Axis1D, 3),
	};
	const FVector2f Viewport(1280.0f, 720.0f);
	const FPlayCheckDeckSettings Settings;
	const FPlayCheckDeckLayout BaseLayout = UE::PlayCheck::BuildDeckLayout(Base, Viewport, Settings);
	const TArray<FPlayCheckDeckControl> Appended = {
		MakeControl(TEXT("IA_Crouch"), EPlayCheckInputValueType::Boolean, 10),
		MakeControl(TEXT("IA_Zoom"), EPlayCheckInputValueType::Axis1D, 11),
		MakeControl(TEXT("IA_Steer"), EPlayCheckInputValueType::Axis2D, 12),
		MakeControl(TEXT("IA_Brake"), EPlayCheckInputValueType::Axis1D, 13, true),
	};
	for (const FPlayCheckDeckControl& Added : Appended)
	{
		TArray<FPlayCheckDeckControl> Controls = Base;
		Controls.Add(Added);
		const FPlayCheckDeckLayout Layout = UE::PlayCheck::BuildDeckLayout(Controls, Viewport, Settings);
		TestEqual(*FString::Printf(TEXT("%s: every control placed"), *Added.InputName), Layout.Placed.Num(), Controls.Num());
		const int32 AddedGroup = GroupOf(Added);
		for (int32 ControlIndex = 0; ControlIndex < Base.Num(); ++ControlIndex)
		{
			if (GroupOf(Base[ControlIndex]) > AddedGroup)
			{
				continue;
			}
			const FPlayCheckDeckPlacedControl* const Before = FindPlaced(BaseLayout, ControlIndex);
			const FPlayCheckDeckPlacedControl* const After = FindPlaced(Layout, ControlIndex);
			TestTrue(FString::Printf(TEXT("%s keeps %s in place"), *Added.InputName, *Base[ControlIndex].InputName),
				Before != nullptr && After != nullptr && SameRect(Before->Rect, After->Rect));
		}
		const int32 AddedPosition = Layout.Placed.IndexOfByPredicate(
			[&Base](const FPlayCheckDeckPlacedControl& Placed) { return Placed.ControlIndex == Base.Num(); });
		bool bLastOfGroup = AddedPosition != INDEX_NONE;
		for (int32 Position = AddedPosition + 1; bLastOfGroup && Position < Layout.Placed.Num(); ++Position)
		{
			bLastOfGroup = GroupOf(Controls[Layout.Placed[Position].ControlIndex]) != AddedGroup;
		}
		TestTrue(FString::Printf(TEXT("%s lands last in its group"), *Added.InputName), bLastOfGroup);
	}
	return true;
}

// The chip grid fits: a few Booleans stay in one column at full width; 60 stay within the maximum width by adding rows,
// and no chip is narrower than the minimum, even where nothing fits.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckInputDeckFitTest, "PlayCheck.Input.DeckFit", PlayCheckInputDeckTest::Flags)

bool FPlayCheckInputDeckFitTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckInputDeckTest;
	const FPlayCheckDeckSettings Settings;
	TArray<FPlayCheckDeckControl> Three;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		Three.Add(MakeControl(*FString::Printf(TEXT("IA_Button%d"), Index), EPlayCheckInputValueType::Boolean, Index));
	}
	const FPlayCheckDeckLayout ThreeLayout = UE::PlayCheck::BuildDeckLayout(Three, FVector2f(1280.0f, 720.0f), Settings);
	TestEqual(TEXT("3 Booleans: the configured 3 rows, no more"), ThreeLayout.ChipRows, 3);
	TestEqual(TEXT("3 Booleans: one chip each row"), ThreeLayout.Placed.Num(), 3);
	TestTrue(TEXT("3 Booleans: one column"), ThreeLayout.Placed.Num() == 3 && FMath::IsNearlyEqual(ThreeLayout.Placed[0].Rect.Left, ThreeLayout.Placed[2].Rect.Left));
	TestEqual(TEXT("3 Booleans: full chip width"), ThreeLayout.ChipWidth, 104.0f);

	TArray<FPlayCheckDeckControl> Sixty;
	for (int32 Index = 0; Index < 60; ++Index)
	{
		Sixty.Add(MakeControl(*FString::Printf(TEXT("IA_Button%d"), Index), EPlayCheckInputValueType::Boolean, Index));
	}
	const FVector2f Viewport(1920.0f, 1080.0f);
	const FPlayCheckDeckLayout SixtyLayout = UE::PlayCheck::BuildDeckLayout(Sixty, Viewport, Settings);
	TestTrue(FString::Printf(TEXT("60 Booleans: %.1f wide, within %.1f"), SixtyLayout.Size.X, Viewport.X * Settings.MaxWidthFraction),
		SixtyLayout.Size.X <= Viewport.X * Settings.MaxWidthFraction + 0.5f);
	TestTrue(FString::Printf(TEXT("60 Booleans: rows added (%d)"), SixtyLayout.ChipRows), SixtyLayout.ChipRows > Settings.ChipRows);
	TestTrue(FString::Printf(TEXT("60 Booleans: chip width %.1f >= %.1f"), SixtyLayout.ChipWidth, Settings.MinChipWidth),
		SixtyLayout.ChipWidth >= Settings.MinChipWidth - KINDA_SMALL_NUMBER);
	TestTrue(TEXT("60 Booleans: every chip at least the minimum width"), !SixtyLayout.Placed.ContainsByPredicate([&Settings](const FPlayCheckDeckPlacedControl& Placed)
		{
			return Placed.Rect.GetSize2f().X < Settings.MinChipWidth - KINDA_SMALL_NUMBER;
		}));

	// A viewport too small for any grid at the minimum width keeps the minimum width and takes the shape that spills least
	// past the two limits, rather than the configured rows' strip many times the viewport's width.
	const FVector2f Tiny(320.0f, 240.0f);
	const FPlayCheckDeckLayout TinyLayout = UE::PlayCheck::BuildDeckLayout(Sixty, Tiny, Settings);
	TestTrue(TEXT("tiny viewport: chips never under the minimum width"), TinyLayout.ChipWidth >= Settings.MinChipWidth - KINDA_SMALL_NUMBER);
	const auto Spill = [&Settings, &Tiny](const FVector2f Size)
	{
		const FVector2f Limit(Tiny.X * Settings.MaxWidthFraction, Tiny.Y * Settings.MaxHeightFraction);
		return FMath::Max(0.0f, Size.X - Limit.X) / Limit.X + FMath::Max(0.0f, Size.Y - Limit.Y) / Limit.Y;
	};
	// The configured three rows of twenty chips at the minimum width, in the designed padding and gaps.
	const FVector2f Strip(12.0f * 2.0f + 20.0f * Settings.MinChipWidth + 19.0f * 6.0f, 12.0f * 2.0f + 3.0f * 22.0f + 2.0f * 4.0f);
	TestTrue(FString::Printf(TEXT("tiny viewport: %d rows, %.1fx%.1f, spills %.2f, less than the strip's %.2f"), TinyLayout.ChipRows, TinyLayout.Size.X,
		TinyLayout.Size.Y, Spill(TinyLayout.Size), Spill(Strip)), Spill(TinyLayout.Size) < Spill(Strip));
	return true;
}

// ComputeDeckOrigin, the rule the burn-in uses, places the panel exactly where the live overlay's SBox, aligned and padded by
// GetDeckAlignment, arranges it, for each of the eight anchors.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckInputDeckAnchorTest, "PlayCheck.Input.DeckAnchor", PlayCheckInputDeckTest::Flags)

bool FPlayCheckInputDeckAnchorTest::RunTest(const FString& Parameters)
{
	const FVector2f PanelSize(290.0f, 114.0f);
	const FVector2f FrameSize(1280.0f, 720.0f);
	const FVector2f Offset(24.0f, 40.0f);
	const TPair<const TCHAR*, EPlayCheckDeckAnchor> Anchors[] = {
		{ TEXT("top-left"), EPlayCheckDeckAnchor::TopLeft }, { TEXT("top"), EPlayCheckDeckAnchor::Top },
		{ TEXT("top-right"), EPlayCheckDeckAnchor::TopRight }, { TEXT("left"), EPlayCheckDeckAnchor::Left },
		{ TEXT("right"), EPlayCheckDeckAnchor::Right }, { TEXT("bottom-left"), EPlayCheckDeckAnchor::BottomLeft },
		{ TEXT("bottom"), EPlayCheckDeckAnchor::Bottom }, { TEXT("bottom-right"), EPlayCheckDeckAnchor::BottomRight },
	};
	const TMap<EPlayCheckDeckAnchor, FVector2f> Expected = {
		{ EPlayCheckDeckAnchor::TopLeft, FVector2f(24.0f, 40.0f) },
		{ EPlayCheckDeckAnchor::Top, FVector2f(495.0f, 40.0f) },
		{ EPlayCheckDeckAnchor::TopRight, FVector2f(966.0f, 40.0f) },
		{ EPlayCheckDeckAnchor::Left, FVector2f(24.0f, 303.0f) },
		{ EPlayCheckDeckAnchor::Right, FVector2f(966.0f, 303.0f) },
		{ EPlayCheckDeckAnchor::BottomLeft, FVector2f(24.0f, 566.0f) },
		{ EPlayCheckDeckAnchor::Bottom, FVector2f(495.0f, 566.0f) },
		{ EPlayCheckDeckAnchor::BottomRight, FVector2f(966.0f, 566.0f) },
	};
	for (const TPair<const TCHAR*, EPlayCheckDeckAnchor>& Anchor : Anchors)
	{
		EPlayCheckDeckAnchor Parsed = EPlayCheckDeckAnchor::BottomLeft;
		TestTrue(FString::Printf(TEXT("%s parses"), Anchor.Key), UE::PlayCheck::ParseDeckAnchor(FString(Anchor.Key).ToUpper(), Parsed) && Parsed == Anchor.Value);

		const FVector2f Origin = UE::PlayCheck::ComputeDeckOrigin(Anchor.Value, Offset, PanelSize, FrameSize);
		const FVector2f Wanted = Expected.FindChecked(Anchor.Value);
		TestTrue(FString::Printf(TEXT("%s: origin (%.1f, %.1f), expected (%.1f, %.1f)"), Anchor.Key, Origin.X, Origin.Y, Wanted.X, Wanted.Y),
			Origin.Equals(Wanted, 0.01f));

		const FPlayCheckDeckAlignment Alignment = UE::PlayCheck::GetDeckAlignment(Anchor.Value, Offset);
		const TSharedRef<SBox> Panel = SNew(SBox).WidthOverride(PanelSize.X).HeightOverride(PanelSize.Y);
		const TSharedRef<SBox> AnchorBox = SNew(SBox).HAlign(Alignment.Horizontal).VAlign(Alignment.Vertical).Padding(Alignment.Padding)[Panel];
		AnchorBox->SlatePrepass(1.0f);
		FArrangedChildren Arranged(EVisibility::Visible);
		AnchorBox->ArrangeChildren(FGeometry::MakeRoot(FVector2f(FrameSize), FSlateLayoutTransform()), Arranged);
		const bool bArranged = Arranged.Num() == 1;
		TestTrue(FString::Printf(TEXT("%s: the SBox arranges its panel"), Anchor.Key), bArranged);
		if (bArranged)
		{
			const FVector2f Arranged2f = FVector2f(Arranged[0].Geometry.GetAbsolutePosition());
			TestTrue(FString::Printf(TEXT("%s: SBox places the panel at (%.1f, %.1f), the rule at (%.1f, %.1f)"), Anchor.Key, Arranged2f.X, Arranged2f.Y, Origin.X, Origin.Y),
				Arranged2f.Equals(Origin, 0.5f));
		}
	}
	EPlayCheckDeckAnchor Unparsed = EPlayCheckDeckAnchor::Top;
	TestFalse(TEXT("an unknown anchor is refused"), UE::PlayCheck::ParseDeckAnchor(TEXT("middle"), Unparsed));
	TestEqual(TEXT("and leaves the anchor alone"), Unparsed, EPlayCheckDeckAnchor::Top);
	return true;
}

// For every anchor, a panel that grows wider (a disc appended) or taller (a chip grid taller than the discs added) leaves a
// control already placed in the same or an earlier group where it was on screen, along each axis the anchor holds.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckInputDeckOnScreenTest, "PlayCheck.Input.DeckGrowKeepsScreenPlace", PlayCheckInputDeckTest::Flags)

bool FPlayCheckInputDeckOnScreenTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckInputDeckTest;
	const FVector2f FrameSize(1280.0f, 720.0f);
	const TPair<const TCHAR*, EPlayCheckDeckAnchor> Anchors[] = {
		{ TEXT("top-left"), EPlayCheckDeckAnchor::TopLeft }, { TEXT("top"), EPlayCheckDeckAnchor::Top },
		{ TEXT("top-right"), EPlayCheckDeckAnchor::TopRight }, { TEXT("left"), EPlayCheckDeckAnchor::Left },
		{ TEXT("right"), EPlayCheckDeckAnchor::Right }, { TEXT("bottom-left"), EPlayCheckDeckAnchor::BottomLeft },
		{ TEXT("bottom"), EPlayCheckDeckAnchor::Bottom }, { TEXT("bottom-right"), EPlayCheckDeckAnchor::BottomRight },
	};
	const FPlayCheckDeckControl Move = MakeControl(TEXT("IA_Move"), EPlayCheckInputValueType::Axis2D, 0);
	const FPlayCheckDeckControl Jump = MakeControl(TEXT("IA_Jump"), EPlayCheckInputValueType::Boolean, 1);
	const FPlayCheckDeckControl Look = MakeControl(TEXT("IA_Look"), EPlayCheckInputValueType::Axis2D, 2);
	struct FGrowth
	{
		const TCHAR* Name;
		bool bWider;
		TArray<FPlayCheckDeckControl> Before;
		TArray<FPlayCheckDeckControl> After;
		int32 ChipRows;
	};
	// Four chip rows stand taller than a disc and its caption, so adding the grid makes the panel taller.
	const FGrowth Growths[] = {
		{ TEXT("wider"), true, { Move, Jump }, { Move, Jump, Look }, 3 },
		{ TEXT("taller"), false, { Move }, { Move, Jump }, 4 },
	};
	for (const TPair<const TCHAR*, EPlayCheckDeckAnchor>& Anchor : Anchors)
	{
		for (const FGrowth& Growth : Growths)
		{
			FPlayCheckDeckSettings Settings;
			Settings.Anchor = Anchor.Value;
			Settings.ChipRows = Growth.ChipRows;
			const FPlayCheckDeckAlignment Alignment = UE::PlayCheck::GetDeckAlignment(Settings.Anchor, Settings.Offset);
			const bool bHoldsX = Alignment.Horizontal != HAlign_Center;
			const bool bHoldsY = Alignment.Vertical != VAlign_Center;
			const FPlayCheckDeckLayout Before = UE::PlayCheck::BuildDeckLayout(Growth.Before, FrameSize, Settings);
			const FPlayCheckDeckLayout After = UE::PlayCheck::BuildDeckLayout(Growth.After, FrameSize, Settings);
			const bool bGrew = Growth.bWider ? After.Size.X > Before.Size.X : After.Size.Y > Before.Size.Y;
			TestTrue(FString::Printf(TEXT("%s, %s: the panel grows (%.1fx%.1f to %.1fx%.1f)"), Anchor.Key, Growth.Name, Before.Size.X, Before.Size.Y,
				After.Size.X, After.Size.Y), bGrew);
			const FVector2f BeforeOrigin = UE::PlayCheck::ComputeDeckOrigin(Settings.Anchor, Settings.Offset, Before.Size, FrameSize);
			const FVector2f AfterOrigin = UE::PlayCheck::ComputeDeckOrigin(Settings.Anchor, Settings.Offset, After.Size, FrameSize);
			// The disc is control 0 in both, and its group comes before every control added.
			const FPlayCheckDeckPlacedControl* const BeforeDisc = FindPlaced(Before, 0);
			const FPlayCheckDeckPlacedControl* const AfterDisc = FindPlaced(After, 0);
			if (BeforeDisc == nullptr || AfterDisc == nullptr)
			{
				AddError(FString::Printf(TEXT("%s, %s: the disc is not placed"), Anchor.Key, Growth.Name));
				continue;
			}
			const FVector2f BeforeOnScreen = BeforeOrigin + BeforeDisc->Rect.GetTopLeft2f();
			const FVector2f AfterOnScreen = AfterOrigin + AfterDisc->Rect.GetTopLeft2f();
			TestTrue(FString::Printf(TEXT("%s, %s: the disc keeps its screen place (%.1f, %.1f) -> (%.1f, %.1f) on the held axes"), Anchor.Key, Growth.Name,
				BeforeOnScreen.X, BeforeOnScreen.Y, AfterOnScreen.X, AfterOnScreen.Y),
				(!bHoldsX || FMath::IsNearlyEqual(BeforeOnScreen.X, AfterOnScreen.X, 0.01f)) && (!bHoldsY || FMath::IsNearlyEqual(BeforeOnScreen.Y, AfterOnScreen.Y, 0.01f)));
			TestFalse(FString::Printf(TEXT("%s, %s: every control inside the panel"), Anchor.Key, Growth.Name),
				After.Placed.ContainsByPredicate([&After](const FPlayCheckDeckPlacedControl& Placed)
				{
					return Placed.Rect.Left < -KINDA_SMALL_NUMBER || Placed.Rect.Top < -KINDA_SMALL_NUMBER || Placed.Rect.Right > After.Size.X + KINDA_SMALL_NUMBER
						|| Placed.Rect.Bottom > After.Size.Y + KINDA_SMALL_NUMBER;
				}));
		}
	}
	return true;
}

// A player with Lyra's controls (three discs, seventeen buttons): a 1280x720 window keeps the grid beside the discs, with
// chips added rows rather than squeezed; a 640x480 client window, whose discs leave the grid beside them no room, stacks the
// grid across the panel, away from the anchored edge, so its chips keep a readable width.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckInputDeckStackTest, "PlayCheck.Input.DeckStacksInSmallViewport", PlayCheckInputDeckTest::Flags)

bool FPlayCheckInputDeckStackTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckInputDeckTest;
	TArray<FPlayCheckDeckControl> Controls = {
		MakeControl(TEXT("IA_Move"), EPlayCheckInputValueType::Axis2D, 0),
		MakeControl(TEXT("IA_Look_Mouse"), EPlayCheckInputValueType::Axis2D, 1),
		MakeControl(TEXT("IA_Look_Stick"), EPlayCheckInputValueType::Axis2D, 2),
	};
	for (int32 Index = 0; Index < 17; ++Index)
	{
		Controls.Add(MakeControl(*FString::Printf(TEXT("IA_Button%d"), Index), EPlayCheckInputValueType::Boolean, 3 + Index));
	}
	const auto ChipsAtLeast = [](const FPlayCheckDeckLayout& Layout, const float Width)
	{
		return !Layout.Placed.ContainsByPredicate([Width](const FPlayCheckDeckPlacedControl& Placed)
		{
			return Placed.Widget == EPlayCheckDeckWidget::Chip && Placed.Rect.GetSize2f().X < Width - KINDA_SMALL_NUMBER;
		});
	};
	const auto InsidePanel = [](const FPlayCheckDeckLayout& Layout)
	{
		return !Layout.Placed.ContainsByPredicate([&Layout](const FPlayCheckDeckPlacedControl& Placed)
		{
			return Placed.Rect.Left < -KINDA_SMALL_NUMBER || Placed.Rect.Top < -KINDA_SMALL_NUMBER || Placed.Rect.Right > Layout.Size.X + KINDA_SMALL_NUMBER
				|| Placed.Rect.Bottom > Layout.Size.Y + KINDA_SMALL_NUMBER;
		});
	};

	FPlayCheckDeckSettings Settings;
	const FVector2f Wide(1280.0f, 720.0f);
	const FPlayCheckDeckLayout WideLayout = UE::PlayCheck::BuildDeckLayout(Controls, Wide, Settings);
	TestFalse(TEXT("1280x720: the grid stays beside the discs"), WideLayout.bChipsStacked);
	TestTrue(FString::Printf(TEXT("1280x720: chips at least %.0f wide (%.1f)"), Settings.MinChipWidth, WideLayout.ChipWidth), ChipsAtLeast(WideLayout, Settings.MinChipWidth));
	TestTrue(FString::Printf(TEXT("1280x720: %.1fx%.1f within %.1fx%.1f"), WideLayout.Size.X, WideLayout.Size.Y, Wide.X * Settings.MaxWidthFraction, Wide.Y * Settings.MaxHeightFraction),
		WideLayout.Size.X <= Wide.X * Settings.MaxWidthFraction + 0.5f && WideLayout.Size.Y <= Wide.Y * Settings.MaxHeightFraction + 0.5f);
	TestTrue(TEXT("1280x720: every control inside the panel"), InsidePanel(WideLayout));

	const FVector2f Small(640.0f, 480.0f);
	for (const EPlayCheckDeckAnchor Anchor : { EPlayCheckDeckAnchor::BottomLeft, EPlayCheckDeckAnchor::TopRight })
	{
		Settings.Anchor = Anchor;
		const bool bFromTop = Anchor == EPlayCheckDeckAnchor::TopRight;
		const FPlayCheckDeckLayout SmallLayout = UE::PlayCheck::BuildDeckLayout(Controls, Small, Settings);
		const TCHAR* const AnchorName = bFromTop ? TEXT("top-right") : TEXT("bottom-left");
		TestTrue(FString::Printf(TEXT("640x480 %s: the grid is stacked"), AnchorName), SmallLayout.bChipsStacked);
		TestTrue(FString::Printf(TEXT("640x480 %s: chips at least %.0f wide (%.1f)"), AnchorName, Settings.MinChipWidth, SmallLayout.ChipWidth),
			ChipsAtLeast(SmallLayout, Settings.MinChipWidth));
		TestTrue(FString::Printf(TEXT("640x480 %s: %.1f wide, within %.1f"), AnchorName, SmallLayout.Size.X, Small.X * Settings.MaxWidthFraction),
			SmallLayout.Size.X <= Small.X * Settings.MaxWidthFraction + 0.5f);
		TestTrue(FString::Printf(TEXT("640x480 %s: every control inside the panel"), AnchorName), InsidePanel(SmallLayout));
		const FPlayCheckDeckPlacedControl* const Disc = FindPlaced(SmallLayout, 0);
		const FPlayCheckDeckPlacedControl* const Chip = FindPlaced(SmallLayout, 3);
		if (TestTrue(FString::Printf(TEXT("640x480 %s: a disc and a chip are placed"), AnchorName), Disc != nullptr && Chip != nullptr))
		{
			TestTrue(FString::Printf(TEXT("640x480 %s: the grid is farther from the anchored edge than the discs"), AnchorName),
				bFromTop ? Chip->Rect.Top >= Disc->Rect.Bottom : Chip->Rect.Bottom <= Disc->Rect.Top);
		}
		TestTrue(FString::Printf(TEXT("640x480 %s: one horizontal separator across the panel between the tiers"), AnchorName),
			SmallLayout.Separators.Num() == 1 && FMath::IsNearlyEqual(SmallLayout.Separators[0].Start.Y, SmallLayout.Separators[0].End.Y)
			&& FMath::IsNearlyEqual(SmallLayout.Separators[0].Start.X, 12.0f) && FMath::IsNearlyEqual(SmallLayout.Separators[0].End.X, SmallLayout.Size.X - 12.0f));

		// A chip appended where the stacked grid still has room moves nothing already placed, on screen or in the panel.
		TArray<FPlayCheckDeckControl> Appended = Controls;
		Appended.Add(MakeControl(TEXT("IA_Button17"), EPlayCheckInputValueType::Boolean, 20));
		const FPlayCheckDeckLayout AppendedLayout = UE::PlayCheck::BuildDeckLayout(Appended, Small, Settings);
		TestTrue(FString::Printf(TEXT("640x480 %s: still stacked, the same size"), AnchorName),
			AppendedLayout.bChipsStacked && AppendedLayout.Size.Equals(SmallLayout.Size, 0.01f));
		bool bAllInPlace = AppendedLayout.Size.Equals(SmallLayout.Size, 0.01f);
		for (int32 ControlIndex = 0; ControlIndex < Controls.Num(); ++ControlIndex)
		{
			const FPlayCheckDeckPlacedControl* const Before = FindPlaced(SmallLayout, ControlIndex);
			const FPlayCheckDeckPlacedControl* const After = FindPlaced(AppendedLayout, ControlIndex);
			bAllInPlace &= Before != nullptr && After != nullptr && SameRect(Before->Rect, After->Rect);
		}
		TestTrue(FString::Printf(TEXT("640x480 %s: appending a chip keeps every control in place"), AnchorName), bAllInPlace);
	}
	return true;
}

// Labels default to the action's own name, its case kept, and a key's short name; the asset style names the input raw; both
// shows the two. role still parses, as name. Keys driving one control caption it together, a pair of axes as the pair.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckInputLabelsTest, "PlayCheck.Input.Labels", PlayCheckInputDeckTest::Flags)

bool FPlayCheckInputLabelsTest::RunTest(const FString& Parameters)
{
	using UE::PlayCheck::MakeInputLabel;
	using UE::PlayCheck::MakeKeyShortName;
	constexpr EPlayCheckInputLabelStyle NameStyle = EPlayCheckInputLabelStyle::Name;
	TestEqual(TEXT("name style drops IA_"), MakeInputLabel(TEXT("IA_Move"), false, NameStyle), FString(TEXT("Move")));
	TestEqual(TEXT("name style, underscores as spaces"), MakeInputLabel(TEXT("IA_Look_Mouse"), false, NameStyle), FString(TEXT("Look Mouse")));
	TestEqual(TEXT("name style, several words"), MakeInputLabel(TEXT("IA_Weapon_Fire_Auto"), false, NameStyle), FString(TEXT("Weapon Fire Auto")));
	TestEqual(TEXT("name style keeps the asset's case"), MakeInputLabel(TEXT("IA_Jump"), false, NameStyle), FString(TEXT("Jump")));
	TestEqual(TEXT("name style, no IA_ prefix"), MakeInputLabel(TEXT("direct_move"), false, NameStyle), FString(TEXT("direct move")));
	TestEqual(TEXT("name style, a key's short name"), MakeInputLabel(TEXT("SpaceBar"), true, NameStyle), FString(TEXT("Space")));
	TestEqual(TEXT("name style, a face button"), MakeInputLabel(TEXT("Gamepad_FaceButton_Right"), true, NameStyle), FString(TEXT("B")));
	TestEqual(TEXT("name style, a d-pad direction"), MakeInputLabel(TEXT("Gamepad_DPad_Right"), true, NameStyle), FString(TEXT("D\u2192")));
	TestEqual(TEXT("asset style, an action"), MakeInputLabel(TEXT("IA_Weapon_Fire"), false, EPlayCheckInputLabelStyle::Asset), FString(TEXT("IA_Weapon_Fire")));
	TestEqual(TEXT("asset style, a key"), MakeInputLabel(TEXT("SpaceBar"), true, EPlayCheckInputLabelStyle::Asset), FString(TEXT("SpaceBar")));
	TestEqual(TEXT("both style, an action"), MakeInputLabel(TEXT("IA_Weapon_Fire"), false, EPlayCheckInputLabelStyle::Both), FString(TEXT("Weapon Fire (IA_Weapon_Fire)")));
	TestEqual(TEXT("both style, a key"), MakeInputLabel(TEXT("SpaceBar"), true, EPlayCheckInputLabelStyle::Both), FString(TEXT("Space (SpaceBar)")));
	TestEqual(TEXT("both style, one name when the two are equal"), MakeInputLabel(TEXT("F6"), true, EPlayCheckInputLabelStyle::Both), FString(TEXT("F6")));

	EPlayCheckInputLabelStyle Style = EPlayCheckInputLabelStyle::Asset;
	TestTrue(TEXT("name parses"), UE::PlayCheck::ParseInputLabelStyle(TEXT("name"), Style) && Style == NameStyle);
	Style = EPlayCheckInputLabelStyle::Asset;
	TestTrue(TEXT("role parses as name"), UE::PlayCheck::ParseInputLabelStyle(TEXT(" Role "), Style) && Style == NameStyle);
	TestTrue(TEXT("asset parses"), UE::PlayCheck::ParseInputLabelStyle(TEXT(" Asset "), Style) && Style == EPlayCheckInputLabelStyle::Asset);
	TestTrue(TEXT("both parses"), UE::PlayCheck::ParseInputLabelStyle(TEXT("both"), Style) && Style == EPlayCheckInputLabelStyle::Both);
	TestFalse(TEXT("unknown style refused"), UE::PlayCheck::ParseInputLabelStyle(TEXT("middle"), Style));

	TestEqual(TEXT("short name of a letter"), MakeKeyShortName(TEXT("W")), FString(TEXT("W")));
	TestEqual(TEXT("short name of a function key"), MakeKeyShortName(TEXT("F6")), FString(TEXT("F6")));
	TestEqual(TEXT("short name of the left mouse button"), MakeKeyShortName(TEXT("LeftMouseButton")), FString(TEXT("LMB")));
	TestEqual(TEXT("short name of escape"), MakeKeyShortName(TEXT("Escape")), FString(TEXT("Esc")));
	TestEqual(TEXT("short name of a trigger axis"), MakeKeyShortName(TEXT("Gamepad_LeftTriggerAxis")), FString(TEXT("LT")));
	TestEqual(TEXT("short name of a stick axis"), MakeKeyShortName(TEXT("Gamepad_LeftX")), FString(TEXT("LS X")));
	TestEqual(TEXT("short name of a mouse axis"), MakeKeyShortName(TEXT("MouseX")), FString(TEXT("Mouse X")));
	TestEqual(TEXT("short name of a modifier key"), MakeKeyShortName(TEXT("LeftShift")), FString(TEXT("LShift")));
	TestEqual(TEXT("short name of backspace"), MakeKeyShortName(TEXT("BackSpace")), FString(TEXT("Bksp")));

	TestEqual(TEXT("two keys caption together"), UE::PlayCheck::MakeKeyCaption({ FString(TEXT("W")), FString(TEXT("D")) }), FString(TEXT("W+D")));
	TestEqual(TEXT("the mouse axes caption as the mouse"), UE::PlayCheck::MakeKeyCaption({ FString(TEXT("MouseX")), FString(TEXT("MouseY")) }),
		FString(TEXT("Mouse")));
	TestEqual(TEXT("a stick's axes caption as the stick"), UE::PlayCheck::MakeKeyCaption({ FString(TEXT("Gamepad_LeftX")), FString(TEXT("Gamepad_LeftY")) }),
		FString(TEXT("LS")));
	TestEqual(TEXT("a key named twice captions once"), UE::PlayCheck::MakeKeyCaption({ FString(TEXT("W")), FString(TEXT("W")) }), FString(TEXT("W")));
	TestEqual(TEXT("no keys, no caption"), UE::PlayCheck::MakeKeyCaption({}), FString());
	return true;
}

// Every placed label comes out distinct and within its width: names that differ only at their end keep their end or their
// head, identical names are numbered, and short key names are left alone.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckInputLabelFitTest, "PlayCheck.Input.LabelFit", PlayCheckInputDeckTest::Flags)

bool FPlayCheckInputLabelFitTest::RunTest(const FString& Parameters)
{
	const TArray<FString> Labels = {
		TEXT("Move"), TEXT("Look Mouse"), TEXT("Look Stick"), TEXT("Jump"), TEXT("Crouch"), TEXT("Weapon Fire"), TEXT("Weapon Fire Auto"),
		TEXT("Weapon Reload"), TEXT("ADS"), TEXT("Ability Dash"), TEXT("AutoRun"), TEXT("Emote"), TEXT("Grenade"), TEXT("Melee"),
		TEXT("QuickSlot CycleForward"), TEXT("QuickSlot CycleBackward"), TEXT("ShowScoreboard"),
		TEXT("B"), TEXT("D\u2192"), TEXT("Jump"), TEXT("Vehicle Steer Right"), TEXT("Boat Steer Right"),
	};
	const int32 FaceButtonIndex = 17;
	const int32 DPadIndex = 18;
	const int32 SecondJumpIndex = 19;
	const auto Measure = [](const FString& Text) { return 6.0f * static_cast<float>(Text.Len()); };
	for (const float MaxWidth : { 55.0f, 79.0f })
	{
		TArray<float> MaxWidths;
		MaxWidths.Init(MaxWidth, Labels.Num());
		const TArray<FString> Fitted = UE::PlayCheck::FitDeckLabels(Labels, MaxWidths, Measure);
		if (!TestEqual(*FString::Printf(TEXT("%.0f px: one result per label"), MaxWidth), Fitted.Num(), Labels.Num()))
		{
			continue;
		}
		TSet<FString> Distinct;
		Distinct.Append(Fitted);
		TestEqual(*FString::Printf(TEXT("%.0f px: no two labels alike (%s)"), MaxWidth, *FString::Join(Fitted, TEXT(" | "))), Distinct.Num(), Fitted.Num());
		for (int32 LabelIndex = 0; LabelIndex < Fitted.Num(); ++LabelIndex)
		{
			TestTrue(FString::Printf(TEXT("%.0f px: '%s' fits"), MaxWidth, *Fitted[LabelIndex]), Measure(Fitted[LabelIndex]) <= MaxWidth);
		}
		TestEqual(*FString::Printf(TEXT("%.0f px: a face button stays"), MaxWidth), Fitted[FaceButtonIndex], FString(TEXT("B")));
		TestEqual(*FString::Printf(TEXT("%.0f px: a d-pad direction stays"), MaxWidth), Fitted[DPadIndex], FString(TEXT("D\u2192")));
		TestEqual(*FString::Printf(TEXT("%.0f px: the first Jump"), MaxWidth), Fitted[3], FString(TEXT("Jump")));
		TestEqual(*FString::Printf(TEXT("%.0f px: the second Jump is numbered"), MaxWidth), Fitted[SecondJumpIndex], FString(TEXT("Jump 2")));
	}
	return true;
}

// Entries drawn on one control fold into one state: held when any is, a held game reading's value winning in either order,
// the larger strike and after-effect, and between or unregistered when any entry is.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckFoldControlStateTest, "PlayCheck.Input.FoldControlState", PlayCheckInputDeckTest::Flags)

bool FPlayCheckFoldControlStateTest::RunTest(const FString& Parameters)
{
	FPlayCheckDeckControlState Injected;
	Injected.bHeld = true;
	Injected.Value = FVector(0.5, 0.0, 0.0);
	Injected.Strike = 1.0f;
	FPlayCheckDeckControlState Reading;
	Reading.bHeld = true;
	Reading.Value = FVector(1.0, 1.0, 0.0);
	Reading.AfterEffect = 0.5f;
	Reading.bBetween = true;
	FPlayCheckDeckControlState Idle;
	Idle.Value = FVector(0.25, 0.0, 0.0);
	Idle.AfterEffect = 0.75f;
	Idle.bUnregistered = true;

	{
		FPlayCheckDeckControlState Control;
		bool bControlHoldsReading = false;
		UE::PlayCheck::FoldDeckControlState(Control, bControlHoldsReading, Injected, false);
		UE::PlayCheck::FoldDeckControlState(Control, bControlHoldsReading, Reading, true);
		TestTrue(TEXT("injected then reading: held at the reading's value"), Control.bHeld && Control.Value.Equals(Reading.Value));
		TestTrue(TEXT("injected then reading: the control holds a reading"), bControlHoldsReading);
		TestEqual(TEXT("injected then reading: the larger strike"), Control.Strike, 1.0f);
		TestEqual(TEXT("injected then reading: the larger after-effect"), Control.AfterEffect, 0.5f);
		TestTrue(TEXT("injected then reading: between from either"), Control.bBetween);
	}
	{
		FPlayCheckDeckControlState Control;
		bool bControlHoldsReading = false;
		UE::PlayCheck::FoldDeckControlState(Control, bControlHoldsReading, Reading, true);
		UE::PlayCheck::FoldDeckControlState(Control, bControlHoldsReading, Injected, false);
		TestTrue(TEXT("reading then injected: held at the reading's value"), Control.bHeld && Control.Value.Equals(Reading.Value));
		TestEqual(TEXT("reading then injected: the larger strike"), Control.Strike, 1.0f);
	}
	{
		FPlayCheckDeckControlState Control;
		bool bControlHoldsReading = false;
		UE::PlayCheck::FoldDeckControlState(Control, bControlHoldsReading, Idle, false);
		UE::PlayCheck::FoldDeckControlState(Control, bControlHoldsReading, Injected, false);
		TestTrue(TEXT("idle then held: held at the held entry's value"), Control.bHeld && Control.Value.Equals(Injected.Value));
		TestEqual(TEXT("idle then held: the larger after-effect"), Control.AfterEffect, 0.75f);
		TestTrue(TEXT("idle then held: unregistered from either"), Control.bUnregistered);
		TestFalse(TEXT("idle then held: no reading held"), bControlHoldsReading);
	}
	{
		FPlayCheckDeckControlState Control;
		bool bControlHoldsReading = false;
		UE::PlayCheck::FoldDeckControlState(Control, bControlHoldsReading, Injected, false);
		UE::PlayCheck::FoldDeckControlState(Control, bControlHoldsReading, Idle, false);
		TestTrue(TEXT("held then idle: still held at the held entry's value"), Control.bHeld && Control.Value.Equals(Injected.Value));
	}
	return true;
}

#endif
