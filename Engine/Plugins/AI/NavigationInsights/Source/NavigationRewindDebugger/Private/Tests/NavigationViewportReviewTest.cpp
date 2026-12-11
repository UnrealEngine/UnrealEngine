// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationEventReadModel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "NavigationHistoricalGeometry.h"
#include "NavigationMeshActivity.h"
#include "NavigationPathfindingTrack.h"
#include "NavigationPathfindingViewModel.h"
#include "NavigationRecordingControl.h"
#include "NavigationRewindRenderingComponent.h"
#include "NavigationRewindSettings.h"
#include "NavigationTilesTrace.h"
#include "SNavigationDetails.h"
#include "SNavigationViewportOverlay.h"
#include "UObject/UObjectGlobals.h"
#include "UnrealClient.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::Navigation::Rewind::ReviewTests
{
	static FNavigationStateEvent MakeTileEvent(uint64 NavDataId, double Time, int32 X, int32 Y, ENavigationTileState State,
		bool bWithPolygons)
	{
		FNavigationStateEvent Event;
		Event.NavDataId = NavDataId;
		Event.Time = Time;
		Event.Kind = ENavigationRecordKind::Tiles;
		Event.Tile = {X, Y, 0};
		Event.TileState = State;
		if (bWithPolygons)
		{
			Event.SetPolygons(MakeShared<FNavigationTilePolygons>());
		}

		return Event;
	}

	static FNavigationPathfindingTarget MakePointTarget(int32 Index)
	{
		FNavigationPathfindingTarget Target;
		Target.Kind = ENavigationPathfindingTargetKind::Point;
		Target.Index = Index;
		return Target;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDrawRangeTest,
	"System.Navigation.Insights.Rewind.DrawDistance.Range",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationDrawRangeTest::RunTest(const FString& Parameters)
{
	FNavigationDrawRange Range;
	Range.Camera = FVector(1000., 0., 0.);
	TestFalse(TEXT("Zero distance is unlimited"), Range.IsLimited());
	TestTrue(TEXT("Unlimited range holds a far point"), Range.Contains(FVector(1.e9, 0., 0.)));
	TestTrue(TEXT("Unlimited range holds a far box"), Range.Contains(FBox(FVector(1.e8), FVector(1.e8 + 1.))));
	Range.Distance = 500.;
	TestTrue(TEXT("Limited range is limited"), Range.IsLimited());
	TestTrue(TEXT("Point inside the distance"), Range.Contains(FVector(1400., 0., 0.)));
	TestFalse(TEXT("Point outside the distance"), Range.Contains(FVector(1600., 0., 0.)));
	TestTrue(TEXT("A box is in range when its nearest corner is"),
		Range.Contains(FBox(FVector(1400., -10., -10.), FVector(9000., 10., 10.))));
	TestFalse(TEXT("A box beyond the distance is out"), Range.Contains(FBox(FVector(2000., 0., 0.), FVector(3000., 10., 10.))));
	TestTrue(TEXT("A segment passing the camera is in range even with both ends out"),
		Range.ContainsSegment(FVector(-2000., 0., 0.), FVector(4000., 0., 0.)));
	TestFalse(TEXT("A segment far from the camera is out"), Range.ContainsSegment(FVector(5000., 0., 0.), FVector(6000., 0., 0.)));
	TestEqual(TEXT("Camera cell uses floor division on X"), FNavigationDrawRange::GetCameraCell(FVector(-1., 2500., 9.), 1000.).X, -1);
	TestEqual(TEXT("Camera cell uses floor division on Y"), FNavigationDrawRange::GetCameraCell(FVector(-1., 2500., 9.), 1000.).Y, 2);
	TestEqual(TEXT("Moving inside a cell keeps the cell"), FNavigationDrawRange::GetCameraCell(FVector(10., 10., 0.), 1000.),
		FNavigationDrawRange::GetCameraCell(FVector(990., 990., 0.), 1000.));
	TestNotEqual(TEXT("Crossing a cell edge changes the cell"), FNavigationDrawRange::GetCameraCell(FVector(999., 0., 0.), 1000.),
		FNavigationDrawRange::GetCameraCell(FVector(1001., 0., 0.), 1000.));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDrawDistanceStateTest,
	"System.Navigation.Insights.Rewind.DrawDistance.ViewerWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationDrawDistanceStateTest::RunTest(const FString& Parameters)
{
	FNavigationStateModel Model;
	FNavigationStateEvent Info;
	TestTrue(TEXT("Info row decodes"), FNavigationStateModel::DecodeRow(1, 1.,
		TEXT("Info: tile_size=50 recast_origin_x=100 recast_origin_y=30 recast_origin_z=-200"), Info));
	Model.Append(Info);
	FNavigationStateEvent Event = UE::Navigation::Rewind::ReviewTests::MakeTileEvent(1, 1.5, -2, 1, ENavigationTileState::Rebuilt, true);
	const TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>();
	Polygons->Bounds = FBox(FVector(-100., 50., -10.), FVector(-50., 100., 10.));
	Polygons->FittedBounds = FBox(FVector(-100., 50., -5.), FVector(-50., 100., 5.));
	Event.SetPolygons(Polygons);
	Model.Append(Event);
	Event.Kind = ENavigationRecordKind::ViewerWindow;
	Event.SetPolygons(nullptr);
	Event.GetOrAddRarePayload().ViewerId = 9;
	Event.GetOrAddRarePayload().WindowMax = {1, 3, 0};
	Model.Append(MoveTemp(Event));
	UNavigationRewindRenderingComponent* const Component = NewObject<UNavigationRewindRenderingComponent>();
	UNavigationRewindSettings* const Settings = NewObject<UNavigationRewindSettings>();
	Settings->Overlays = 16;
	Settings->OverlayOpacity = 1.;
	const TArray<uint64> WorldMeshes = {1};
	FNavigationCursorState State;
	Model.ReadAt(2., 1., State);
	Component->SetState(State, 1, WorldMeshes, *Settings);
	const int32 UnlimitedWindows = Component->GetViewerWindowCount();
	TestEqual(TEXT("The recorded tile gives the viewer one window"), UnlimitedWindows, 1);
	FNavigationDrawRange Near;
	Near.Camera = FVector(-100., 75., 15.);
	Near.Distance = 1000.;
	Component->SetState(State, 1, WorldMeshes, *Settings, FString(), FNavigationLinkKey(), FNavigationPolygonKey(), false,
		FNavigationPolygonKey(), FNavigationLinkKey(), nullptr, nullptr, nullptr, nullptr, nullptr, Near);
	TestEqual(TEXT("A camera next to the window keeps it"), Component->GetViewerWindowCount(), UnlimitedWindows);
	FNavigationDrawRange Far = Near;
	Far.Camera = FVector(5.e6, 5.e6, 0.);
	Component->SetState(State, 1, WorldMeshes, *Settings, FString(), FNavigationLinkKey(), FNavigationPolygonKey(), false,
		FNavigationPolygonKey(), FNavigationLinkKey(), nullptr, nullptr, nullptr, nullptr, nullptr, Far);
	TestEqual(TEXT("A far camera still draws the viewer window"), Component->GetViewerWindowCount(), UnlimitedWindows);

	// A second navmesh is selected; the window of the navmesh the viewer uses stays.
	Settings->bDrawOnlySelectedNavmesh = true;
	const TArray<uint64> TwoMeshes = {1, 2};
	Component->SetState(State, 2, TwoMeshes, *Settings, FString(), FNavigationLinkKey(), FNavigationPolygonKey(), false,
		FNavigationPolygonKey(), FNavigationLinkKey(), nullptr, nullptr, nullptr, nullptr, nullptr, Far);
	TestEqual(TEXT("The viewer window of an unselected navmesh is drawn at any distance"),
		Component->GetViewerWindowCount(), UnlimitedWindows);
	TestTrue(TEXT("The window label names what it shows"), Component->GetLabels().ContainsByPredicate(
		[](const FDebugRenderSceneProxy::FText3d& Label)
		{
			return Label.Text.StartsWith(TEXT("Navmesh recording"));
		}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDrawDistanceHighlightTest,
	"System.Navigation.Insights.Rewind.DrawDistance.Highlights",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationDrawDistanceHighlightTest::RunTest(const FString& Parameters)
{
	FNavigationStateModel Model;
	FNavigationStateEvent Info;
	TestTrue(TEXT("Info row decodes"), FNavigationStateModel::DecodeRow(1, 1.,
		TEXT("Info: tile_size=50 recast_origin_x=0 recast_origin_y=0 recast_origin_z=0"), Info));
	Model.Append(Info);
	TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>();
	Polygons->Areas = {0};
	Polygons->Vertices = {FVector(0., 0., 0.), FVector(100., 0., 0.), FVector(0., 100., 0.)};
	Polygons->TriangleIndices = {0, 1, 2};
	Polygons->TrianglePolygons = {0};
	Polygons->FittedBounds = FBox(FVector(0., 0., 0.), FVector(100., 100., 0.));
	FNavigationStateEvent Snapshot = UE::Navigation::Rewind::ReviewTests::MakeTileEvent(1, 1.5, 0, 0, ENavigationTileState::Rebuilt, false);
	Snapshot.SetPolygons(Polygons);
	Model.Append(Snapshot);
	FNavigationStateEvent Window;
	Window.Kind = ENavigationRecordKind::ViewerWindow;
	Window.NavDataId = 1;
	Window.Time = 1.6;
	Window.GetOrAddRarePayload().ViewerId = 9;
	Window.GetOrAddRarePayload().WindowMax = {1, 1, 0};
	Model.Append(Window);
	UNavigationRewindRenderingComponent* const Component = NewObject<UNavigationRewindRenderingComponent>();
	UNavigationRewindSettings* const Settings = NewObject<UNavigationRewindSettings>();
	Settings->Overlays = 16;
	Settings->OverlayOpacity = 1.;
	const TArray<uint64> WorldMeshes = {1};
	FNavigationCursorState State;
	Model.ReadAt(2., 1., State);
	FNavigationPolygonKey Pinned;
	Pinned.NavDataId = 1;
	Pinned.PolygonIndex = 0;
	const auto DrawHighlight = [Component, &State, &WorldMeshes, Settings, &Pinned](const FNavigationDrawRange& Range)
	{
		Component->SetState(State, 1, WorldMeshes, *Settings, FString(), FNavigationLinkKey(), Pinned, true,
			FNavigationPolygonKey(), FNavigationLinkKey(), nullptr, nullptr, nullptr, nullptr, nullptr, Range);
		return Component->GetProxyData().AuxLines.Num();
	};
	FNavigationDrawRange Near;
	Near.Camera = FVector(50., 50., 15.);
	Near.Distance = 1000.;
	const int32 NearLines = DrawHighlight(Near);
	TestTrue(TEXT("A pinned polygon inside the distance is outlined"), NearLines > 0);
	TestEqual(TEXT("Zero distance draws the pinned polygon without a limit"), DrawHighlight(FNavigationDrawRange()), NearLines);
	FNavigationDrawRange Far = Near;
	Far.Camera = FVector(5.e6, 5.e6, 0.);
	TestEqual(TEXT("A pinned polygon beyond the distance is still outlined"), DrawHighlight(Far), NearLines);
	Pinned = FNavigationPolygonKey();
	const auto DrawHover = [Component, &State, &WorldMeshes, Settings](const FNavigationDrawRange& Range)
	{
		FNavigationPolygonKey Hovered;
		Hovered.NavDataId = 1;
		Hovered.PolygonIndex = 0;
		Component->SetState(State, 1, WorldMeshes, *Settings, FString(), FNavigationLinkKey(), Hovered, false,
			FNavigationPolygonKey(), FNavigationLinkKey(), nullptr, nullptr, nullptr, nullptr, nullptr, Range);
		return Component->GetProxyData().AuxLines.Num();
	};
	const int32 NearHoverLines = DrawHover(Near);
	TestTrue(TEXT("A hovered polygon inside the distance is outlined"), NearHoverLines > 0);
	TestEqual(TEXT("A hovered polygon beyond the distance is still outlined"), DrawHover(Far), NearHoverLines);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDrawDistancePathfindTest,
	"System.Navigation.Insights.Rewind.DrawDistance.Pathfind",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationDrawDistancePathfindTest::RunTest(const FString& Parameters)
{
	using EKind = ENavigationPathfindingTargetKind;
	FNavigationPathfindingQueryKey Key;
	Key.QueryId = 5;
	FNavigationPathfindingDrawData Data;
	Data.Query = Key;
	Data.GeometryTime = 1.;
	FNavigationPathfindingDrawLine Line;
	Line.Start = FVector(100000., 0., 0.);
	Line.End = FVector(100100., 0., 0.);
	Line.Target.Query = Key;
	Line.Target.Kind = EKind::Segment;
	Line.Target.Index = 0;
	Data.Lines.Add(Line);
	FNavigationPathfindingDrawPoint Point;
	Point.Position = Line.Start;
	Point.Target.Query = Key;
	Point.Target.Kind = EKind::Point;
	Point.Target.Index = 0;
	Data.Points.Add(Point);
	FNavigationPathfindingDrawTriangle Triangle;
	Triangle.A = Line.Start;
	Triangle.B = Line.End;
	Triangle.C = FVector(100000., 100., 0.);
	Data.Triangles.Add(Triangle);
	Data.Bounds = FBox(Line.Start, Line.End);
	UNavigationRewindRenderingComponent* const Component = NewObject<UNavigationRewindRenderingComponent>();
	UNavigationRewindSettings* const Settings = NewObject<UNavigationRewindSettings>();
	Settings->OverlayOpacity = 1.;
	FNavigationCursorState State;
	State.Time = 0.;
	FNavigationDrawRange Near;
	Near.Camera = FVector::ZeroVector;
	Near.Distance = 1000.;
	FNavigationPathfindingTarget Selected;
	Selected.Query = Key;
	const auto Draw = [Component, &State, Settings, &Near, &Selected](const FNavigationPathfindingDrawData* Selection,
		const FNavigationPathfindingDrawData* Preview, const FNavigationPathfindingTarget* Hover)
	{
		Component->SetState(State, 0, {}, *Settings, FString(), FNavigationLinkKey(), FNavigationPolygonKey(), false,
			FNavigationPolygonKey(), FNavigationLinkKey(), nullptr, Selection, Selection ? &Selected : nullptr, Preview, Hover, Near);
	};
	Draw(&Data, nullptr, nullptr);
	TestEqual(TEXT("The selected pathfind draws its whole path beyond the draw distance"), Component->GetPathfindingLines().Num(), 1);
	TestEqual(TEXT("The selected pathfind keeps its endpoint markers beyond the draw distance"),
		Component->GetPathfindingMarkers().Num(), 1);
	TestEqual(TEXT("The selected pathfind drops only its corridor fill beyond the draw distance"),
		Component->GetPathfindingMeshes().IsEmpty() ? 0 : Component->GetPathfindingMeshes()[0].Indices.Num(), 0);
	Draw(nullptr, &Data, nullptr);
	TestTrue(TEXT("An unselected preview beyond the draw distance draws nothing"), Component->GetPathfindingLines().IsEmpty());
	const FNavigationPathfindingTarget Hovered = Line.Target;
	Draw(nullptr, &Data, &Hovered);
	TestEqual(TEXT("The hovered segment draws beyond the draw distance"), Component->GetPathfindingLines().Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationLabelHitTest,
	"System.Navigation.Insights.Rewind.Labels.HitTest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationLabelHitTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::ReviewTests;
	FNavigationPlacedLabel Start;
	Start.PixelBounds = FBox2D(FVector2D(10., 10.), FVector2D(110., 30.));
	Start.Target = MakePointTarget(0);
	FNavigationPlacedLabel Overlap;
	Overlap.PixelBounds = FBox2D(FVector2D(100., 10.), FVector2D(200., 30.));
	Overlap.Target = MakePointTarget(1);
	const TArray<FNavigationPlacedLabel> Labels = {Start, Overlap};
	FNavigationPathfindingTarget Hit;
	TestTrue(TEXT("A pixel inside a label hits it"), FNavigationRewindLabelHelper::FindLabelAt(Labels, FVector2D(20., 20.), Hit));
	TestEqual(TEXT("It is the start label"), Hit.Index, 0);
	TestTrue(TEXT("A pixel in the overlap hits"), FNavigationRewindLabelHelper::FindLabelAt(Labels, FVector2D(105., 20.), Hit));
	TestEqual(TEXT("The label drawn last is on top"), Hit.Index, 1);
	TestFalse(TEXT("A pixel outside every label misses"), FNavigationRewindLabelHelper::FindLabelAt(Labels, FVector2D(300., 20.), Hit));

	struct AUTORTFM_ENABLE FTestViewport : public FRenderTarget
	{
		virtual FIntPoint GetSizeXY() const override
		{
			return FIntPoint(1920, 1080);
		}
	};
	FTestViewport First;
	FTestViewport Second;
	FTestViewport Unused;
	FNavigationRewindLabelHelper::SetPlacedLabels(&First, First.GetSizeXY(), TArray<FNavigationPlacedLabel>({Start}));
	FNavigationRewindLabelHelper::SetPlacedLabels(&Second, Second.GetSizeXY(), TArray<FNavigationPlacedLabel>({Overlap}));
	FIntPoint ViewSize;
	const TArray<FNavigationPlacedLabel>& FirstLabels = FNavigationRewindLabelHelper::GetPlacedLabels(&First, ViewSize);
	TestEqual(TEXT("A viewport keeps its own canvas size"), ViewSize, FIntPoint(1920, 1080));
	TestTrue(TEXT("Another viewport's draw keeps the first viewport's labels"),
		FNavigationRewindLabelHelper::FindLabelAt(FirstLabels, FVector2D(105., 20.), Hit) && Hit.Index == 0);
	TestTrue(TEXT("The second viewport hit-tests its own labels"), FNavigationRewindLabelHelper::FindLabelAt(
		FNavigationRewindLabelHelper::GetPlacedLabels(&Second, ViewSize), FVector2D(105., 20.), Hit) && Hit.Index == 1);
	TestTrue(TEXT("A viewport that never drew has no labels"),
		FNavigationRewindLabelHelper::GetPlacedLabels(&Unused, ViewSize).IsEmpty() && ViewSize == FIntPoint::ZeroValue);

	// Fifteen more viewports fill the 16-entry cache, so the least recently drawn of the 17 new entries is evicted.
	FTestViewport Others[15];
	for (FTestViewport& Other : Others)
	{
		FNavigationRewindLabelHelper::SetPlacedLabels(&Other, Other.GetSizeXY(), TArray<FNavigationPlacedLabel>({Start}));
	}
	TestTrue(TEXT("A full cache evicts the least recently drawn viewport"),
		FNavigationRewindLabelHelper::GetPlacedLabels(&First, ViewSize).IsEmpty());
	TestFalse(TEXT("A full cache keeps the labels of more recently drawn viewports"),
		FNavigationRewindLabelHelper::GetPlacedLabels(&Second, ViewSize).IsEmpty());
	TestFalse(TEXT("The latest draw is kept"),
		FNavigationRewindLabelHelper::GetPlacedLabels(&Others[14], ViewSize).IsEmpty());

	FNavigationRewindLabelHelper::SetPlacedLabels(&Second, FIntPoint::ZeroValue, {});
	TestTrue(TEXT("A draw without labels removes the viewport entry"),
		FNavigationRewindLabelHelper::GetPlacedLabels(&Second, ViewSize).IsEmpty() && ViewSize == FIntPoint::ZeroValue);
	for (FTestViewport& Other : Others)
	{
		FNavigationRewindLabelHelper::SetPlacedLabels(&Other, FIntPoint::ZeroValue, {});
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationLinkArcTest,
	"System.Navigation.Insights.Rewind.Link.TraversalArc",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationLinkArcTest::RunTest(const FString& Parameters)
{
	TArray<FDebugRenderSceneProxy::FDebugLine> Lines;
	const FVector Start(0., 0., 0.);
	const FVector End(400., 0., 0.);
	const FVector Offset(0., 0., 10.);
	UNavigationRewindRenderingComponent::GatherArc(Start, End, Offset, Lines);
	TestEqual(TEXT("The arc has eight pieces"), Lines.Num(), 8);
	if (Lines.Num() == 8)
	{
		TestEqual(TEXT("The arc starts at the offset start"), Lines[0].Start, Start + Offset);
		TestTrue(TEXT("The arc ends at the offset end"), Lines.Last().End.Equals(End + Offset, 0.001));
		TestTrue(TEXT("The arc rises above the straight edge"), Lines[3].End.Z > Offset.Z);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonRowWordingTest,
	"System.Navigation.Insights.Rewind.Pathfind.PolygonRowWording",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonRowWordingTest::RunTest(const FString& Parameters)
{
	FNavigationPathfindingPolygonRow Row;
	Row.Area = FText::FromString(TEXT("Default"));
	TestEqual(TEXT("A named area reads as a phrase"), Row.GetDescription().ToString(), FString(TEXT("Default area")));
	Row.FlagNames.Add(TEXT("Entered via nav link"));
	TestEqual(TEXT("A flag follows the area with a lowercase first letter"), Row.GetDescription().ToString(),
		FString(TEXT("Default area, entered via nav link")));
	Row.Area = FText::FromString(TEXT("12"));
	TestEqual(TEXT("A numeric area keeps its number"), Row.GetDescription().ToString(),
		FString(TEXT("Area 12, entered via nav link")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationLiveCardKeyTest,
	"System.Navigation.Insights.Rewind.Card.LiveKey",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationLiveCardKeyTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("A finished recording has no epoch"), SNavigationViewportOverlay::ComputeLiveCardEpoch(false, 100., 1.), static_cast<int64>(0));
	TestEqual(TEXT("A zero refresh interval has no epoch"), SNavigationViewportOverlay::ComputeLiveCardEpoch(true, 100., 0.), static_cast<int64>(0));
	TestEqual(TEXT("The epoch advances once per interval"), SNavigationViewportOverlay::ComputeLiveCardEpoch(true, 10.4, 1.),
		SNavigationViewportOverlay::ComputeLiveCardEpoch(true, 10.9, 1.));
	TestNotEqual(TEXT("The next interval has the next epoch"), SNavigationViewportOverlay::ComputeLiveCardEpoch(true, 10.9, 1.),
		SNavigationViewportOverlay::ComputeLiveCardEpoch(true, 11.1, 1.));
	SNavigationViewportOverlay::FCardKey First;
	First.Revision = 5;
	First.Time = 3.;
	SNavigationViewportOverlay::FCardKey Second = First;
	Second.Revision = 6;
	Second.Time = 3.25;
	First.ViewRange = TRange<double>(0., 3.);
	Second.ViewRange = TRange<double>(0.25, 3.25);
	const int64 Epoch = SNavigationViewportOverlay::ComputeLiveCardEpoch(true, 10.4, 1.);
	SNavigationViewportOverlay::QuantizeCardKey(First, Epoch, true);
	SNavigationViewportOverlay::QuantizeCardKey(Second, Epoch, true);
	TestTrue(TEXT("Revision, time and timeline scroll inside one interval keep the key while following the tail"), First == Second);
	SNavigationViewportOverlay::FCardKey ScrubbedLive = First;
	SNavigationViewportOverlay::FCardKey ScrolledLive = First;
	ScrubbedLive.ViewRange = TRange<double>(0., 3.);
	ScrolledLive.ViewRange = TRange<double>(1., 4.);
	SNavigationViewportOverlay::QuantizeCardKey(ScrubbedLive, Epoch, false);
	SNavigationViewportOverlay::QuantizeCardKey(ScrolledLive, Epoch, false);
	TestTrue(TEXT("A scrolling timeline inside one interval keeps the key while recording"), ScrubbedLive == ScrolledLive);
	SNavigationViewportOverlay::FCardKey Later = Second;
	SNavigationViewportOverlay::QuantizeCardKey(Later, SNavigationViewportOverlay::ComputeLiveCardEpoch(true, 11.2, 1.), true);
	TestFalse(TEXT("The next interval changes the key"), Later == Second);
	SNavigationViewportOverlay::FCardKey Scrubbed;
	Scrubbed.Time = 1.;
	SNavigationViewportOverlay::FCardKey Moved = Scrubbed;
	Moved.Time = 2.;
	SNavigationViewportOverlay::QuantizeCardKey(Scrubbed, Epoch, false);
	SNavigationViewportOverlay::QuantizeCardKey(Moved, Epoch, false);
	TestFalse(TEXT("A scrubbed cursor keeps its time in the key"), Scrubbed == Moved);
	SNavigationViewportOverlay::FCardKey Finished;
	Finished.Revision = 9;
	SNavigationViewportOverlay::FCardKey Untouched = Finished;
	SNavigationViewportOverlay::QuantizeCardKey(Finished, 0, true);
	TestTrue(TEXT("A finished recording leaves the key as it was"), Finished == Untouched);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationHistoricalGeometryTest,
	"System.Navigation.Insights.Rewind.Pathfind.HistoricalGeometry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationHistoricalGeometryTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind;
	using namespace UE::Navigation::Rewind::ReviewTests;
	FHistoricalGeometryResult Result;
	Result.TileCoordinate = FIntPoint(3, 4);
	const EHistoricalGeometryReason Reasons[] = {EHistoricalGeometryReason::NavmeshNotRecorded, EHistoricalGeometryReason::NavmeshRemoved,
		EHistoricalGeometryReason::OtherWorld, EHistoricalGeometryReason::AmbiguousLink, EHistoricalGeometryReason::TileNotRecorded,
		EHistoricalGeometryReason::TileOutsideWindow, EHistoricalGeometryReason::NoSnapshot, EHistoricalGeometryReason::ItemNotInSnapshot};
	TSet<FString> Texts;
	for (const EHistoricalGeometryReason Reason : Reasons)
	{
		Result.Reason = Reason;
		const FString Text = GetHistoricalGeometryReasonText(Result).ToString();
		TestFalse(TEXT("Every reason has a text"), Text.IsEmpty());
		Texts.Add(Text);
		if (Reason == EHistoricalGeometryReason::TileNotRecorded || Reason == EHistoricalGeometryReason::TileOutsideWindow
			|| Reason == EHistoricalGeometryReason::NoSnapshot || Reason == EHistoricalGeometryReason::ItemNotInSnapshot)
		{
			TestTrue(TEXT("Tile reasons name the tile coordinates"), Text.Contains(TEXT("(3, 4)")));
		}
	}

	TestEqual(TEXT("Every reason reads differently"), Texts.Num(), static_cast<int32>(UE_ARRAY_COUNT(Reasons)));
	Result.Reason = EHistoricalGeometryReason::Found;
	TestTrue(TEXT("A found shape has no reason text"), GetHistoricalGeometryReasonText(Result).IsEmpty());
	FNavigationCursorMesh Mesh;
	TestFalse(TEXT("Without a recorded grid there is no tile coordinate"), GetTileCoordinate(Mesh, FVector::ZeroVector).IsSet());
	Mesh.TileGrid = FNavigationRecordedTileGrid{FVector(100., 30., -200.), 50.};
	const TOptional<FIntPoint> Coordinate = GetTileCoordinate(Mesh, FVector(-120., 130., 0.));
	TestTrue(TEXT("A recorded grid gives a tile coordinate"), Coordinate.IsSet());
	if (Coordinate.IsSet())
	{
		TestEqual(TEXT("Tile X counts from the negated origin"), Coordinate->X, 0);
		TestEqual(TEXT("Tile Y counts from the negated Recast Z"), Coordinate->Y, 1);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationHistoricalGeometryLaterSnapshotTest,
	"System.Navigation.Insights.Rewind.Pathfind.HistoricalGeometryLaterSnapshot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationHistoricalGeometryLaterSnapshotTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	using namespace UE::Navigation::Rewind;
	using EKind = ENavigationPathfindingTargetKind;
	static constexpr uint64 MeshId = 80;
	static constexpr uint64 LinkId = 7;
	// Polygon 1 of a snapshot covers the pathfind's tile column (0, 0) with one triangle.
	const auto MakeSnapshot = [](double Time, int32 Layer, uint64 RefBase, int32 LinkCount)
	{
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Tiles;
		Event.NavDataId = MeshId;
		Event.Time = Time;
		Event.Tile = FNavigationTileKey{0, 0, Layer};
		Event.bPolygonChannel = true;
		TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>();
		Polygons->PolyRefBase = RefBase;
		Polygons->Areas.Init(0, 2);
		Polygons->Vertices = {FVector(-100., -100., 0.), FVector(0., -100., 0.), FVector(-100., 0., 0.)};
		Polygons->TriangleIndices = {0, 1, 2};
		Polygons->TrianglePolygons = {1};
		for (int32 Index = 0; Index < LinkCount; ++Index)
		{
			FNavigationRecordedLink& Link = Polygons->Links.AddDefaulted_GetRef();
			Link.Id = LinkId;
			Link.Start = FVector(-50., -50. - Index * 10., 0.);
			Link.End = FVector(-50., -50. - Index * 10., 100.);
		}
		Event.SetPolygons(MoveTemp(Polygons));
		return Event;
	};
	// One navmesh with a 100 cm grid and a viewer window over column (0, 0); one pathfind at time 2 through polygon 101 and link 7.
	// A reverse link traversal enters the link in column (1, 0) and leaves it in column (0, 0), where the link is stored.
	const auto MakeModel = [](FNavigationEventReadModel& Model, TArray<FNavigationStateEvent> Snapshots, bool bReverseLink,
		TArray<FPathfindingPoint> Points = TArray<FPathfindingPoint>(), TArray<uint64> Corridor = TArray<uint64>())
	{
		Model.AddMesh({::RewindDebugger::FObjectId(MeshId), 10, TEXT("LaterSnapshotMesh")});
		FPathfindingIdentity Identity;
		Identity.Id = 8;
		Identity.ObjectId = MeshId;
		Identity.WorldId = 10;
		Model.PathfindingIdentities.Add(8, Identity);
		FNavigationStateEvent Info;
		Info.Kind = ENavigationRecordKind::Info;
		Info.NavDataId = MeshId;
		Info.GetOrAddRarePayload().TileGrid = FNavigationRecordedTileGrid{FVector::ZeroVector, 100.};
		Model.StateModel.Append(Info);
		FNavigationStateEvent Window;
		Window.Kind = ENavigationRecordKind::ViewerWindow;
		Window.NavDataId = MeshId;
		Window.Time = 0.5;
		Window.Tile = FNavigationTileKey{0, 0, 0};
		Window.GetOrAddRarePayload().ViewerId = 1;
		Window.GetOrAddRarePayload().WindowMax = FNavigationTileKey{0, 0, 0};
		Model.StateModel.Append(Window);
		FPathfindingRecord Record;
		Record.Id = 1;
		Record.WorldId = 10;
		Record.NavDataId = 8;
		Record.RecordingTime = 2.;
		Record.Start = bReverseLink ? FVector(-150., -50., 0.) : FVector(-50., -50., 0.);
		Record.End = FVector(-60., -60., 0.);
		Record.Points = Points.IsEmpty() ? TArray<FPathfindingPoint>({{Record.Start, 101, LinkId}, {Record.End, 101}}) : MoveTemp(Points);
		Record.Diagnostics.Stage = ENavigationPathfindingStage::Complete;
		Record.Diagnostics.Corridor = Corridor.IsEmpty() ? TArray<uint64>({101}) : MoveTemp(Corridor);
		bool bPathfindAdded = false;
		for (FNavigationStateEvent& Snapshot : Snapshots)
		{
			if (!bPathfindAdded && Snapshot.Time > Record.RecordingTime)
			{
				FNavigationStateEvent Event;
				Event.Kind = ENavigationRecordKind::Pathfind;
				Event.Time = Record.RecordingTime;
				Event.SetPathfinding(MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(Record));
				Model.AppendNavigationEvent(Event);
				bPathfindAdded = true;
			}
			Model.StateModel.Append(MoveTemp(Snapshot));
		}
		if (!bPathfindAdded)
		{
			FNavigationStateEvent Event;
			Event.Kind = ENavigationRecordKind::Pathfind;
			Event.Time = Record.RecordingTime;
			Event.SetPathfinding(MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(Record));
			Model.AppendNavigationEvent(Event);
		}
	};
	const auto MakeTarget = [](FNavigationEventReadModel& Model, EKind Kind, uint64 ItemId)
	{
		FNavigationPathfindingTarget Target;
		Target.Query = Model.GetPathfindingViewModel().MakeKey(1);
		Target.Kind = Kind;
		Target.ItemId = ItemId;
		return Target;
	};

	{
		FNavigationEventReadModel Model;
		MakeModel(Model, {MakeSnapshot(1., 1, 200, 0), MakeSnapshot(3., 0, 100, 0)}, false);
		const FNavigationPathfindingTarget Target = MakeTarget(Model, EKind::Polygon, 101);
		const FNavigationPathfindingViewModel::FQueryPtr Query = Model.GetPathfindingViewModel().FindQuery(Target.Query);
		if (TestNotNull(TEXT("The polygon fixture records the pathfind"), Query.Get()))
		{
			const FHistoricalGeometryResult Result = FindHistoricalGeometry(Model, *Query, Target);
			TestTrue(TEXT("Another layer's snapshot does not stop the validity range lookup"),
				Result.Reason == EHistoricalGeometryReason::Found);
			TestEqual(TEXT("The polygon's own layer is used"), Result.Tile.Layer, 0);
			FNavigationPathfindingViewModel& View = Model.GetPathfindingViewModel();
			const FBox Bounds = View.GetItemBounds(Target);
			TestTrue(TEXT("Focus reaches a polygon shown through the snapshot validity range"), Bounds.IsValid != 0);
			TestTrue(TEXT("Repeated focus bounds on an unchanged recording are the same"), View.GetItemBounds(Target) == Bounds);
			Model.StateModel.Append(MakeSnapshot(4., 0, 100, 0));
			TestTrue(TEXT("Focus bounds still reach the polygon after a state append"), View.GetItemBounds(Target).IsValid != 0);
		}
	}

	{
		FNavigationEventReadModel Model;
		MakeModel(Model, {MakeSnapshot(2.5, 1, 200, 0), MakeSnapshot(3., 0, 100, 1)}, false);
		const FNavigationPathfindingTarget Target = MakeTarget(Model, EKind::Link, LinkId);
		const FNavigationPathfindingViewModel::FQueryPtr Query = Model.GetPathfindingViewModel().FindQuery(Target.Query);
		if (TestNotNull(TEXT("The link fixture records the pathfind"), Query.Get()))
		{
			const FHistoricalGeometryResult Result = FindHistoricalGeometry(Model, *Query, Target);
			TestTrue(TEXT("A later snapshot of another layer without the link is skipped"), Result.Reason == EHistoricalGeometryReason::Found);
			TestEqual(TEXT("The link comes from the tile layer that holds it"), Result.Tile.Layer, 0);
		}
	}

	{
		FNavigationEventReadModel Model;
		MakeModel(Model, {MakeSnapshot(3., 0, 100, 2)}, false);
		const FNavigationPathfindingTarget Target = MakeTarget(Model, EKind::Link, LinkId);
		const FNavigationPathfindingViewModel::FQueryPtr Query = Model.GetPathfindingViewModel().FindQuery(Target.Query);
		if (TestNotNull(TEXT("The ambiguous link fixture records the pathfind"), Query.Get()))
		{
			TestTrue(TEXT("Several matching links in the valid snapshot are ambiguous"),
				FindHistoricalGeometry(Model, *Query, Target).Reason == EHistoricalGeometryReason::AmbiguousLink);
		}
	}

	{
		FNavigationEventReadModel Model;
		MakeModel(Model, {MakeSnapshot(3., 0, 100, 1)}, true);
		const FNavigationPathfindingTarget Target = MakeTarget(Model, EKind::Link, LinkId);
		const FNavigationPathfindingViewModel::FQueryPtr Query = Model.GetPathfindingViewModel().FindQuery(Target.Query);
		if (TestNotNull(TEXT("The reverse link fixture records the pathfind"), Query.Get()))
		{
			const FHistoricalGeometryResult Result = FindHistoricalGeometry(Model, *Query, Target);
			TestTrue(TEXT("A link crossed backwards is found in the column where it is stored"),
				Result.Reason == EHistoricalGeometryReason::Found);
			TestEqual(TEXT("The reverse link resolves to its stored tile"), Result.Tile.X, 0);
		}
	}

	{
		// A second matching link appears only in a tile rebuilt after the pathfind, so it does not make the link ambiguous.
		FNavigationStateEvent RebuiltLater = MakeSnapshot(2.8, 0, 300, 1);
		RebuiltLater.Tile = FNavigationTileKey{1, 0, 0};
		FNavigationStateEvent Rebuild;
		Rebuild.Kind = ENavigationRecordKind::Tiles;
		Rebuild.NavDataId = MeshId;
		Rebuild.Time = 2.6;
		Rebuild.Tile = FNavigationTileKey{1, 0, 0};
		Rebuild.TileState = ENavigationTileState::Rebuilt;
		FNavigationStateEvent WiderWindow;
		WiderWindow.Kind = ENavigationRecordKind::ViewerWindow;
		WiderWindow.NavDataId = MeshId;
		WiderWindow.Time = 0.5;
		WiderWindow.Tile = FNavigationTileKey{1, 0, 0};
		WiderWindow.GetOrAddRarePayload().ViewerId = 2;
		WiderWindow.GetOrAddRarePayload().WindowMax = FNavigationTileKey{1, 0, 0};
		FNavigationEventReadModel Model;
		MakeModel(Model, {MoveTemp(WiderWindow), MoveTemp(Rebuild), MoveTemp(RebuiltLater), MakeSnapshot(3., 0, 100, 1)}, false);
		const FNavigationPathfindingTarget Target = MakeTarget(Model, EKind::Link, LinkId);
		const FNavigationPathfindingViewModel::FQueryPtr Query = Model.GetPathfindingViewModel().FindQuery(Target.Query);
		if (TestNotNull(TEXT("The rebuilt-tile link fixture records the pathfind"), Query.Get()))
		{
			const FHistoricalGeometryResult Result = FindHistoricalGeometry(Model, *Query, Target);
			TestTrue(TEXT("A matching link in a tile rebuilt after the pathfind is not ambiguous"),
				Result.Reason == EHistoricalGeometryReason::Found);
			TestEqual(TEXT("The link comes from the tile that kept the pathfind's shape"), Result.Tile.X, 0);
		}
	}

	{
		// A route traversal target has no link geometry from the pathfind time, so the traversal endpoints pick the link.
		FNavigationStateEvent TwoLinks = MakeSnapshot(3., 0, 100, 2);
		TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>(*TwoLinks.GetPolygonsPtr());
		Polygons->Links[1].Start = FVector(-50., -50., 0.);
		Polygons->Links[1].End = FVector(-60., -60., 0.);
		TwoLinks.SetPolygons(MoveTemp(Polygons));
		FNavigationEventReadModel Model;
		MakeModel(Model, {MoveTemp(TwoLinks)}, false);
		FNavigationPathfindingTarget Target = MakeTarget(Model, EKind::Link, LinkId);
		Target.TraversalPointIndex = 0;
		const FNavigationPathfindingViewModel::FQueryPtr Query = Model.GetPathfindingViewModel().FindQuery(Target.Query);
		if (TestNotNull(TEXT("The traversal link fixture records the pathfind"), Query.Get()))
		{
			const FHistoricalGeometryResult Result = FindHistoricalGeometry(Model, *Query, Target);
			TestTrue(TEXT("A same-ID link away from the traversal does not make the traversal ambiguous"),
				Result.Reason == EHistoricalGeometryReason::Found);
			TestEqual(TEXT("The traversal finds the link at its own endpoints"), Result.LinkIndex, 1);
		}
	}

	{
		FNavigationEventReadModel Model;
		MakeModel(Model, {MakeSnapshot(3., 0, 100, 1)}, false);
		FNavigationPathfindingTarget Target = MakeTarget(Model, EKind::Link, LinkId);
		Target.TraversalPointIndex = 0;
		const FNavigationPathfindingViewModel::FQueryPtr Query = Model.GetPathfindingViewModel().FindQuery(Target.Query);
		if (TestNotNull(TEXT("The other-geometry link fixture records the pathfind"), Query.Get()))
		{
			TestTrue(TEXT("A same-ID link away from the traversal is not shown for it"),
				FindHistoricalGeometry(Model, *Query, Target).Reason != EHistoricalGeometryReason::Found);
		}
	}

	{
		// The path crosses link 7 twice; the selected second crossing goes backwards and leaves the link in its stored column.
		FNavigationStateEvent Stored = MakeSnapshot(3., 0, 100, 1);
		TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>(*Stored.GetPolygonsPtr());
		Polygons->Links[0].Start = FVector(-60., -60., 0.);
		Polygons->Links[0].End = FVector(-150., -50., 0.);
		Polygons->Links[0].bBidirectional = true;
		Stored.SetPolygons(MoveTemp(Polygons));
		FNavigationEventReadModel Model;
		MakeModel(Model, {MoveTemp(Stored)}, false, {{FVector(-250., -50., 0.), 101, LinkId}, {FVector(-350., -50., 0.), 101},
			{FVector(-150., -50., 0.), 101, LinkId}, {FVector(-60., -60., 0.), 101}});
		FNavigationPathfindingTarget Target = MakeTarget(Model, EKind::Link, LinkId);
		Target.TraversalPointIndex = 2;
		const FNavigationPathfindingViewModel::FQueryPtr Query = Model.GetPathfindingViewModel().FindQuery(Target.Query);
		if (TestNotNull(TEXT("The repeated traversal fixture records the pathfind"), Query.Get()))
		{
			const FHistoricalGeometryResult Result = FindHistoricalGeometry(Model, *Query, Target);
			TestTrue(TEXT("The selected crossing resolves to its stored link"),
				Result.Reason == EHistoricalGeometryReason::Found);
		}
	}

	{
		// A corridor polygon with no path point on it resolves to its tile's valid snapshot by polygon id base.
		static constexpr uint64 CorridorPolyBase = 0x100b0200000000ULL;
		static constexpr uint64 CorridorPolyId = CorridorPolyBase + 1;
		FNavigationStateEvent CorridorSnapshot = MakeSnapshot(4.4, 1, CorridorPolyBase, 0);
		CorridorSnapshot.Tile = FNavigationTileKey{-11, 14, 1};
		FNavigationStateEvent CorridorWindow;
		CorridorWindow.Kind = ENavigationRecordKind::ViewerWindow;
		CorridorWindow.NavDataId = MeshId;
		CorridorWindow.Time = 4.4;
		CorridorWindow.Tile = FNavigationTileKey{-11, 14, 0};
		CorridorWindow.GetOrAddRarePayload().ViewerId = 3;
		CorridorWindow.GetOrAddRarePayload().WindowMax = FNavigationTileKey{-11, 14, 0};
		FNavigationEventReadModel Model;
		MakeModel(Model, {MakeSnapshot(1., 0, 100, 0), MoveTemp(CorridorWindow), MoveTemp(CorridorSnapshot)}, false, {}, {101, CorridorPolyId});
		const FNavigationPathfindingTarget Target = MakeTarget(Model, EKind::Polygon, CorridorPolyId);
		const FNavigationPathfindingViewModel::FQueryPtr Query = Model.GetPathfindingViewModel().FindQuery(Target.Query);
		if (TestNotNull(TEXT("The corridor polygon fixture records the pathfind"), Query.Get()))
		{
			const FHistoricalGeometryResult Result = FindHistoricalGeometry(Model, *Query, Target);
			TestTrue(TEXT("A corridor polygon with no path point resolves through the validity range"),
				Result.Reason == EHistoricalGeometryReason::Found);
			TestEqual(TEXT("Corridor polygon resolves to its recorded tile X"), Result.Tile.X, -11);
			TestEqual(TEXT("Corridor polygon resolves to its recorded tile Y"), Result.Tile.Y, 14);
			TestEqual(TEXT("Corridor polygon resolves to its recorded tile layer"), Result.Tile.Layer, 1);
			TestEqual(TEXT("Corridor polygon resolves to polygon index 1"), Result.PolygonIndex, 1);
		}
	}

	{
		// Point on a tile border: location falls on the boundary of column (0, 1) while the polygon belongs to tile (0, 0) layer 1.
		static constexpr uint64 BorderPolyBase = 0x200000ULL;
		static constexpr uint64 BorderPolyId = BorderPolyBase + 1;
		FNavigationStateEvent BorderSnapshot = MakeSnapshot(3., 1, BorderPolyBase, 0);
		BorderSnapshot.Tile = FNavigationTileKey{0, 0, 1};
		FNavigationEventReadModel Model;
		MakeModel(Model, {MoveTemp(BorderSnapshot)}, false,
			{{FVector(-50., -100., 0.), BorderPolyId, 0}, {FVector(-60., -100., 0.), BorderPolyId, 0}}, {BorderPolyId});
		const FNavigationPathfindingTarget Target = MakeTarget(Model, EKind::Polygon, BorderPolyId);
		const FNavigationPathfindingViewModel::FQueryPtr Query = Model.GetPathfindingViewModel().FindQuery(Target.Query);
		if (TestNotNull(TEXT("The border-point fixture records the pathfind"), Query.Get()))
		{
			const FHistoricalGeometryResult Result = FindHistoricalGeometry(Model, *Query, Target);
			TestTrue(TEXT("A point on a tile border resolves to the tile owning the polygon"),
				Result.Reason == EHistoricalGeometryReason::Found);
			TestEqual(TEXT("Border point resolves to the polygon owner tile X"), Result.Tile.X, 0);
			TestEqual(TEXT("Border point resolves to the polygon owner tile Y"), Result.Tile.Y, 0);
			TestEqual(TEXT("Border point resolves to the polygon owner tile layer"), Result.Tile.Layer, 1);
			TestEqual(TEXT("Border point resolves to the polygon index"), Result.PolygonIndex, 1);
		}
	}

	{
		// Same border point when the owning tile was dropped unbuilt: TileCoordinate resolves to the dropped tile, not the neighbor column.
		static constexpr uint64 DroppedPolyBase = 0x300000ULL;
		static constexpr uint64 DroppedPolyId = DroppedPolyBase + 1;
		FNavigationEventReadModel Model;
		MakeModel(Model, {MakeSnapshot(1., 0, 100, 0)}, false,
			{{FVector(-50., -100., 0.), DroppedPolyId, 0}, {FVector(-60., -100., 0.), DroppedPolyId, 0}}, {DroppedPolyId});
		TSharedRef<FNavigationPathTileDrop> Drop = MakeShared<FNavigationPathTileDrop>();
		Drop->NavDataId = MeshId;
		Drop->Coordinate = FIntPoint(0, 0);
		Drop->PolyRefMask = 0xFF;
		Drop->TileRefs = {DroppedPolyBase};
		Model.PathTileDrops.Add(Drop);
		const FNavigationPathfindingTarget Target = MakeTarget(Model, EKind::Polygon, DroppedPolyId);
		const FNavigationPathfindingViewModel::FQueryPtr Query = Model.GetPathfindingViewModel().FindQuery(Target.Query);
		if (TestNotNull(TEXT("The dropped border-point fixture records the pathfind"), Query.Get()))
		{
			const FHistoricalGeometryResult Result = FindHistoricalGeometry(Model, *Query, Target);
			TestTrue(TEXT("The dropped border polygon is not found"), Result.Reason != EHistoricalGeometryReason::Found);
			TestTrue(TEXT("The dropped border polygon names the owning tile column rather than the neighbor"),
				Result.TileCoordinate.IsSet() && Result.TileCoordinate.GetValue() == FIntPoint(0, 0));
		}
	}

	{
		// Same corridor polygon when its tile is rebuilt between the pathfind and the later snapshot must not resolve.
		static constexpr uint64 CorridorPolyBase = 0x100b0200000000ULL;
		static constexpr uint64 CorridorPolyId = CorridorPolyBase + 1;
		FNavigationStateEvent Rebuild;
		Rebuild.Kind = ENavigationRecordKind::Tiles;
		Rebuild.NavDataId = MeshId;
		Rebuild.Time = 3.0;
		Rebuild.Tile = FNavigationTileKey{-11, 14, 1};
		Rebuild.TileState = ENavigationTileState::Rebuilt;
		FNavigationStateEvent CorridorSnapshot = MakeSnapshot(4.4, 1, CorridorPolyBase, 0);
		CorridorSnapshot.Tile = FNavigationTileKey{-11, 14, 1};
		FNavigationStateEvent CorridorWindow;
		CorridorWindow.Kind = ENavigationRecordKind::ViewerWindow;
		CorridorWindow.NavDataId = MeshId;
		CorridorWindow.Time = 4.4;
		CorridorWindow.Tile = FNavigationTileKey{-11, 14, 0};
		CorridorWindow.GetOrAddRarePayload().ViewerId = 3;
		CorridorWindow.GetOrAddRarePayload().WindowMax = FNavigationTileKey{-11, 14, 0};
		FNavigationEventReadModel Model;
		MakeModel(Model, {MakeSnapshot(1., 0, 100, 0), MoveTemp(Rebuild), MoveTemp(CorridorWindow), MoveTemp(CorridorSnapshot)}, false, {}, {101, CorridorPolyId});
		const FNavigationPathfindingTarget Target = MakeTarget(Model, EKind::Polygon, CorridorPolyId);
		const FNavigationPathfindingViewModel::FQueryPtr Query = Model.GetPathfindingViewModel().FindQuery(Target.Query);
		if (TestNotNull(TEXT("The rebuilt corridor polygon fixture records the pathfind"), Query.Get()))
		{
			const FHistoricalGeometryResult Result = FindHistoricalGeometry(Model, *Query, Target);
			TestTrue(TEXT("Rebuild guard still blocks a later snapshot for a corridor polygon"),
				Result.Reason != EHistoricalGeometryReason::Found);
		}
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationMeshActivityTest,
	"System.Navigation.Insights.Rewind.MeshList.Activity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationMeshActivityTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind;
	using namespace UE::Navigation::Rewind::ReviewTests;
	TestEqual(TEXT("No activity has no text"), GetActivityText(FNavigationMeshActivity()), FString());
	TestEqual(TEXT("Both counts"), GetActivityText({14, 3}), FString(TEXT("14 pathfinds, 3 tiles rebuilt (since start)")));
	TestEqual(TEXT("One pathfind is singular"), GetActivityText({1, 0}), FString(TEXT("1 pathfind (since start)")));
	TestEqual(TEXT("One rebuilt tile is singular"), GetActivityText({0, 1}), FString(TEXT("1 tile rebuilt (since start)")));
	TestEqual(TEXT("Server label"), GetNetModeLabel(ENavigationRecordedWorldRole::DedicatedServer, 0), FString(TEXT(" (Server)")));
	TestEqual(TEXT("Listen server label"), GetNetModeLabel(ENavigationRecordedWorldRole::ListenServer, 0), FString(TEXT(" (Server)")));
	TestEqual(TEXT("Client label"), GetNetModeLabel(ENavigationRecordedWorldRole::Client, 2), FString(TEXT(" (Client 2)")));
	TestEqual(TEXT("Standalone has no label"), GetNetModeLabel(ENavigationRecordedWorldRole::Standalone, 0), FString());
	TestEqual(TEXT("Short name drops the outer path"), GetShortMeshName(TEXT("/Game/Maps/Main.Main:PersistentLevel.RecastNavMesh-Default")),
		FString(TEXT("RecastNavMesh-Default")));
	TestTrue(TEXT("A long short name is cut"), GetShortMeshName(TEXT("ThisNavMeshNameIsMuchLongerThanTheButtonAllows")).Len() <= 24);

	TArray<FNavigationMeshEntry> Entries;
	const auto AddEntry = [&Entries](uint64 Id, const TCHAR* Name, int32 Pathfinds, int32 Rebuilt)
	{
		FNavigationMeshEntry& Entry = Entries.AddDefaulted_GetRef();
		Entry.ObjectId = RewindDebugger::FObjectId(Id);
		Entry.Name = Name;
		Entry.Activity = {Pathfinds, Rebuilt};
	};
	AddEntry(1, TEXT("Quiet B"), 0, 0);
	AddEntry(2, TEXT("Busy"), 14, 3);
	AddEntry(3, TEXT("Quiet A"), 0, 0);
	AddEntry(4, TEXT("Light"), 1, 0);
	SortMeshEntries(Entries);
	TestEqual(TEXT("The busiest navmesh is first"), Entries[0].Name, FString(TEXT("Busy")));
	TestEqual(TEXT("A navmesh with less activity follows"), Entries[1].Name, FString(TEXT("Light")));
	TestEqual(TEXT("Navmeshes without activity sort by name"), Entries[2].Name, FString(TEXT("Quiet A")));
	TestEqual(TEXT("Navmeshes without activity sort by name, last"), Entries[3].Name, FString(TEXT("Quiet B")));
	Entries[0].NetLabel = TEXT(" (Client 1)");
	TestEqual(TEXT("A label is the name, the network role and the activity"), Entries[0].GetLabel(),
		FString(TEXT("Busy (Client 1) - 14 pathfinds, 3 tiles rebuilt (since start)")));
	TestEqual(TEXT("A quiet label is only the name"), Entries[2].GetLabel(), FString(TEXT("Quiet A")));

	FNavigationEventReadModel Model;
	FNavigationStateEvent Rebuilt = MakeTileEvent(1, 1., 0, 0, ENavigationTileState::Rebuilt, false);
	Model.AppendNavigationEvent(Rebuilt);
	Model.AppendNavigationEvent(MakeTileEvent(1, 1.1, 0, 0, ENavigationTileState::Rebuilt, true));
	Model.AppendNavigationEvent(MakeTileEvent(1, 1.2, 0, 0, ENavigationTileState::Queued, false));
	Rebuilt.Time = 2.;
	Model.AppendNavigationEvent(Rebuilt);
	TestEqual(TEXT("Rebuilt tile state rows count"), Model.GetMeshActivity(1).TilesRebuilt, 2);
	UE::Navigation::FPathfindingIdentity MeshSevenIdentity;
	MeshSevenIdentity.Id = 7;
	MeshSevenIdentity.ObjectId = 7;
	MeshSevenIdentity.Kind = UE::Navigation::EPathfindingOwnerKind::NavigationData;
	Model.PathfindingIdentities.Add(MeshSevenIdentity.Id, MeshSevenIdentity);
	UE::Navigation::FPathfindingRecord Record;
	Record.Id = 5;
	Record.NavDataId = 7;
	FNavigationStateEvent Pathfind;
	Pathfind.NavDataId = 7;
	Pathfind.Time = 3.;
	Pathfind.SetPathfinding(MakeShared<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Record));
	Model.AppendNavigationEvent(Pathfind);
	Model.AppendNavigationEvent(Pathfind);
	TestEqual(TEXT("A pathfind counts once"), Model.GetMeshActivity(7).Pathfinds, 1);
	TestEqual(TEXT("A navmesh without events has no activity"), Model.GetMeshActivity(99).GetTotal(), 0);

	// Real recordings name the navmesh of a query by identity id, which resolves to a different navmesh object id,
	// and the identity can arrive after the query.
	UE::Navigation::FPathfindingRecord IdentifiedRecord;
	IdentifiedRecord.Id = 6;
	IdentifiedRecord.NavDataId = 500;
	FNavigationStateEvent IdentifiedPathfind;
	IdentifiedPathfind.Time = 3.5;
	IdentifiedPathfind.SetPathfinding(MakeShared<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(IdentifiedRecord));
	Model.AppendNavigationEvent(IdentifiedPathfind);
	TestEqual(TEXT("A pathfind whose identity is unknown is not counted for another navmesh"), Model.GetMeshActivity(800).Pathfinds, 0);
	UE::Navigation::FPathfindingIdentity Identity;
	Identity.Id = 500;
	Identity.ObjectId = 800;
	Identity.Kind = UE::Navigation::EPathfindingOwnerKind::NavigationData;
	Model.PathfindingIdentities.Add(Identity.Id, Identity);
	TestEqual(TEXT("A pathfind counts for the navmesh object its identity names"), Model.GetMeshActivity(800).Pathfinds, 1);
	TestEqual(TEXT("The identity id is not a navmesh object id"), Model.GetMeshActivity(500).Pathfinds, 0);

	Model.PathfindingIdentities.Remove(500);
	FNavigationRecordedMesh Mesh;
	Mesh.ObjectId = RewindDebugger::FObjectId(7);
	Mesh.WorldId = 40;
	Mesh.Name = TEXT("Nav7");
	Model.AddMesh(Mesh);
	Mesh.ObjectId = RewindDebugger::FObjectId(1);
	Mesh.Name = TEXT("Nav1");
	Model.AddMesh(Mesh);
	TArray<FNavigationMeshEntry> Listed;
	GatherMeshEntries(Model, false, Listed);
	TestEqual(TEXT("Every recorded navmesh is listed"), Listed.Num(), 2);
	if (Listed.Num() == 2)
	{
		TestEqual(TEXT("Navmesh 1 has two rebuilds and sorts first"), Listed[0].ObjectId.GetMainId(), static_cast<uint64>(1));
		TestEqual(TEXT("Navmesh 7 has one pathfind"), Listed[1].Activity.Pathfinds, 1);
	}

	Model.Reset();
	TestEqual(TEXT("A new recording starts the counts again"), Model.GetMeshActivity(1).GetTotal(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationMeshSyncTest,
	"System.Navigation.Insights.Rewind.MeshList.Sync",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationMeshSyncTest::RunTest(const FString& Parameters)
{
	FNavigationMeshSyncGuard Guard;
	TestFalse(TEXT("A track that is not a navmesh is not applied"), Guard.ShouldApplyTrackSelection(0, 0));
	TestTrue(TEXT("A track change to another navmesh is applied"), Guard.ShouldApplyTrackSelection(5, 0));
	TestFalse(TEXT("The same track is not applied twice"), Guard.ShouldApplyTrackSelection(5, 0));
	TestFalse(TEXT("A track that already is the selection is not applied"), Guard.ShouldApplyTrackSelection(6, 6));

	FNavigationMeshSyncGuard Picked;
	TestTrue(TEXT("A pick tells the Rewind Debugger while its track differs"), Picked.NotePick(8, 5));
	TestFalse(TEXT("The Rewind Debugger's track change to the pick does not come back"), Picked.ShouldApplyTrackSelection(8, 8));
	TestFalse(TEXT("A pick of the navmesh that is already the track needs no message"), Picked.NotePick(8, 8));
	TestFalse(TEXT("A pick of no navmesh is ignored"), Picked.NotePick(0, 8));

	const TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	const FNavigationPathfindingTrack OwnerTrack(Model, RewindDebugger::FObjectId(8), TOptional<uint64>(42));
	TestEqual(TEXT("The pathfinding owner track has the same associated mesh ID"), OwnerTrack.GetUObjectId(), uint64(8));
	TestTrue(TEXT("Picking the mesh while its pathfinding owner track is selected publishes the selection"),
		Picked.NotePick(8, UE::Navigation::Rewind::GetMeshTrackIdForPick(&OwnerTrack)));

	FNavigationMeshSyncGuard Refused;
	Refused.ShouldApplyTrackSelection(5, 0);
	TestTrue(TEXT("The dropdown picks another navmesh"), Refused.NotePick(8, 5));
	TestFalse(TEXT("A track that stays unchanged after the pick does not undo the pick"), Refused.ShouldApplyTrackSelection(5, 8));

	FNavigationMeshSyncGuard Moved;
	Moved.NotePick(8, 0);
	TestEqual(TEXT("The picked navmesh is the current one"), Moved.LastSyncedId, static_cast<uint64>(8));
	TestFalse(TEXT("The track following the pick keeps it"), Moved.ShouldApplyTrackSelection(8, 8));
	TestEqual(TEXT("The pick is kept while the track is the navmesh"), Moved.LastSyncedId, static_cast<uint64>(8));
	TestFalse(TEXT("Selecting something that is not a navmesh selects no navmesh"), Moved.ShouldApplyTrackSelection(0, 8));
	TestEqual(TEXT("Nothing is checked after the user picked another object"), Moved.LastSyncedId, static_cast<uint64>(0));
	TestTrue(TEXT("Returning to the navmesh track applies it again"), Moved.ShouldApplyTrackSelection(8, 0));
	TestEqual(TEXT("The navmesh is the current pick again"), Moved.LastSyncedId, static_cast<uint64>(8));

	FNavigationMeshSyncGuard Waiting;
	Waiting.NotePick(8, 0);
	TestFalse(TEXT("A track that has not changed yet does not clear a fresh pick"), Waiting.ShouldApplyTrackSelection(0, 8));
	TestEqual(TEXT("The fresh pick is kept"), Waiting.LastSyncedId, static_cast<uint64>(8));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationUsedMeshTest,
	"System.Navigation.Insights.Rewind.MeshList.Used",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationUsedMeshTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind;
	using namespace UE::Navigation::Rewind::ReviewTests;
	FNavigationEventReadModel Model;
	TestFalse(TEXT("A recording without navmeshes has none in use"), Model.HasUsedMesh());
	Model.AppendNavigationEvent(MakeTileEvent(30, 4., 0, 0, ENavigationTileState::Idle, false));
	Model.AppendNavigationEvent(MakeTileEvent(31, 4., 0, 0, ENavigationTileState::Dirty, false));
	Model.AppendNavigationEvent(MakeTileEvent(32, 4., 0, 0, ENavigationTileState::Rebuilt, true));
	TestTrue(TEXT("A navmesh with a built tile is used"), Model.GetMeshActivity(30).IsUsed());
	TestFalse(TEXT("A navmesh with only a dirty tile is not used"), Model.GetMeshActivity(31).IsUsed());
	TestTrue(TEXT("A navmesh with a polygon snapshot is used"), Model.GetMeshActivity(32).IsUsed());
	TestFalse(TEXT("A navmesh without events is not used"), Model.GetMeshActivity(99).IsUsed());
	TestFalse(TEXT("A used navmesh that is not listed does not enable the toolbar"), Model.HasUsedMesh());

	FNavigationRecordedMesh Mesh;
	Mesh.ObjectId = RewindDebugger::FObjectId(31);
	Mesh.Name = TEXT("Empty");
	Model.AddMesh(Mesh);
	TestFalse(TEXT("An empty navmesh does not enable the toolbar"), Model.HasUsedMesh());
	Mesh.ObjectId = RewindDebugger::FObjectId(30);
	Mesh.Name = TEXT("Tiled");
	Model.AddMesh(Mesh);
	TestTrue(TEXT("A navmesh with tiles enables the toolbar"), Model.HasUsedMesh());
	Mesh.ObjectId = RewindDebugger::FObjectId(800);
	Mesh.Name = TEXT("Pathfound");
	Model.AddMesh(Mesh);

	UE::Navigation::FPathfindingRecord Record;
	Record.Id = 6;
	Record.NavDataId = 500;
	FNavigationStateEvent Pathfind;
	Pathfind.Time = 5.;
	Pathfind.SetPathfinding(MakeShared<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Record));
	Model.AppendNavigationEvent(Pathfind);
	UE::Navigation::FPathfindingIdentity Identity;
	Identity.Id = 500;
	Identity.ObjectId = 800;
	Identity.Kind = UE::Navigation::EPathfindingOwnerKind::NavigationData;
	Model.PathfindingIdentities.Add(Identity.Id, Identity);
	TArray<FNavigationMeshEntry> UsedOnly;
	GatherMeshEntries(Model, false, UsedOnly, true);
	TestEqual(TEXT("The tiled navmesh and the pathfound one are listed, the empty one is not"), UsedOnly.Num(), 2);
	TestFalse(TEXT("The empty navmesh is hidden"), UsedOnly.ContainsByPredicate([](const FNavigationMeshEntry& Entry)
	{
		return Entry.ObjectId.GetMainId() == 31;
	}));
	if (UsedOnly.Num() == 2)
	{
		TestEqual(TEXT("The navmesh with a pathfind is busiest and first"), UsedOnly[0].ObjectId.GetMainId(), static_cast<uint64>(800));
	}

	TArray<FNavigationMeshEntry> All;
	GatherMeshEntries(Model, false, All);
	TestEqual(TEXT("Without the filter every navmesh is listed"), All.Num(), 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationUsedMeshActiveTilesTest,
	"System.Navigation.Insights.Rewind.MeshList.UsedByActiveTiles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationUsedMeshActiveTilesTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind;
	FNavigationEventReadModel Model;
	FNavigationStateEvent Built;
	TestTrue(TEXT("The recording-start Info row decodes"), FNavigationStateModel::DecodeRow(40, 1.,
		TEXT("Info: name=Static class=RecastNavMesh agent=Default locked=0 active_tiles=12 max_tiles=64"), Built));
	TestEqual(TEXT("The Info row carries the built tile count"), Built.RarePayload ? Built.RarePayload->ActiveTiles : -1, 12);
	FNavigationStateEvent Empty;
	TestTrue(TEXT("An Info row of an empty navmesh decodes"), FNavigationStateModel::DecodeRow(41, 1.,
		TEXT("Info: name=Empty class=RecastNavMesh agent=Default locked=0 active_tiles=0 max_tiles=64"), Empty));
	TestEqual(TEXT("The Info row carries a zero tile count"), Empty.RarePayload ? Empty.RarePayload->ActiveTiles : -1, 0);

	Model.AppendNavigationEvent(Built);
	Model.AppendNavigationEvent(Empty);
	TestTrue(TEXT("A navmesh whose only evidence is the recording-start tile count is used"),
		Model.GetMeshActivity(40).IsUsed());
	TestFalse(TEXT("A navmesh with no built tiles at recording start is not used"),
		Model.GetMeshActivity(41).IsUsed());

	FNavigationRecordedMesh Mesh;
	Mesh.ObjectId = RewindDebugger::FObjectId(41);
	Mesh.Name = TEXT("Empty");
	Model.AddMesh(Mesh);
	TestFalse(TEXT("An empty navmesh does not enable the toolbar"), Model.HasUsedMesh());
	Mesh.ObjectId = RewindDebugger::FObjectId(40);
	Mesh.Name = TEXT("Static");
	Model.AddMesh(Mesh);
	TestTrue(TEXT("A static navmesh with no rebuilds enables the toolbar"), Model.HasUsedMesh());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationSharedAttributionTest,
	"System.Navigation.Insights.Rewind.MeshList.SharedAttribution",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationSharedAttributionTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind;
	FNavigationEventReadModel Model;
	const auto AddIdentity = [&Model](uint64 IdentityId, uint64 ObjectId)
	{
		UE::Navigation::FPathfindingIdentity Identity;
		Identity.Id = IdentityId;
		Identity.ObjectId = ObjectId;
		Identity.Kind = UE::Navigation::EPathfindingOwnerKind::NavigationData;
		Model.PathfindingIdentities.Add(Identity.Id, Identity);
	};
	const auto AddPathfind = [&Model](uint64 QueryId, uint64 NavDataId, double Time)
	{
		UE::Navigation::FPathfindingRecord Record;
		Record.Id = QueryId;
		Record.NavDataId = NavDataId;
		FNavigationStateEvent Event;
		Event.Time = Time;
		Event.SetPathfinding(MakeShared<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Record));
		Model.AppendNavigationEvent(Event);
	};
	AddIdentity(500, 800);
	AddIdentity(501, 900);
	AddPathfind(1, 500, 1.);
	AddPathfind(2, 500, 1.1);
	AddPathfind(3, 501, 1.2);
	AddPathfind(4, 0, 1.3);

	FNavigationPathfindingViewModel View(Model);
	View.Refresh();
	const auto CountInScope = [&View](uint64 NavmeshObjectId)
	{
		FNavigationPathfindingScope Scope;
		Scope.NavmeshObjectId = NavmeshObjectId;
		TArray<FNavigationPathfindingViewModel::FQueryPtr> Queries;
		View.ReadQueries(Scope, Queries);
		return Queries.Num();
	};
	TestEqual(TEXT("The activity count of navmesh 800 is the identity-resolved count"), Model.GetMeshActivity(800).Pathfinds, 2);
	TestEqual(TEXT("The panel lists the same pathfinds for navmesh 800 as the activity counts"), CountInScope(800), 2);
	TestEqual(TEXT("The activity count of navmesh 900"), Model.GetMeshActivity(900).Pathfinds, 1);
	TestEqual(TEXT("The panel lists the same pathfinds for navmesh 900 as the activity counts"), CountInScope(900), 1);
	TestEqual(TEXT("A mesh-less pathfind counts for no navmesh"), Model.GetMeshActivity(0).Pathfinds, 0);
	TestEqual(TEXT("All recorded navmeshes lists every pathfind, the mesh-less one included"), CountInScope(0), 4);
	TestEqual(TEXT("An unrelated navmesh lists none"), CountInScope(12345), 0);
	TestEqual(TEXT("The shared resolver maps an identity to its navmesh object"), Model.ResolvePathfindNavmesh(500), static_cast<uint64>(800));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationMeshDropdownTest,
	"System.Navigation.Insights.Rewind.MeshList.DropdownUsedAndSelected",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationMeshDropdownTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind;
	using namespace UE::Navigation::Rewind::ReviewTests;
	FNavigationEventReadModel Model;
	Model.AppendNavigationEvent(MakeTileEvent(30, 4., 0, 0, ENavigationTileState::Rebuilt, true));
	FNavigationRecordedMesh Mesh;
	Mesh.ObjectId = RewindDebugger::FObjectId(30);
	Mesh.Name = TEXT("Used");
	Model.AddMesh(Mesh);
	Mesh.ObjectId = RewindDebugger::FObjectId(31);
	Mesh.Name = TEXT("Unused");
	Model.AddMesh(Mesh);
	Mesh.ObjectId = RewindDebugger::FObjectId(32);
	Mesh.Name = TEXT("Other unused");
	Model.AddMesh(Mesh);

	TArray<FNavigationMeshEntry> Entries;
	GatherMeshEntries(Model, false, Entries, true, 0);
	TestEqual(TEXT("Only the used navmesh is listed when nothing is selected"), Entries.Num(), 1);
	GatherMeshEntries(Model, false, Entries, true, 31);
	TestEqual(TEXT("The selected unused navmesh is listed with the used one"), Entries.Num(), 2);
	TestTrue(TEXT("The selected navmesh is in the list"), Entries.ContainsByPredicate([](const FNavigationMeshEntry& Entry)
	{
		return Entry.ObjectId.GetMainId() == 31;
	}));
	TestFalse(TEXT("Other unused navmeshes stay hidden"), Entries.ContainsByPredicate([](const FNavigationMeshEntry& Entry)
	{
		return Entry.ObjectId.GetMainId() == 32;
	}));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationMeshSharedChoicesTest,
	"System.Navigation.Insights.Rewind.MeshList.SharedChoices",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationMeshSharedChoicesTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind;
	using namespace UE::Navigation::Rewind::ReviewTests;
	FNavigationEventReadModel Model;
	const FNavigationNativeWorldObservation Native{1, ENavigationRecordedWorldRole::Client, true};
	Model.SetWorldMetadata({1, TEXT("Native"), ENavigationRecordedWorldRole::Client});
	Model.SetWorldMetadata({2, TEXT("Server"), ENavigationRecordedWorldRole::DedicatedServer});
	Model.SetWorldMetadata({3, TEXT("Editor"), ENavigationRecordedWorldRole::Standalone});
	Model.AddMesh({RewindDebugger::FObjectId(101), 2, TEXT("ServerUsed")});
	Model.AddMesh({RewindDebugger::FObjectId(102), 2, TEXT("ServerUnused")});
	Model.AddMesh({RewindDebugger::FObjectId(201), 3, TEXT("EditorUsed")});
	FNavigationStateEvent Info;
	Info.NavDataId = 101;
	Info.Time = 1.;
	Info.Message = TEXT("Info: name=ServerUsed");
	Model.AppendNavigationEvent(Info);
	// A recorded row without tiles makes the navmesh part of its world, but not used.
	Info.NavDataId = 102;
	Info.Message = TEXT("Info: name=ServerUnused");
	Model.AppendNavigationEvent(Info);
	Model.AppendNavigationEvent(MakeTileEvent(101, 2., 0, 0, ENavigationTileState::Rebuilt, true));
	Model.AppendNavigationEvent(MakeTileEvent(201, 2., 0, 0, ENavigationTileState::Rebuilt, true));
	Model.CommitWorldSelection(Model.GetSessionGeneration(), Native);
	TestEqual(TEXT("The server world is selected"), Model.GetWorldSelection().WorldId, uint64(2));

	const auto Contains = [](const TArray<FNavigationMeshEntry>& Entries, uint64 MeshId)
	{
		return Entries.ContainsByPredicate([MeshId](const FNavigationMeshEntry& Entry)
		{
			return Entry.ObjectId.GetMainId() == MeshId;
		});
	};

	TArray<FNavigationMeshEntry> Entries;
	GatherNavmeshChoices(Model, 0, Entries);
	TestEqual(TEXT("Only the used navmesh of the selected world is listed"), Entries.Num(), 1);
	TestTrue(TEXT("The used server navmesh is listed"), Contains(Entries, 101));
	TestFalse(TEXT("A used navmesh of another world is not listed"), Contains(Entries, 201));
	GatherNavmeshChoices(Model, 102, Entries);
	TestEqual(TEXT("The selected unused navmesh is listed with the used one"), Entries.Num(), 2);
	TestTrue(TEXT("The selected navmesh is in the list"), Contains(Entries, 102));

	// Both dropdowns call the same function, so the toolbar's list and the details list are equal for one selection.
	TArray<FNavigationMeshEntry> Again;
	GatherNavmeshChoices(Model, 102, Again);
	TestEqual(TEXT("Two calls give the same entry count"), Again.Num(), Entries.Num());
	for (int32 Index = 0; Index < FMath::Min(Again.Num(), Entries.Num()); ++Index)
	{
		TestEqual(TEXT("Two calls give the same entries in the same order"), Again[Index].ObjectId.GetMainId(), Entries[Index].ObjectId.GetMainId());
		TestEqual(TEXT("Two calls give the same labels"), Again[Index].GetLabel(), Entries[Index].GetLabel());
	}
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationMeshDumpLineTest,
	"System.Navigation.Insights.Rewind.MeshList.DumpLine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationMeshDumpLineTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind;
	FNavigationEventReadModel Model;
	FNavigationStateEvent Info;
	TestTrue(TEXT("The Info row decodes"), FNavigationStateModel::DecodeRow(40, 1.,
		TEXT("Info: name=Static class=RecastNavMesh agent=Default locked=0 active_tiles=12 max_tiles=64"), Info));
	Model.AppendNavigationEvent(Info);
	FNavigationRecordedMesh Mesh;
	Mesh.ObjectId = RewindDebugger::FObjectId(40);
	Mesh.Name = TEXT("Static");
	Model.AddMesh(Mesh);
	TestEqual(TEXT("The last active tile count is stored per navmesh"), Model.GetLastActiveTiles(40), 12);
	TestEqual(TEXT("A navmesh without an Info row has no count"), Model.GetLastActiveTiles(41), static_cast<int32>(INDEX_NONE));

	TArray<FNavigationMeshEntry> Entries;
	GatherMeshEntries(Model, false, Entries);
	if (!TestEqual(TEXT("The navmesh is listed"), Entries.Num(), 1))
	{
		return false;
	}

	TestEqual(TEXT("The line names every field"), FormatMeshDumpLine(Model, Entries[0], 3),
		FString(TEXT("NavigationMesh mesh=40 name=Static active_tiles=12 has_tiles=1 pathfinds=0 tiles_rebuilt=0 polygon_snapshots=3 used=1")));
	Model.Reset();
	TestEqual(TEXT("A new recording clears the stored count"), Model.GetLastActiveTiles(40), static_cast<int32>(INDEX_NONE));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationRecordingStatusTextTest,
	"System.Navigation.Insights.Rewind.Details.RecordingStatusText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationRecordingStatusTextTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("Snapshots are counted"), SNavigationDetails::GetCompletedRecordingFacts(12).ToString(),
		FString(TEXT("Recorded 12 tile snapshots.")));
	TestEqual(TEXT("One snapshot is singular"), SNavigationDetails::GetCompletedRecordingFacts(1).ToString(),
		FString(TEXT("Recorded 1 tile snapshot.")));
	TestEqual(TEXT("An empty recording says so"), SNavigationDetails::GetCompletedRecordingFacts(0).ToString(),
		FString(TEXT("No polygons recorded.")));
	TestEqual(TEXT("The badge of a recording with polygons"), SNavigationDetails::GetCompletedRecordingWord(3).ToString(), FString(TEXT("Recorded")));
	TestNotEqual(TEXT("The badge of an empty recording is not Waiting"), SNavigationDetails::GetCompletedRecordingWord(0).ToString(),
		FString(TEXT("Waiting")));
	FNavigationPolygonControlStatus Status;
	Status.State = ENavigationPolygonControlState::Armed;
	const FString Armed = SNavigationDetails::GetNextRecordingText(Status).ToString();
	TestTrue(TEXT("The switch state is a separate line for the next recording"), Armed.StartsWith(TEXT("Next recording:")));
	TestTrue(TEXT("It tells that recording starts with Rewind Debugger"), Armed.Contains(TEXT("starts when Rewind Debugger starts recording")));
	Status.State = ENavigationPolygonControlState::Unknown;
	Status.bDesiredEnabled = false;
	TestTrue(TEXT("An unasked switch that is off says polygons are not recorded"),
		SNavigationDetails::GetNextRecordingText(Status).ToString().Contains(TEXT("not recorded")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDrawDistanceDefaultTest,
	"System.Navigation.Insights.Rewind.DrawDistance.Default",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationDrawDistanceDefaultTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* const Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("NavigationRewind.DrawDistanceMeters"));
	if (TestNotNull(TEXT("The draw distance is a console variable"), Variable))
	{
		const float Saved = Variable->GetFloat();
		Variable->Set(50.f, ECVF_SetByCode);
		TestEqual(TEXT("50 meters is 5000 centimeters, the engine's navigation draw distance"),
			FNavigationDrawRange::GetConfiguredDistance(), 5000.);
		Variable->Set(0.f, ECVF_SetByCode);
		TestEqual(TEXT("0 is unlimited"), FNavigationDrawRange::GetConfiguredDistance(), 0.);
		Variable->Set(Saved, ECVF_SetByCode);
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationCardFirstFrameTest,
	"System.Navigation.Insights.Rewind.Card.FirstFrame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationCardFirstFrameTest::RunTest(const FString& Parameters)
{
	using ETab = SNavigationViewportOverlay::ECardTab;
	const TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	FNavigationScopedCardExpansion ExpandCards(true);
	const TSharedRef<SNavigationViewportOverlay> Overlay = SNew(SNavigationViewportOverlay).Model(Model);
	const auto CountAttachedPanels = [&Overlay]()
	{
		int32 Attached = 0;
		for (const TSharedPtr<SVerticalBox>& Panel : Overlay->TabPanels)
		{
			Attached += Panel->GetParentWidget().IsValid() ? 1 : 0;
		}

		return Attached;
	};
	TestEqual(TEXT("Only the selected tab's panel is in the card"), CountAttachedPanels(), 1);
	TestTrue(TEXT("The hosted panel is the selected tab's"),
		&Overlay->TabHost->GetChildren()->GetChildAt(0).Get()
			== Overlay->TabPanels[static_cast<int32>(Overlay->GetSelectedTab())].Get());
	Overlay->PolygonTab = ETab::Tile;
	Overlay->SyncTabHost();
	TestEqual(TEXT("Switching tabs swaps the panel instead of adding one"), CountAttachedPanels(), 1);
	TestTrue(TEXT("The new tab's panel is hosted"),
		&Overlay->TabHost->GetChildren()->GetChildAt(0).Get() == Overlay->TabPanels[static_cast<int32>(ETab::Tile)].Get());

	const TSharedRef<SNavigationDisclosure> Disclosure = SNew(SNavigationDisclosure).Heading(FText::FromString(TEXT("Engine details")))
		[SNew(STextBlock).Text(FText::FromString(TEXT("Engine row")))];
	TestFalse(TEXT("A new disclosure is collapsed before any Slate update"), Disclosure->IsExpanded());
	Disclosure->SlatePrepass(1.f);
	const float CollapsedHeight = Disclosure->GetDesiredSize().Y;
	Disclosure->SetExpanded(true);
	Disclosure->SlatePrepass(1.f);
	TestTrue(TEXT("Expanding adds the body's height"), Disclosure->GetDesiredSize().Y > CollapsedHeight);
	Disclosure->SetExpanded(false);
	Disclosure->SlatePrepass(1.f);
	TestEqual(TEXT("Collapsing removes the body's height"), Disclosure->GetDesiredSize().Y, CollapsedHeight);
	Overlay->Deactivate();
	return !HasAnyErrors();
}

#endif
