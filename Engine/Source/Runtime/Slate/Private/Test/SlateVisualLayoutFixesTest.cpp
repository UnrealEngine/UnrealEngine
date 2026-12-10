// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_WORKER

#include "InputCoreTypes.h"
#include "Layout/ArrangedChildren.h"
#include "Layout/Geometry.h"
#include "Layout/LayoutGeometry.h"
#include "SlateWidgetTestHelpers.h"
#include "Styling/CoreStyle.h"
#include "Types/SlateStructs.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Text/SMultiLineEditableText.h"

namespace UE::Slate::Test::VisualLayoutFixes
{
	/** Gives the test access to the protected user-resize entry point and the children of SSplitter. */
	struct FSplitterAccess : public SSplitter
	{
		static void Resize(SSplitter& Splitter, float Delta, const TArray<FLayoutGeometry>& ChildGeometries)
		{
			TPanelChildren<FSlot>& SplitterChildren = Splitter.*(&FSplitterAccess::Children);
			(Splitter.*(&FSplitterAccess::HandleResizingDelta))(Orient_Horizontal, /*PhysicalSplitterHandleSize*/0.f,
				ESplitterResizeMode::FixedPosition, /*DraggedHandle*/0, Delta, SplitterChildren, ChildGeometries);
		}
	};

	/** Two horizontal children laid out side by side with the given widths (no handle space). */
	TArray<FLayoutGeometry> MakeGeometries(float FirstWidth, float SecondWidth)
	{
		TArray<FLayoutGeometry> Geometries;
		Geometries.Emplace(FSlateLayoutTransform(FVector2f(0.f, 0.f)), FVector2f(FirstWidth, 100.f));
		Geometries.Emplace(FSlateLayoutTransform(FVector2f(FirstWidth, 0.f)), FVector2f(SecondWidth, 100.f));
		return Geometries;
	}

	TSharedRef<SSplitter> MakeTwoStretchSlotSplitter()
	{
		return SNew(SSplitter)
			.Orientation(Orient_Horizontal)
			.MinimumSlotHeight(20.f)
			+ SSplitter::Slot().Value(0.5f)[SNew(SSpacer)]
			+ SSplitter::Slot().Value(0.5f)[SNew(SSpacer)];
	}

	float GetDesiredHeight(bool bApplyLineHeightToBottomLine, bool bSetArgument)
	{
		TSharedPtr<SMultiLineEditableText> Text;
		if (bSetArgument)
		{
			Text = SNew(SMultiLineEditableText)
				.HintText(FText::FromString(TEXT("First line\nSecond line")))
				.LineHeightPercentage(2.f)
				.ApplyLineHeightToBottomLine(bApplyLineHeightToBottomLine);
		}
		else
		{
			Text = SNew(SMultiLineEditableText)
				.HintText(FText::FromString(TEXT("First line\nSecond line")))
				.LineHeightPercentage(2.f);
		}
		Text->SlatePrepass(1.f);
		return Text->GetDesiredSize().Y;
	}
}

// A user drag cannot shrink a stretch slot below MinimumSlotHeight.
// SSplitter::HandleResizingDelta (ClampChildForUserResize) applies that minimum; ClampChild, used by the layout pass, only applies the slot MinSize.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateSplitterUserResizeHonorsMinimumSlotHeightTest,
	"Slate.Layout.Splitter.UserResizeHonorsMinimumSlotHeight",
	UE::Slate::Test::WidgetHelpers::WidgetTestFlags)
bool FSlateSplitterUserResizeHonorsMinimumSlotHeightTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::VisualLayoutFixes;

	// Dragging the handle 95px to the left would leave the first slot 5px wide: it must stop at 20px.
	{
		TSharedRef<SSplitter> Splitter = MakeTwoStretchSlotSplitter();
		FSplitterAccess::Resize(*Splitter, -95.f, MakeGeometries(100.f, 100.f));
		const float First = Splitter->SlotAt(0).GetSizeValue();
		const float Second = Splitter->SlotAt(1).GetSizeValue();
		TestEqual(TEXT("The dragged slot stops at MinimumSlotHeight (20 of 200)"), First / (First + Second), 0.1f, 0.001f);
	}

	// Dragging the other way: the second slot must stop at 20px.
	{
		TSharedRef<SSplitter> Splitter = MakeTwoStretchSlotSplitter();
		FSplitterAccess::Resize(*Splitter, 95.f, MakeGeometries(100.f, 100.f));
		const float First = Splitter->SlotAt(0).GetSizeValue();
		const float Second = Splitter->SlotAt(1).GetSizeValue();
		TestEqual(TEXT("The slot after the handle stops at MinimumSlotHeight (20 of 200)"), Second / (First + Second), 0.1f, 0.001f);
	}

	// A slot that is already below the minimum is not grown by a drag that makes it larger by 5px only.
	{
		TSharedRef<SSplitter> Splitter = MakeTwoStretchSlotSplitter();
		FSplitterAccess::Resize(*Splitter, 5.f, MakeGeometries(10.f, 190.f));
		const float First = Splitter->SlotAt(0).GetSizeValue();
		const float Second = Splitter->SlotAt(1).GetSizeValue();
		TestEqual(TEXT("A slot below the minimum follows the drag (15 of 200) instead of jumping to the minimum"), First / (First + Second), 0.075f,
			0.001f);
	}

	// A normal drag that stays above the minimum is unchanged.
	{
		TSharedRef<SSplitter> Splitter = MakeTwoStretchSlotSplitter();
		FSplitterAccess::Resize(*Splitter, -50.f, MakeGeometries(100.f, 100.f));
		const float First = Splitter->SlotAt(0).GetSizeValue();
		const float Second = Splitter->SlotAt(1).GetSizeValue();
		TestEqual(TEXT("A drag above the minimum is not clamped (50 of 200)"), First / (First + Second), 0.25f, 0.001f);
	}

	return true;
}

// Scope guard: the layout pass must not grow a SizeToContent slot that is smaller than MinimumSlotHeight.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateSplitterSizeToContentBelowMinimumTest,
	"Slate.Layout.Splitter.SizeToContentSlotBelowMinimumKeepsItsSize",
	UE::Slate::Test::WidgetHelpers::WidgetTestFlags)
bool FSlateSplitterSizeToContentBelowMinimumTest::RunTest(const FString& Parameters)
{
	TSharedRef<SSplitter> Splitter = SNew(SSplitter)
		.Orientation(Orient_Horizontal)
		.PhysicalSplitterHandleSize(0.f)
		.MinimumSlotHeight(20.f)
		+ SSplitter::Slot().SizeRule(SSplitter::SizeToContent)[SNew(SBox).WidthOverride(10.f).HeightOverride(10.f)]
		+ SSplitter::Slot().Value(1.f)[SNew(SSpacer)];

	Splitter->SlatePrepass(1.f);
	FArrangedChildren Arranged(EVisibility::Visible);
	Splitter->ArrangeChildren(FGeometry::MakeRoot(FVector2f(200.f, 100.f), FSlateLayoutTransform()), Arranged);
	if (!TestEqual(TEXT("Both slots are arranged"), Arranged.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("The SizeToContent slot keeps its 10px content size"), Arranged[0].Geometry.GetLocalSize().X, 10.f, 0.01f);
	return true;
}

// SMultiLineEditableText forwards its ApplyLineHeightToBottomLine argument to the text layout.
// The default (false) leaves no extra space below the last line.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateMultiLineEditableTextApplyLineHeightToBottomLineTest,
	"Slate.Text.MultiLineEditableText.ApplyLineHeightToBottomLineArgument",
	UE::Slate::Test::WidgetHelpers::WidgetTestFlags)
bool FSlateMultiLineEditableTextApplyLineHeightToBottomLineTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::VisualLayoutFixes;

	const float DefaultHeight = GetDesiredHeight(false, /*bSetArgument*/false);
	const float WithoutBottom = GetDesiredHeight(false, /*bSetArgument*/true);
	const float WithBottom = GetDesiredHeight(true, /*bSetArgument*/true);

	TestTrue(TEXT("The text has a height"), DefaultHeight > 0.f);
	TestEqual(TEXT("The default does not apply the line height to the bottom line (unchanged rendering)"), DefaultHeight, WithoutBottom, 0.01f);
	TestTrue(*FString::Printf(TEXT("ApplyLineHeightToBottomLine(true) adds space below the last line (%f > %f)"), WithBottom, WithoutBottom),
		WithBottom > WithoutBottom + 1.f);
	return true;
}

// Splitter edge cases that must not crash or misbehave: out of range handle, collapsed children, zero slot values, double click off a handle.

/** SSplitter::OnPaint must not index Children with an out of range user-provided HighlightedHandleIndex when a child is collapsed. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateLayoutSplitterOutOfRangeHighlightedHandleTest,
	"Slate.Layout.Splitter.PaintWithOutOfRangeHighlightedHandle",
	UE::Slate::Test::WidgetHelpers::WidgetTestFlags)
bool FSlateLayoutSplitterOutOfRangeHighlightedHandleTest::RunTest(const FString& Parameters)
{
	TSharedRef<SSplitter> Splitter = SNew(SSplitter)
		.HighlightedHandleIndex(5)
		+ SSplitter::Slot()[SNew(SBox)]
		+ SSplitter::Slot()[SNew(SBox).Visibility(EVisibility::Collapsed)]
		+ SSplitter::Slot()[SNew(SBox)];
	UE::Slate::Test::WidgetHelpers::PrepassAndPaint(Splitter);
	TestTrue(TEXT("Splitter painted"), true);
	return true;
}

/**
 * SSplitter::OnMouseButtonDoubleClick neither resizes nor handles a click that is not on a handle (HoveredHandleIndex == INDEX_NONE),
 * and does not pass that index to the OnGetMaxSlotSize handler.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateLayoutSplitterDoubleClickOffHandleTest,
	"Slate.Layout.Splitter.DoubleClickOffHandleIsNotHandled",
	UE::Slate::Test::WidgetHelpers::WidgetTestFlags)
bool FSlateLayoutSplitterDoubleClickOffHandleTest::RunTest(const FString& Parameters)
{
	int32 NumMaxSlotSizeQueries = 0;
	TSharedRef<SSplitter> Splitter = SNew(SSplitter)
		.OnGetMaxSlotSize_Lambda([&NumMaxSlotSizeQueries](int32)
		{
			++NumMaxSlotSizeQueries;
			return FVector2D(50.0, 50.0);
		})
		+ SSplitter::Slot()[SNew(SBox)]
		+ SSplitter::Slot()[SNew(SBox)];
	Splitter->SlatePrepass(1.0f);

	const FPointerEvent MouseEvent = UE::Slate::Test::WidgetHelpers::MakeMouseEvent(EKeys::LeftMouseButton);
	const FReply Reply = Splitter->OnMouseButtonDoubleClick(FGeometry::MakeRoot(FVector2f(200.0f, 200.0f), FSlateLayoutTransform()), MouseEvent);
	TestFalse(TEXT("A double click that is not on a handle is not handled"), Reply.IsEventHandled());
	TestEqual(TEXT("OnGetMaxSlotSize is not queried for a double click that is not on a handle"), NumMaxSlotSizeQueries, 0);
	return true;
}

/** SSplitter arranges finite geometry when every slot has a value of 0, which makes the sum of the FractionOfParent coefficients 0. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateLayoutSplitterAllZeroSlotValuesTest,
	"Slate.Layout.Splitter.AllZeroSlotValuesArrangeFinite",
	UE::Slate::Test::WidgetHelpers::WidgetTestFlags)
bool FSlateLayoutSplitterAllZeroSlotValuesTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::WidgetHelpers;
	TSharedRef<SSplitter> Splitter = SNew(SSplitter)
		+ SSplitter::Slot().Value(0.0f)[SNew(SBox)]
		+ SSplitter::Slot().Value(0.0f)[SNew(SBox)];

	FArrangedChildren Arranged(EVisibility::Visible);
	Splitter->SlatePrepass(1.0f);
	Splitter->ArrangeChildren(FGeometry::MakeRoot(FVector2f(200.0f, 200.0f), FSlateLayoutTransform()), Arranged);
	TestEqual(TEXT("Two children arranged"), Arranged.Num(), 2);
	for (int32 Index = 0; Index < Arranged.Num(); ++Index)
	{
		TestTrue(FString::Printf(TEXT("Child %d size is finite"), Index), IsFiniteVector(Arranged[Index].Geometry.GetLocalSize()));
		TestTrue(FString::Printf(TEXT("Child %d position is finite"), Index), IsFiniteVector(Arranged[Index].Geometry.GetAbsolutePosition()));
	}
	return true;
}

/** SSplitter2x2::OnPaint must not index past the visibility-filtered ArrangedChildren, which has fewer entries when a quadrant is collapsed. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateLayoutSplitter2x2CollapsedQuadrantsTest,
	"Slate.Layout.Splitter2x2.PaintWithCollapsedQuadrants",
	UE::Slate::Test::WidgetHelpers::WidgetTestFlags)
bool FSlateLayoutSplitter2x2CollapsedQuadrantsTest::RunTest(const FString& Parameters)
{
	TSharedRef<SSplitter2x2> Splitter = SNew(SSplitter2x2)
		.TopLeft()[SNew(SBox)]
		.BottomLeft()[SNew(SBox).Visibility(EVisibility::Collapsed)]
		.TopRight()[SNew(SBox).Visibility(EVisibility::Collapsed)]
		.BottomRight()[SNew(SBox).Visibility(EVisibility::Collapsed)];
	UE::Slate::Test::WidgetHelpers::PrepassAndPaint(Splitter);
	TestTrue(TEXT("Splitter2x2 painted"), true);
	return true;
}

#endif // WITH_AUTOMATION_WORKER
