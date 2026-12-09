// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationRewindToolbar.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Layout/Children.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "NavigationEventReadModel.h"
#include "NavigationRewindRenderingComponent.h"
#include "NavigationRewindSettings.h"
#include "NavigationStateModel.h"
#include "SNavigationViewportOverlay.h"
#include "ToolMenus.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/SWidget.h"
#include "Widgets/Text/STextBlock.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationToolbarLabelTest,
	"System.Navigation.Insights.Rewind.Toolbar.Label",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationToolbarLabelTest::RunTest(const FString& Parameters)
{
	// The label never reads the selected navmesh; the menu shows the selection as a checked entry instead.
	const FString Label = FNavigationRewindToolbar::GetLabel().ToString();
	TestEqual(TEXT("The toolbar label is only Navigation"), Label, FString(TEXT("Navigation")));
	TestFalse(TEXT("The toolbar label has no mesh name"), Label.Contains(TEXT(":")));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationToolbarVisibilityTest,
	"System.Navigation.Insights.Rewind.Toolbar.Visibility",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationToolbarVisibilityTest::RunTest(const FString& Parameters)
{
	UNavigationRewindSettings* const Settings = GetMutableDefault<UNavigationRewindSettings>();
	const FProperty* const Property = UNavigationRewindSettings::StaticClass()->FindPropertyByName(
		GET_MEMBER_NAME_CHECKED(UNavigationRewindSettings, bShowToolbarEntry));
	if (!TestNotNull(TEXT("The toolbar setting is a property"), Property))
	{
		return false;
	}

	TestTrue(TEXT("The toolbar setting is saved in the user config"), Property->HasAnyPropertyFlags(CPF_Config));
	TestTrue(TEXT("The toolbar setting is editable in the preferences"), Property->HasAnyPropertyFlags(CPF_Edit));
	const bool bSaved = Settings->bShowToolbarEntry;
	Settings->bShowToolbarEntry = false;
	TestFalse(TEXT("The entry hides when the setting is off"), FNavigationRewindToolbar::IsEntryVisible());
	Settings->bShowToolbarEntry = true;
	TestTrue(TEXT("The entry shows again with no restart"), FNavigationRewindToolbar::IsEntryVisible());

	// The registered entry reads the same value on every query, so a reloaded config applies at once.
	if (UToolMenus* const Menus = UToolMenus::TryGet())
	{
		UToolMenu* const ToolBar = Menus->FindMenu(TEXT("RewindDebugger.ToolBar"));
		FToolMenuSection* const Section = ToolBar ? ToolBar->FindSection(TEXT("NavigationControls")) : nullptr;
		const FToolMenuEntry* const Entry = Section ? Section->FindEntry(TEXT("NavigationMesh")) : nullptr;
		if (Entry)
		{
			Settings->bShowToolbarEntry = false;
			TestEqual(TEXT("The registered entry is collapsed when the setting is off"), Entry->Visibility.Get(), EVisibility::Collapsed);
			Settings->bShowToolbarEntry = true;
			TestEqual(TEXT("The registered entry is visible when the setting is on"), Entry->Visibility.Get(), EVisibility::Visible);
		}
	}

	Settings->bShowToolbarEntry = bSaved;
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationCardDisclosureTest,
	"System.Navigation.Insights.Rewind.Card.Disclosure",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationCardDisclosureTest::RunTest(const FString& Parameters)
{
	UNavigationRewindSettings* const Settings = GetMutableDefault<UNavigationRewindSettings>();
	const bool bSavedExpanded = Settings->bCardsExpanded;
	Settings->bCardsExpanded = false;
	const TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	const TSharedRef<SNavigationViewportOverlay> Overlay = SNew(SNavigationViewportOverlay).Model(Model);
	Overlay->Title = FText::FromString(TEXT("Card title"));
	TestFalse(TEXT("Cards are collapsed by default"), Overlay->AreCardsExpanded());
	TestTrue(TEXT("Every title row has an arrow"), Overlay->CardArrows.Num() == 2);
	TestTrue(TEXT("The card has body widgets to hide"), Overlay->CardBodyWidgets.Num() > 0);
	const auto CountBodyWithVisibility = [&Overlay](EVisibility Visibility)
	{
		int32 Count = 0;
		for (const TSharedPtr<SWidget>& Widget : Overlay->CardBodyWidgets)
		{
			Count += Widget && Widget->GetVisibility() == Visibility ? 1 : 0;
		}

		return Count;
	};
	// No Slate update ran yet, so a bound visibility would still hold its default and the body would paint.
	TestEqual(TEXT("A new card shows no body before any Slate update"),
		CountBodyWithVisibility(EVisibility::Collapsed), Overlay->CardBodyWidgets.Num());

	int32 TitlesFound = 0;
	int32 TitlesInBody = 0;
	TArray<TSharedRef<SWidget>> Pending = {StaticCastSharedRef<SWidget>(Overlay)};
	while (!Pending.IsEmpty())
	{
		const TSharedRef<SWidget> Widget = Pending.Pop();
		if (Widget->GetTypeAsString() == TEXT("STextBlock")
			&& StaticCastSharedRef<STextBlock>(Widget)->GetText().ToString() == TEXT("Card title"))
		{
			++TitlesFound;
			for (TSharedPtr<SWidget> Parent = Widget->GetParentWidget(); Parent; Parent = Parent->GetParentWidget())
			{
				if (Overlay->CardBodyWidgets.Contains(Parent))
				{
					++TitlesInBody;
					break;
				}
			}
		}

		FChildren* const Children = Widget->GetChildren();
		for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
		{
			Pending.Add(Children->GetChildAt(Index));
		}
	}

	TestTrue(TEXT("The card has a title row"), TitlesFound > 0);
	TestEqual(TEXT("A collapsed card keeps its title"), TitlesInBody, 0);

	Overlay->SetCardsExpanded(true);
	TestTrue(TEXT("Expanding sets the shared setting"), Settings->bCardsExpanded);
	TestEqual(TEXT("Expanding shows the whole body"),
		CountBodyWithVisibility(EVisibility::Visible), Overlay->CardBodyWidgets.Num());
	bool bSavedInConfig = false;
	const bool bFound = GConfig->GetBool(*UNavigationRewindSettings::StaticClass()->GetPathName(),
		TEXT("bCardsExpanded"), bSavedInConfig, GetConfigFilename(Settings));
	TestTrue(TEXT("Expanding saves the setting to the user config"), bFound && bSavedInConfig);

	const TSharedRef<SNavigationViewportOverlay> SecondOverlay = SNew(SNavigationViewportOverlay).Model(Model);
	TestTrue(TEXT("A later card starts expanded with the saved setting"), SecondOverlay->AreCardsExpanded());
	int32 SecondVisible = 0;
	for (const TSharedPtr<SWidget>& Widget : SecondOverlay->CardBodyWidgets)
	{
		SecondVisible += Widget && Widget->GetVisibility() == EVisibility::Visible ? 1 : 0;
	}

	TestEqual(TEXT("A later card shows its body at once"), SecondVisible, SecondOverlay->CardBodyWidgets.Num());

	Overlay->SetCardsExpanded(false);
	TestEqual(TEXT("Collapsing hides the whole body"), CountBodyWithVisibility(EVisibility::Collapsed), Overlay->CardBodyWidgets.Num());
	TestFalse(TEXT("Collapsing clears the shared setting"), Settings->bCardsExpanded);

	Settings->bCardsExpanded = bSavedExpanded;
	Settings->SaveConfig();
	Overlay->Deactivate();
	SecondOverlay->Deactivate();
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPickDrawRangeTest,
	"System.Navigation.Insights.Rewind.Pick.DrawRange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPickDrawRangeTest::RunTest(const FString& Parameters)
{
	// The drawing covers the camera's whole cell, so picking has to reach as far as the drawing does.
	const FVector Camera(100., 500., -50.);
	const FNavigationDrawRange Range = FNavigationDrawRange::FromCamera(Camera, 1000., 5000.);
	TestTrue(TEXT("The range is centered on the camera cell"), Range.Camera.Equals(FVector(500., 500., -500.)));
	TestTrue(TEXT("The range reaches half a cell diagonal further"), FMath::IsNearlyEqual(Range.Distance, 5000. + 866.1));
	TestFalse(TEXT("No configured distance is unlimited"), FNavigationDrawRange::FromCamera(Camera, 1000., 0.).IsLimited());
	TestEqual(TEXT("A mesh without a tile grid uses the default cell"), FNavigationDrawRange::GetCellSize(0.), 1000.);
	TestEqual(TEXT("Small tiles use the smallest cell"), FNavigationDrawRange::GetCellSize(100.), 1000.);
	TestEqual(TEXT("Big tiles use their own size"), FNavigationDrawRange::GetCellSize(2500.), 2500.);

	FNavigationCursorState State;
	State.Time = 1.;
	FNavigationCursorMesh& Mesh = State.Meshes.FindOrAdd(1);
	FNavigationCursorTile& Tile = Mesh.Tiles.FindOrAdd({2, 3, 0});
	Tile.State = ENavigationTileState::Queued;
	Tile.Bounds = FBox(FVector(5400., 0., -100.), FVector(6400., 1000., 0.));
	const TArray<uint64> Meshes = {1};
	const FNavigationHoverPixelScale PixelScale;
	const FVector Direction(1., 0., 0.);
	// The tile is 5300 cm from the camera, past the 5000 cm distance but inside the drawn range.
	const auto Pick = [&State, &Meshes, &Camera, &Direction, &PixelScale](const FNavigationDrawRange& PickRange)
	{
		return SNavigationViewportOverlay::HitTest(State, Meshes, Camera, Direction, 0., 2, 2., PixelScale, nullptr, nullptr, PickRange);
	};
	TestEqual(TEXT("A tile drawn at the edge of the range can be picked"), Pick(Range).NavDataId, uint64(1));
	FNavigationDrawRange Exact;
	Exact.Camera = Camera;
	Exact.Distance = 5000.;
	TestEqual(TEXT("A range around the exact camera misses the same tile"), Pick(Exact).NavDataId, uint64(0));
	TestEqual(TEXT("An unlimited range picks the tile"), Pick(FNavigationDrawRange()).NavDataId, uint64(1));

	// Drawing and picking share ContainsTile, so they agree on every tile and on every link the tile holds.
	TestTrue(TEXT("The shared tile test keeps the drawn tile"), Range.ContainsTile(Mesh, {2, 3, 0}, Tile, FVector::ZeroVector));
	TestFalse(TEXT("The shared tile test drops the tile outside the exact range"),
		Exact.ContainsTile(Mesh, {2, 3, 0}, Tile, FVector::ZeroVector));
	FNavigationCursorTile NoBounds;
	TestFalse(TEXT("A tile without bounds is neither drawn nor picked"), Range.ContainsTile(Mesh, {0, 0, 0}, NoBounds, FVector::ZeroVector));
	return !HasAnyErrors();
}

#endif
