// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CommonListView.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/HittestGrid.h"
#include "Layout/ArrangedWidget.h"
#include "Layout/Geometry.h"
#include "Rendering/DrawElements.h"
#include "Styling/WidgetStyle.h"
#include "Types/PaintArgs.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SWindow.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommonListViewFindNextFocusableWidgetInEntryTest, "CommonUI.ListView.FindNextFocusableWidgetInEntry", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

namespace UE::CommonUI::Test::FindNextFocusableWidgetInEntry
{
	const FVector2f WindowSize(200.0f, 200.0f);

	/** Prepasses and paints Root into HittestGrid, so the grid and the cached geometry of every widget are up to date. */
	void Paint(const TSharedRef<SWidget>& Root, FHittestGrid& HittestGrid)
	{
		TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(WindowSize);
		Window->SetContent(Root);
		Window->SlatePrepass(1.0f);

		HittestGrid.SetHittestArea(FVector2f::ZeroVector, WindowSize);

		const FGeometry RootGeometry = FGeometry::MakeRoot(WindowSize, FSlateLayoutTransform());
		FSlateWindowElementList ElementList(Window);
		FPaintArgs PaintArgs(nullptr, HittestGrid, FVector2f::ZeroVector, 0.0, 1.0f / 60.0f);
		Root->Paint(PaintArgs, RootGeometry, RootGeometry.GetLayoutBoundingRect(), ElementList, 0, FWidgetStyle(), true);
	}
}

bool FCommonListViewFindNextFocusableWidgetInEntryTest::RunTest(const FString& Parameters)
{
	using namespace UE::CommonUI::Test::FindNextFocusableWidgetInEntry;

	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("Skipped: requires an initialized Slate application."));
		return true;
	}

	// A button of another screen drawn behind the entry row, above the source button (Y 10 to 30).
	// The row (Y 0 to 60) has no other focusable widget, so the search must not return the button behind it.
	{
		TSharedPtr<SButton> BehindButton;
		TSharedPtr<SButton> SourceButton;
		TSharedPtr<SBox> EntryRow;

		TSharedRef<SOverlay> Root = SNew(SOverlay)
			+ SOverlay::Slot()
			.VAlign(VAlign_Top)
			.Padding(0.0f, 10.0f, 0.0f, 0.0f)
			[
				SNew(SBox)
				.HeightOverride(20.0f)
				[
					SAssignNew(BehindButton, SButton)
				]
			]
			+ SOverlay::Slot()
			.VAlign(VAlign_Top)
			[
				SAssignNew(EntryRow, SBox)
				.HeightOverride(60.0f)
				.Padding(0.0f, 40.0f, 0.0f, 0.0f)
				[
					SAssignNew(SourceButton, SButton)
				]
			];

		FHittestGrid HittestGrid;
		Paint(Root, HittestGrid);

		const TSharedPtr<SWidget> GridTarget = HittestGrid.FindNextFocusableWidget(
			FArrangedWidget(SourceButton.ToSharedRef(), SourceButton->GetCachedGeometry()),
			EUINavigation::Up,
			FNavigationReply::Stop(),
			FArrangedWidget(EntryRow.ToSharedRef(), EntryRow->GetCachedGeometry()),
			0);
		if (!TestTrue(TEXT("Setup: the hit test grid search alone returns the button behind the entry row"), GridTarget == BehindButton))
		{
			return false;
		}

		const TSharedPtr<SWidget> Target = UE::CommonUI::FindNextFocusableWidgetInEntry(HittestGrid, SourceButton.ToSharedRef(), EntryRow.ToSharedRef(), EUINavigation::Up, 0);
		TestFalse(TEXT("Navigation in the entry does not return a widget outside the entry row"), Target == BehindButton);
		TestFalse(TEXT("Navigation in the entry returns null when the entry row has no other focusable widget"), Target.IsValid());
	}

	// A focusable widget in the entry row, above the source button.
	{
		TSharedPtr<SButton> InRowButton;
		TSharedPtr<SButton> SourceButton;
		TSharedPtr<SVerticalBox> EntryRow;

		TSharedRef<SBox> Root = SNew(SBox)
			.VAlign(VAlign_Top)
			[
				SAssignNew(EntryRow, SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SBox)
					.HeightOverride(20.0f)
					[
						SAssignNew(InRowButton, SButton)
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 20.0f, 0.0f, 0.0f)
				[
					SNew(SBox)
					.HeightOverride(20.0f)
					[
						SAssignNew(SourceButton, SButton)
					]
				]
			];

		FHittestGrid HittestGrid;
		Paint(Root, HittestGrid);

		const TSharedPtr<SWidget> Target = UE::CommonUI::FindNextFocusableWidgetInEntry(HittestGrid, SourceButton.ToSharedRef(), EntryRow.ToSharedRef(), EUINavigation::Up, 0);
		TestTrue(TEXT("Navigation in the entry returns the focusable widget of the entry row"), Target == InRowButton);
	}

	// A button drawn behind the entry row (Y 30 to 50) is closer to the source button (Y 60 to 80) than the focusable widget of the entry row (Y 0 to 20).
	// The search must skip the button behind the row and return the widget of the entry row.
	{
		TSharedPtr<SButton> BehindButton;
		TSharedPtr<SButton> InRowButton;
		TSharedPtr<SButton> SourceButton;
		TSharedPtr<SVerticalBox> EntryRow;

		TSharedRef<SOverlay> Root = SNew(SOverlay)
			+ SOverlay::Slot()
			.VAlign(VAlign_Top)
			.Padding(0.0f, 30.0f, 0.0f, 0.0f)
			[
				SNew(SBox)
				.HeightOverride(20.0f)
				[
					SAssignNew(BehindButton, SButton)
				]
			]
			+ SOverlay::Slot()
			.VAlign(VAlign_Top)
			[
				SAssignNew(EntryRow, SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SBox)
					.HeightOverride(20.0f)
					[
						SAssignNew(InRowButton, SButton)
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 40.0f, 0.0f, 0.0f)
				[
					SNew(SBox)
					.HeightOverride(20.0f)
					[
						SAssignNew(SourceButton, SButton)
					]
				]
			];

		FHittestGrid HittestGrid;
		Paint(Root, HittestGrid);

		const TSharedPtr<SWidget> GridTarget = HittestGrid.FindNextFocusableWidget(
			FArrangedWidget(SourceButton.ToSharedRef(), SourceButton->GetCachedGeometry()),
			EUINavigation::Up,
			FNavigationReply::Stop(),
			FArrangedWidget(EntryRow.ToSharedRef(), EntryRow->GetCachedGeometry()),
			0);
		if (!TestTrue(TEXT("Setup: the hit test grid search alone returns the closer button behind the entry row"), GridTarget == BehindButton))
		{
			return false;
		}

		const TSharedPtr<SWidget> Target = UE::CommonUI::FindNextFocusableWidgetInEntry(HittestGrid, SourceButton.ToSharedRef(), EntryRow.ToSharedRef(), EUINavigation::Up, 0);
		TestTrue(TEXT("Navigation in the entry skips a closer widget behind the entry row and returns the focusable widget of the entry row"), Target == InRowButton);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
