// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationStateModel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "NavigationRewindRenderingComponent.h"
#include "NavigationRewindSettings.h"
#include "NavigationTilesTrace.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Navigation::Rewind::GridTests
{
	/** Recorded window bounds from the yellow window lines, which draw at the navmesh draw offset. */
	static FBox GetWindowBounds(const UNavigationRewindRenderingComponent& Component)
	{
		FBox Bounds(ForceInit);
		for (const FDebugRenderSceneProxy::FDebugLine& Line : Component.GetProxyData().AuxLines)
		{
			if (Line.Color == FColor::Yellow)
			{
				Bounds += Line.Start;
				Bounds += Line.End;
			}
		}

		return Bounds.IsValid ? Bounds.ShiftBy(-Component.GetProxyData().NavMeshDrawOffset) : Bounds;
	}

	static TSharedPtr<FNavigationTilePolygons> MakePartialPolygons()
	{
		const uint16 Vertices[] = {0, 0, 10, 65535, 0, 20, 0, 65535, 15};
		const uint8 Counts[] = {3};
		const uint16 Indices[] = {0, 1, 2};
		const uint8 Areas[] = {0};
		const uint8 DetailVertexCounts[] = {0};
		const uint8 DetailTriangleCounts[] = {1};
		const uint8 DetailTriangles[] = {0, 1, 2, 0};
		FNavigationTileSnapshotPolygons Snapshot;
		Snapshot.Vertices = Vertices;
		Snapshot.Counts = Counts;
		Snapshot.Indices = Indices;
		Snapshot.Areas = Areas;
		Snapshot.DetailVertexCounts = DetailVertexCounts;
		Snapshot.DetailTriangleCounts = DetailTriangleCounts;
		Snapshot.DetailTriangles = DetailTriangles;
		return FNavigationTilesAnalyzer::DecodePolygons(
			FBox(FVector(-180., 20., 0.), FVector(-170., 30., 65535.)), 1, Snapshot);
	}

	static void AppendInfo(FNavigationStateModel& Model, double Time, const TCHAR* Row)
	{
		FNavigationStateEvent Event;
		if (FNavigationStateModel::DecodeRow(1, Time, Row, Event))
		{
			Model.Append(MoveTemp(Event));
		}
	}

	static void AppendGeometry(FNavigationStateModel& Model, const TSharedPtr<FNavigationTilePolygons>& Polygons)
	{
		FNavigationStateEvent Event;
		Event.NavDataId = 1;
		Event.Time = 1.5;
		Event.Kind = ENavigationRecordKind::Tiles;
		Event.Tile = {-2, 1, 0};
		Event.SetPolygons(Polygons);
		Model.Append(Event);
		Event.Kind = ENavigationRecordKind::ViewerWindow;
		Event.SetPolygons(nullptr);
		Event.GetOrAddRarePayload().ViewerId = 9;
		Event.GetOrAddRarePayload().WindowMax = {1, 3, 0};
		Model.Append(MoveTemp(Event));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationViewerGridHistoryTest,
	"System.Navigation.Insights.Rewind.State.ViewerGridHistory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationViewerGridHistoryTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::GridTests;
	FNavigationStateModel Model;
	AppendInfo(Model, 1., TEXT("Info: tile_size=50 recast_origin_x=100 recast_origin_y=30 recast_origin_z=-200"));
	AppendGeometry(Model, MakePartialPolygons());
	AppendInfo(Model, 3., TEXT("Info: tile_size=100 recast_origin_x=200 recast_origin_y=999 recast_origin_z=-200"));
	AppendInfo(Model, 4., TEXT("Info: tile_size=100"));
	AppendInfo(Model, 4.75, TEXT("Info: tile_size=50 recast_origin_x=100 recast_origin_y=30 recast_origin_z=-200"));
	FNavigationStateEvent Reset;
	TestTrue(TEXT("Baseline row decodes"), FNavigationStateModel::DecodeRow(1, 5., TEXT("Baseline: state=Begin"), Reset));
	Model.Append(Reset);
	AppendInfo(Model, 5.5, TEXT("Info: tile_size=50 recast_origin_x=100 recast_origin_y=30 recast_origin_z=-200"));
	TestTrue(TEXT("Removal row decodes"), FNavigationStateModel::DecodeRow(1, 6., TEXT("Lifecycle: state=Removed"), Reset));
	Model.Append(Reset);
	UNavigationRewindRenderingComponent* const Component = NewObject<UNavigationRewindRenderingComponent>();
	UNavigationRewindSettings* const Settings = NewObject<UNavigationRewindSettings>();
	Settings->Overlays = 16;
	Settings->OverlayOpacity = 1.;
	const TArray<uint64> WorldMeshes = {1};
	FNavigationCursorState State;
	Model.ReadAt(2., 1., State);
	Component->SetState(State, 1, WorldMeshes, *Settings);
	TestEqual(TEXT("Recorded fitted height permits one grid window"), Component->GetViewerWindowCount(), 1);
	if (!GetWindowBounds(*Component).IsValid)
	{
		return false;
	}

	TestEqual(TEXT("Nonzero Recast origin and inclusive maximum give exact minimum"),
		GetWindowBounds(*Component).Min, FVector(-200., 0., 10.));
	TestEqual(TEXT("Grid Y uses Recast Z and height stays fitted"),
		GetWindowBounds(*Component).Max, FVector(0., 150., 20.));
	TArray<FString> Diagnostics;
	Component->CollectDiagnostics(State, 1, WorldMeshes, *Settings, true, Diagnostics);
	const FString* const WindowLine = Diagnostics.FindByPredicate([](const FString& Line)
	{
		return Line.StartsWith(TEXT("NavigationDrawWindow "));
	});
	TestTrue(TEXT("Diagnostics report exact bounds and one fitted tile"), WindowLine
		&& WindowLine->Contains(TEXT("intersecting_polygon_tiles=1 valid_fitted_bounds=1"))
		&& WindowLine->Contains(TEXT("fitted_min=(-200,0,10) fitted_max=(0,150,20) emitted=1")));
	Model.ReadAt(3.5, 1., State);
	Component->SetState(State, 1, WorldMeshes, *Settings);
	TestEqual(TEXT("Later Info replaces grid metadata without an agent field"),
		GetWindowBounds(*Component).Min, FVector(-400., -200., 10.));
	TestTrue(TEXT("Seeks produced history checkpoints"), Model.GetKeyframeCount() > 1);
	Model.ReadAt(2., 1., State);
	Component->SetState(State, 1, WorldMeshes, *Settings);
	TestEqual(TEXT("Backward seek restores earlier grid metadata"),
		GetWindowBounds(*Component).Min, FVector(-200., 0., 10.));
	FNavigationCursorMesh& Mesh = State.Meshes[1];
	Mesh.ViewerWindows[9] = {{1, 3, 0}, {-2, 1, 0}};
	Component->SetState(State, 1, WorldMeshes, *Settings);
	TestEqual(TEXT("Reversed window minimum stays exact"),
		GetWindowBounds(*Component).Min, FVector(-200., 0., 10.));
	TestEqual(TEXT("Reversed window endpoints normalize before grid conversion"),
		GetWindowBounds(*Component).Max, FVector(0., 150., 20.));
	Mesh.ViewerWindows[9] = {{MAX_int32, MAX_int32, 0}, {MAX_int32, MAX_int32, 0}};
	FNavigationCursorTile Tile = Mesh.Tiles[FNavigationTileKey{-2, 1, 0}];
	Mesh.Tiles.Reset();
	Mesh.Tiles.Add({MAX_int32, MAX_int32, 0}, MoveTemp(Tile));
	Component->SetState(State, 1, WorldMeshes, *Settings);
	TestEqual(TEXT("Inclusive maximum widens before adding one"),
		GetWindowBounds(*Component).Min.X, -107374182500.);
	TestEqual(TEXT("Extreme single tile still spans one grid cell"),
		GetWindowBounds(*Component).GetSize().X, 50.);
	Model.ReadAt(4.5, 1., State);
	TestFalse(TEXT("Missing origin clears earlier valid grid"), State.Meshes[1].TileGrid.IsSet());
	Component->SetState(State, 1, WorldMeshes, *Settings);
	TestEqual(TEXT("Unavailable grid falls back to recorded bounds at the cursor"),
		GetWindowBounds(*Component).Min, FVector(-180., 20., 10.));
	Model.ReadAt(4.9, 1., State);
	TestTrue(TEXT("Grid is valid before the baseline reset"), State.Meshes[1].TileGrid.IsSet());
	Model.ReadAt(5.25, 1., State);
	TestFalse(TEXT("Baseline reset clears grid metadata"), State.Meshes[1].TileGrid.IsSet());
	Model.ReadAt(5.75, 1., State);
	TestTrue(TEXT("New Info restores grid metadata"), State.Meshes[1].TileGrid.IsSet());
	Component->SetState(State, 1, WorldMeshes, *Settings);
	TestEqual(TEXT("Grid without recorded fitted height draws no window"), Component->GetViewerWindowCount(), 0);
	Model.ReadAt(6.5, 1., State);
	TestFalse(TEXT("Lifecycle reset clears grid metadata"), State.Meshes[1].TileGrid.IsSet());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationViewerGridFallbackTest,
	"System.Navigation.Insights.Rewind.State.ViewerGridFallback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationViewerGridFallbackTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::GridTests;
	UNavigationRewindRenderingComponent* const Component = NewObject<UNavigationRewindRenderingComponent>();
	UNavigationRewindSettings* const Settings = NewObject<UNavigationRewindSettings>();
	Settings->Overlays = 16;
	Settings->OverlayOpacity = 1.;
	FNavigationCursorState State;
	FNavigationCursorMesh& Mesh = State.Meshes.FindOrAdd(1);
	Mesh.ViewerWindows.Add(9, {{1, 3, 0}, {-2, 1, 0}});
	Mesh.Tiles.FindOrAdd({-2, 1, 0}).Polygons = MakePartialPolygons();
	const TSharedPtr<FNavigationTilePolygons> LinkOnly = FNavigationTilesAnalyzer::DecodePolygons(
		FBox(FVector(-150., 100., -1000.), FVector(-140., 110., 1000.)), 2, FNavigationTileSnapshotPolygons());
	if (!LinkOnly)
	{
		AddError(TEXT("Link-only polygon payload failed to decode"));
		return false;
	}

	const uint64 Ids[] = {1};
	const double Starts[] = {-149.f, 101.f, 40.f};
	const double Ends[] = {-141.f, 109.f, 60.f};
	const uint8 Areas[] = {0};
	const uint8 LinkFlags[] = {1};
	const uint8 EmptyString[] = {0};
	TestTrue(TEXT("Link-only payload decodes through the recorded geometry API"),
		FNavigationTilesAnalyzer::DecodeLinks(*LinkOnly, Ids, Starts, Ends, Areas, LinkFlags, EmptyString));
	Mesh.Tiles.FindOrAdd({1, 3, 2}).Polygons = LinkOnly;
	const TSharedRef<FNavigationTilePolygons> Outside = MakeShared<FNavigationTilePolygons>();
	Outside->Bounds = FBox(FVector(-9000.), FVector(9000.));
	Outside->FittedBounds = Outside->Bounds;
	Mesh.Tiles.FindOrAdd({2, 3, 0}).Polygons = Outside;
	Mesh.Tiles.FindOrAdd({1, 4, 0}).Polygons = Outside;
	const TArray<uint64> WorldMeshes = {1};
	Component->SetState(State, 1, WorldMeshes, *Settings);
	TestEqual(TEXT("Partial and link-only tiles produce one fallback window"), Component->GetViewerWindowCount(), 1);
	if (!GetWindowBounds(*Component).IsValid)
	{
		return false;
	}

	const FBox Expected(FVector(-180., 20., 10.), FVector(-140., 110., 60.));
	TestEqual(TEXT("Fallback unions recorded in-range tile bounds without extrapolation"),
		GetWindowBounds(*Component).Min, Expected.Min);
	TestEqual(TEXT("Fallback includes other layers and link height but excludes outside tiles"),
		GetWindowBounds(*Component).Max, Expected.Max);
	TArray<FString> Diagnostics;
	Component->CollectDiagnostics(State, 1, WorldMeshes, *Settings, true, Diagnostics);
	const FString* const WindowLine = Diagnostics.FindByPredicate([](const FString& Line)
	{
		return Line.StartsWith(TEXT("NavigationDrawWindow "));
	});
	TestTrue(TEXT("Fallback diagnostic counts and bounds exclude outside tiles"), WindowLine
		&& WindowLine->Contains(TEXT("intersecting_polygon_tiles=2 valid_fitted_bounds=2"))
		&& WindowLine->Contains(TEXT("fitted_min=(-180,20,10) fitted_max=(-140,110,60) emitted=1")));
	Mesh.Tiles.Remove({-2, 1, 0});
	Component->SetState(State, 1, WorldMeshes, *Settings);
	TestEqual(TEXT("Link-only geometry supplies fallback XY from recorded tile bounds"),
		GetWindowBounds(*Component).Min, FVector(-150., 100., 40.));
	TestEqual(TEXT("Link-only geometry supplies fitted Z from recorded links"),
		GetWindowBounds(*Component).Max, FVector(-140., 110., 60.));
	const TCHAR* InvalidRows[] =
	{
		TEXT("Info: tile_size=50"),
		TEXT("Info: tile_size=50 recast_origin_y=30 recast_origin_z=-200"),
		TEXT("Info: tile_size=50 recast_origin_x=100 recast_origin_z=-200"),
		TEXT("Info: tile_size=50 recast_origin_x=100 recast_origin_y=30"),
		TEXT("Info: recast_origin_x=100 recast_origin_y=30 recast_origin_z=-200"),
		TEXT("Info: tile_size=50 recast_origin_x=bad recast_origin_y=30 recast_origin_z=-200"),
		TEXT("Info: tile_size=50 recast_origin_x=100bad recast_origin_y=30 recast_origin_z=-200"),
		TEXT("Info: tile_size=50bad recast_origin_x=100 recast_origin_y=30 recast_origin_z=-200"),
		TEXT("Info: tile_size=50 recast_origin_x=. recast_origin_y=30 recast_origin_z=-200"),
		TEXT("Info: tile_size=50 recast_origin_x=1e recast_origin_y=30 recast_origin_z=-200"),
		TEXT("Info: tile_size=50 recast_origin_x=nan recast_origin_y=30 recast_origin_z=-200"),
		TEXT("Info: tile_size=50 recast_origin_x=100 recast_origin_y=inf recast_origin_z=-200"),
		TEXT("Info: tile_size=50 recast_origin_x=100 recast_origin_y=30 recast_origin_z=-inf"),
		TEXT("Info: tile_size=nan recast_origin_x=100 recast_origin_y=30 recast_origin_z=-200"),
		TEXT("Info: tile_size=inf recast_origin_x=100 recast_origin_y=30 recast_origin_z=-200"),
		TEXT("Info: tile_size=0 recast_origin_x=100 recast_origin_y=30 recast_origin_z=-200"),
		TEXT("Info: tile_size=-50 recast_origin_x=100 recast_origin_y=30 recast_origin_z=-200")
	};
	for (const TCHAR* Row : InvalidRows)
	{
		FNavigationStateModel Model;
		AppendInfo(Model, 0.5, TEXT("Info: tile_size=50 recast_origin_x=100 recast_origin_y=30 recast_origin_z=-200"));
		FNavigationStateEvent Event;
		TestTrue(TEXT("Invalid optional grid does not reject the Info row"),
			FNavigationStateModel::DecodeRow(1, 1., Row, Event));
		Model.Append(MoveTemp(Event));
		AppendGeometry(Model, MakePartialPolygons());
		FNavigationCursorState InvalidState;
		Model.ReadAt(2., 1., InvalidState);
		TestFalse(FString::Printf(TEXT("Incomplete or invalid grid stays unavailable: %s"), Row),
			InvalidState.Meshes[1].TileGrid.IsSet());
		Component->SetState(InvalidState, 1, WorldMeshes, *Settings);
		TestEqual(TEXT("Invalid grid uses recorded partial bounds"),
			GetWindowBounds(*Component).Max, FVector(-170., 30., 20.));
	}

	FNavigationStateEvent Precise;
	TestTrue(TEXT("Info with exponent notation and fine fractional precision decodes"),
		FNavigationStateModel::DecodeRow(1, 1.,
			TEXT("Info: tile_size=5.0125000000000002e1 recast_origin_x=100.0000001 recast_origin_y=0 recast_origin_z=-200.25"), Precise));
	TestTrue(TEXT("Complete finite grid remains available"), Precise.RarePayload && Precise.RarePayload->TileGrid.IsSet());
	if (Precise.RarePayload && Precise.RarePayload->TileGrid.IsSet())
	{
		TestEqual(TEXT("Origin precision survives typed decoding"), Precise.RarePayload->TileGrid->RecastOrigin.X, 100.0000001, 1.e-9);
		TestEqual(TEXT("Scientific tile size survives typed decoding"), Precise.RarePayload->TileGrid->TileSize, 50.125);
	}

	return true;
}

#endif
