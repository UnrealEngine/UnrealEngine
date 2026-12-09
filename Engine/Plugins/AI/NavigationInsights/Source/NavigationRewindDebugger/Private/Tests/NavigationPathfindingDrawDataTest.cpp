// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationPathfindingDrawData.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Navigation/NavigationTypes.h"
#include "Misc/AutomationTest.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationEventReadModel.h"
#include "NavigationRewindRenderingComponent.h"
#include "NavigationRewindSettings.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNavigationPathfindingDrawDataTest,
	"System.Navigation.Insights.Pathfinding.Geometry",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

void FNavigationPathfindingDrawDataTest::GetTests(TArray<FString>& OutNames, TArray<FString>& OutCommands) const
{
	const TCHAR* Cases[] = {TEXT("Drawing"), TEXT("Extents"), TEXT("TimeWorldCache"), TEXT("Picking"), TEXT("HistoricalCorridor"), TEXT("RecordedLink"), TEXT("SegmentSelection"), TEXT("PreviewDrawing"), TEXT("LinkTraversal"), TEXT("PathPinnedTile"), TEXT("PathPinnedBackdated")};
	for (const TCHAR* Case : Cases)
	{
		OutNames.Add(Case);
		OutCommands.Add(Case);
	}
}

bool FNavigationPathfindingDrawDataTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	using EKind = ENavigationPathfindingTargetKind;
	FNavigationEventReadModel Model;
	FPathfindingRecord Query;
	Query.Id = 1;
	Query.WorldId = 10;
	Query.RecordingTime = 2.;
	Query.AgentRadius = 40.f;
	Query.Start = FVector::ZeroVector;
	Query.End = FVector(300., 0., 0.);
	Query.Points = {{Query.Start, 100, 0, 0}, {FVector(200., 0., 0.), 101, 0, 0}};
	Query.Result = static_cast<uint8>(ENavigationQueryResult::Fail);
	Query.bPartial = true;
	Query.Diagnostics.Stage = ENavigationPathfindingStage::Complete;
	Query.Diagnostics.Extent = FVector(10., 20., 30.);
	Query.Diagnostics.Corridor = {100, 101};
	const auto Append = [&Model](const FPathfindingRecord& Record)
	{
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Pathfind;
		Event.Time = Record.RecordingTime;
		Event.SetPathfinding(MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(Record));
		Model.AppendNavigationEvent(Event);
	};
	Append(Query);
	FNavigationPathfindingViewModel& View = Model.GetPathfindingViewModel();
	View.SelectQuery(View.MakeKey(1), false);
	TSharedPtr<const FNavigationPathfindingDrawData> Data = View.GetDrawData(10, 10.);
	if (!TestTrue(TEXT("Retained pathfind produces drawing data"), Data.IsValid()))
	{
		return false;
	}
	FNavigationPathfindingDrawData Equivalent = *Data;
	TestTrue(TEXT("A rebuilt cache with identical pick geometry preserves a click"), Data->HasSamePickGeometry(Equivalent));
	if (!Equivalent.Points.IsEmpty())
	{
		Equivalent.Points[0].Position += FVector(1., 0., 0.);
		TestFalse(TEXT("Changed marker geometry invalidates the captured click"), Data->HasSamePickGeometry(Equivalent));
	}

	if (Parameters == TEXT("LinkTraversal"))
	{
		FNavigationRecordedLink Unassigned;
		Unassigned.Start = Query.Points[0].Location;
		Unassigned.End = Query.Points[1].Location;
		TestFalse(TEXT("Ordinary zero-ID segments are not link traversals"),
			FNavigationPathfindingDrawData::IsLinkOnPath(Query, Unassigned));
		Query.Points[0].Flags = RECAST_STRAIGHTPATH_OFFMESH_CONNECTION;
		TestTrue(TEXT("Flagged zero-ID links retain their endpoint-matched geometry"),
			FNavigationPathfindingDrawData::IsLinkOnPath(Query, Unassigned));
		FNavigationRecordedLink Link;
		Link.Id = 900;
		Link.Start = FVector::ZeroVector;
		Link.End = FVector(200., 0., 0.);
		TestTrue(TEXT("Matching identity and endpoints identify a point traversal"),
			FNavigationPathfindingDrawData::IsLinkTraversal(Link, 900, Link.Start, Link.End));
		TestFalse(TEXT("An unrelated point link with the same ID is rejected"),
			FNavigationPathfindingDrawData::IsLinkTraversal(Link, 900, FVector(0., 100., 0.), FVector(200., 100., 0.)));
		TestFalse(TEXT("One-way traversal rejects reversed endpoints"),
			FNavigationPathfindingDrawData::IsLinkTraversal(Link, 900, Link.End, Link.Start));
		Link.bBidirectional = true;
		TestTrue(TEXT("Bidirectional traversal accepts reversed endpoints"),
			FNavigationPathfindingDrawData::IsLinkTraversal(Link, 900, Link.End, Link.Start));
		Link.bSegment = true;
		Link.SecondaryStart = FVector(0., 100., 0.);
		Link.SecondaryEnd = FVector(200., 100., 0.);
		TestTrue(TEXT("Segment traversal accepts positions within its recorded width"),
			FNavigationPathfindingDrawData::IsLinkTraversal(Link, 900, FVector(0., 50., 0.), FVector(200., 75., 0.)));
		TestFalse(TEXT("Segment traversal rejects a different identity"),
			FNavigationPathfindingDrawData::IsLinkTraversal(Link, 901, Link.Start, Link.End));
		TestFalse(TEXT("Segment traversal rejects positions outside its width"),
			FNavigationPathfindingDrawData::IsLinkTraversal(Link, 900, FVector(0., 150., 0.), FVector(200., 150., 0.)));
		Link.Start = FVector::ZeroVector;
		Link.SecondaryStart = FVector(1000., 0., 0.);
		Link.End = FVector(20., 10., 0.);
		Link.SecondaryEnd = FVector(1020., 10., 0.);
		bool bForward = false;
		TestTrue(TEXT("A forward span traversal may oppose the primary-endpoint vector"),
			FNavigationPathfindingDrawData::IsLinkTraversal(Link, 900, Link.SecondaryStart, Link.End, &bForward));
		TestTrue(TEXT("Endpoint-span membership determines forward traversal"), bForward);
		TestTrue(TEXT("The reverse span traversal is accepted for a bidirectional link"),
			FNavigationPathfindingDrawData::IsLinkTraversal(Link, 900, Link.End, Link.SecondaryStart, &bForward));
		TestFalse(TEXT("Reversed endpoint-span membership reports reverse traversal"), bForward);
	}
	else if (Parameters == TEXT("SegmentSelection") || Parameters == TEXT("PreviewDrawing"))
	{
		Query.Id = 2;
		Query.Points.Add({FVector(250., 0., 0.)});
		Append(Query);
		const FNavigationPathfindingQueryKey Key = View.MakeKey(2);
		Data = FNavigationPathfindingDrawData::Build(Model, Key, 0.);
		UNavigationRewindRenderingComponent* const Rendering = NewObject<UNavigationRewindRenderingComponent>();
		UNavigationRewindSettings* const Settings = NewObject<UNavigationRewindSettings>();
		Settings->OverlayOpacity = 1.;
		FNavigationCursorState State;
		State.Time = 2.;
		FNavigationPathfindingTarget Target{Key, EKind::Segment, 0, 0};
		if (Parameters == TEXT("PreviewDrawing"))
		{
			State.Time = 0.;
			Target = {Key};
			TestTrue(TEXT("Future pathfind can be previewed before moving cursor"), View.PreviewItem(Target));
			const TSharedPtr<const FNavigationPathfindingDrawData> Preview = View.GetPreviewDrawData(10, 0.);
			TestTrue(TEXT("Preview builds from its own recording time"), Preview.IsValid() && Preview->GeometryTime == 2.);
			Rendering->SetState(State, 0, {}, *Settings, FString(), {}, {}, false, {}, {}, nullptr, nullptr, nullptr, Preview.Get(), &Target);
			TestTrue(TEXT("Hover draws a white eight-pixel route through an earlier cursor"), Rendering->GetPathfindingLines().ContainsByPredicate(
				[](const FDebugRenderSceneProxy::FDebugLine& Line)
				{
					return Line.Color == FColor::White && Line.Thickness == 8.f;
				}));
			TestEqual(TEXT("Preview drawing preserves the pinned pathfind"), View.SelectedQuery.QueryId, uint64(1));
			Query.Id = 3;
			Query.Kind = EPathfindingRecordKind::RejectedAttempt;
			Append(Query);
			TestTrue(TEXT("Rejected attempt rows can receive hover"), View.PreviewItem({View.MakeKey(3)}));
			TestTrue(TEXT("Rejected hover reveals an unselected track in its own world"), View.CanPreviewHoveredQuery(10));
			TestFalse(TEXT("Rejected hover cannot reveal another world's viewport"), View.CanPreviewHoveredQuery(11));
			TestFalse(TEXT("Rejected hover cannot reveal a viewport without a world"), View.CanPreviewHoveredQuery(0));
			TestTrue(TEXT("Rejected attempt hover exposes its requested endpoints"), View.GetPreviewDrawData(10, 0.).IsValid());
			const TSharedRef<FNavigationPathfindingDrawData> Rejected = FNavigationPathfindingDrawData::Build(Model, View.MakeKey(3), 0.);
			TestEqual(TEXT("Rejected attempts retain their two requested endpoints"), Rejected->Points.Num(), 2);
			TestTrue(TEXT("Rejected attempts invent no solved route"), Rejected->Lines.IsEmpty() && Rejected->Segments.IsEmpty());
			Target = {View.MakeKey(3), EKind::Query};
			State.Time = Query.RecordingTime;
			Rendering->SetState(State, 0, {}, *Settings, FString(), {}, {}, false, {}, {}, nullptr, &Rejected.Get(), &Target);
			TestEqual(TEXT("Whole-query selection labels both rejected endpoints"), Rendering->GetLabels().Num(), 2);
			Target.Kind = EKind::RequestedStart;
			Rendering->SetState(State, 0, {}, *Settings, FString(), {}, {}, false, {}, {}, nullptr, &Rejected.Get(), &Target);
			TestEqual(TEXT("Endpoint selection preserves both rejected labels"), Rendering->GetLabels().Num(), 2);
			View.SelectQuery(View.MakeKey(3), false);
			TestFalse(TEXT("Pinned rejected queries do not also create a hover preview"), View.CanPreviewHoveredQuery(10));
			TestTrue(TEXT("Selecting a rejected attempt also draws endpoints"), View.GetDrawData(10, 0.).IsValid());
			Query.Id = 4;
			Query.End = Query.Start;
			Append(Query);
			const TSharedRef<FNavigationPathfindingDrawData> Coincident = FNavigationPathfindingDrawData::Build(Model, View.MakeKey(4), 0.);
			if (!TestEqual(TEXT("Coincident rejected endpoints have two markers"), Coincident->Points.Num(), 2))
			{
				return false;
			}
			TestEqual(TEXT("Coincident rejected endpoints retain both roles"), Coincident->Points[0].Roles.Num(), 2);
			TestTrue(TEXT("Coincident rejected endpoints merge their second marker"), Coincident->Points[1].bMerged);
			TestEqual(TEXT("Coincident rejected endpoints share one label"), Coincident->Points[0].Label.ToString(), FString(TEXT("Start / End")));
		}
		else
		{
			Rendering->SetState(State, 0, {}, *Settings, FString(), {}, {}, false, {}, {}, nullptr, Data.Get(), &Target);
			const TArray<FDebugRenderSceneProxy::FDebugLine>& Lines = Rendering->GetPathfindingLines();
			TestEqual(TEXT("Only the selected segment is white and twelve pixels"), Lines.FilterByPredicate(
				[](const FDebugRenderSceneProxy::FDebugLine& Line)
				{
					return Line.Color == FColor::White && Line.Thickness == 12.f;
				}).Num(), 1);
			TestTrue(TEXT("The other segment keeps the blue six-pixel route"), Lines.ContainsByPredicate(
				[](const FDebugRenderSceneProxy::FDebugLine& Line)
				{
					return Line.Color == FColor(134, 185, 239) && Line.Thickness == 6.f;
				}));
			TestTrue(TEXT("Labels use endpoint names"), Rendering->GetLabels().ContainsByPredicate(
				[](const FDebugRenderSceneProxy::FText3d& Label)
				{
					return Label.Text == TEXT("Returned end");
				}));
		}
	}
	else if (Parameters == TEXT("Drawing"))
	{
		if (!TestTrue(TEXT("Drawing provides markers, a route and a partial tail"),
			Data->Points.Num() == 4 && !Data->Lines.IsEmpty() && !Data->DashedLines.IsEmpty()))
		{
			return false;
		}
		TestEqual(TEXT("Requested and returned points stay distinct"), Data->Points.Num(), 4);
		TestEqual(TEXT("Missing tile geometry still draws the returned leg"), Data->Segments.Num(), 1);
		TestEqual(TEXT("Absent historical geometry is counted"), Data->MissingPolygons, 2);
		TestEqual(TEXT("Successful projection draws no failure boxes"), Data->ExtentBoxes, 0);
		TestEqual(TEXT("Offset includes recorded agent radius"), Data->Points[0].Position.Z, 14.);
		TestEqual(TEXT("Route uses palette A blue"), Data->Lines[0].Color, FColor(134, 185, 239));
		TestEqual(TEXT("Returned partial endpoint uses palette A amber"), Data->Points.Last().Color, FColor(242, 200, 121));
		TestTrue(TEXT("Returned partial endpoint keeps its label role"), Data->Points.Last().bPartialEnd);
		TestTrue(TEXT("Start is hollow and returned end is a diamond"), Data->Points[0].Shape == ENavigationPathfindingMarkerShape::Circle
			&& Data->Points.Last().Shape == ENavigationPathfindingMarkerShape::Diamond);
		TestEqual(TEXT("Partial tail is three pixels"), Data->DashedLines[0].Thickness, 3.f);
		UNavigationRewindSettings* const Settings = NewObject<UNavigationRewindSettings>();
		Settings->OverlayOpacity = 1.;
		UNavigationRewindRenderingComponent* const Rendering = NewObject<UNavigationRewindRenderingComponent>();
		FNavigationCursorState State;
		State.Time = 2.;
		Rendering->SetState(State, 0, {}, *Settings, FString(), {}, {}, false, {}, {}, nullptr, Data.Get());
		const TArray<FDebugRenderSceneProxy::FDebugLine>& Lines = Rendering->GetPathfindingLines();
		TestTrue(TEXT("Renderer emits the shared leg positions"), Lines.ContainsByPredicate([&Data](const FDebugRenderSceneProxy::FDebugLine& Line)
		{
			return Line.Start == Data->Lines[0].Start && Line.End == Data->Lines[0].End;
		}));
	}
	else if (Parameters == TEXT("Extents"))
	{
		Query.Id = 2;
		Query.Diagnostics.Stage = ENavigationPathfindingStage::StartProjection;
		Query.bStartNotNavigable = true;
		Append(Query);
		View.SelectQuery(View.MakeKey(2), false);
		Data = View.GetDrawData(10, 0.);
		TestEqual(TEXT("Only the failed endpoint has a box"), Data->ExtentBoxes, 1);
		TestEqual(TEXT("A box has twelve dashed edges plus the partial tail"), Data->DashedLines.Num(), 13);
		TestTrue(TEXT("Extent edge carries endpoint identity"), Data->DashedLines.IsValidIndex(1)
			&& Data->DashedLines[1].Target.Kind == EKind::StartExtent);
		Query.Id = 3;
		Query.Diagnostics.Stage = ENavigationPathfindingStage::NoNavigationData;
		Query.bStartNotNavigable = false;
		Append(Query);
		View.SelectQuery(View.MakeKey(3), false);
		TestEqual(TEXT("Pre-solve no-data rejection invents no box"), View.GetDrawData(10, 0.)->ExtentBoxes, 0);
		Query.Id = 4;
		Query.Diagnostics.Stage = ENavigationPathfindingStage::EndProjection;
		Query.bEndNotNavigable = true;
		Append(Query);
		View.SelectQuery(View.MakeKey(4), false);
		Data = View.GetDrawData(10, 0.);
		TestTrue(TEXT("Destination failure box has destination identity"), Data->DashedLines.IsValidIndex(1)
			&& Data->DashedLines[1].Target.Kind == EKind::EndExtent);
	}
	else if (Parameters == TEXT("TimeWorldCache"))
	{
		TestFalse(TEXT("Wrong recorded world is suppressed"), View.GetDrawData(11, 10.).IsValid());
		TestTrue(TEXT("Cursor moves reuse immutable pathfind-time data"), Data == View.GetDrawData(10, 10.));
		FNavigationStateEvent Metric;
		Metric.Time = 2.;
		const double MetricValues[] = {1.};
		Metric.SetMetrics(MetricValues);
		Model.AppendNavigationEvent(Metric);
		TestTrue(TEXT("Metrics reuse pinned pathfind-time geometry"), Data == View.GetDrawData(10, 10.));
		FPathfindingRecord LaterQuery = Query;
		LaterQuery.Id = 90;
		LaterQuery.RecordingTime = 3.;
		Append(LaterQuery);
		// The first event after the pinned pathfind settles its state revision once.
		Data = View.GetDrawData(10, 10.);
		LaterQuery.Id = 91;
		LaterQuery.RecordingTime = 4.;
		Append(LaterQuery);
		TestTrue(TEXT("A new pathfind elsewhere reuses pinned pathfind-time geometry"), Data == View.GetDrawData(10, 10.));
		Query.Id = 2;
		Append(Query);
		View.PreviewItem({View.MakeKey(2)});
		const TSharedPtr<const FNavigationPathfindingDrawData> Preview = View.GetPreviewDrawData(10, 10.);
		Model.AppendNavigationEvent(Metric);
		TestTrue(TEXT("Metrics reuse hover pathfind-time geometry"), Preview.IsValid() && Preview == View.GetPreviewDrawData(10, 10.));
		Data = View.GetDrawData(10, 10.);
		TestFalse(TEXT("Offset changes rebuild positions"), Data == View.GetDrawData(10, 0.));
		Model.Reset();
		View.Refresh();
		TestFalse(TEXT("A new session drops old pathfind geometry"), View.GetDrawData(10, 10.).IsValid());
	}
	else if (Parameters == TEXT("Picking"))
	{
		FNavigationPathfindingDrawData Picks;
		const FNavigationPathfindingQueryKey Key = View.MakeKey(1);
		Picks.Triangles.Add({FVector(-100., -100., 0.), FVector(100., -100., 0.), FVector(0., 100., 0.), {Key, EKind::Polygon, 100}});
		FNavigationPathfindingPickView NearPlane;
		NearPlane.ViewProjection = FMatrix::Identity;
		NearPlane.ViewProjection.M[3][2] = 2.;
		TestFalse(TEXT("A path triangle before the view near plane cannot be picked"),
			Picks.Pick(FVector(0., 0., 1000.), FVector(0., 0., -1.), 1., 0., DBL_MAX, &NearPlane).bHit);
		NearPlane.ViewProjection.M[3][2] = 0.;
		TestTrue(TEXT("The same path triangle can be picked after it enters the visible depth range"),
			Picks.Pick(FVector(0., 0., 1000.), FVector(0., 0., -1.), 1., 0., DBL_MAX, &NearPlane).bHit);
		Picks.Lines.Add({FVector(-100., 0., 0.), FVector(100., 0., 0.), {Key, EKind::Segment, 0, 0}});
		Picks.Lines.Add({FVector(-100., 4., 0.), FVector(100., 4., 0.), {Key, EKind::Segment, 0, 1}});
		const FVector Direction(0., 0., -1.);
		FNavigationPathfindingHit Hit = Picks.Pick(FVector(0., 1., 1000.), Direction, 1., 0.);
		TestTrue(TEXT("A near line wins over corridor interior"), Hit.bHit && Hit.Target.Kind == EKind::Segment);
		TestEqual(TEXT("Close parallel legs use screen distance"), Hit.Target.Index, 0);
		Hit = Picks.Pick(FVector(0., 4., 1000.), Direction, 0., 0.001);
		TestEqual(TEXT("Perspective uses depth-scaled tolerance"), Hit.Target.Index, 1);
		Picks.Points.Add({FVector(0., 4., 0.), {Key, EKind::Point, 100, 1}});
		Hit = Picks.Pick(FVector(0., 4., 1000.), Direction, 1., 0.);
		TestTrue(TEXT("Point wins a coincident line"), Hit.Target.Kind == EKind::Point);
		TestTrue(TEXT("Pick retains competing geometry for diagnostics"), Hit.Candidates > 1 && Hit.CompetingTarget.Query == Key);
		Hit = Picks.Pick(FVector(0., 4., 1000.), Direction, 1., 0., 900.);
		TestFalse(TEXT("A foreground surface occludes distant pathfind geometry"), Hit.bHit);
		Hit = Picks.Pick(FVector(0., 30., 1000.), Direction, 1., 0.);
		TestTrue(TEXT("Corridor interior remains selectable away from legs"), Hit.Target.Kind == EKind::Polygon);
		Picks.Points.Reset();
		Picks.Points.Add({FVector(0., 50., 0.), {Key, EKind::RequestedEnd}, 22.});
		Hit = Picks.Pick(FVector(20., 70., 1000.), Direction, 1., 0.);
		TestTrue(TEXT("Point marker arms use their rendered positions"), Hit.Target.Kind == EKind::RequestedEnd);
		TArray<FString> Diagnostics;
		View.CollectDiagnostics(2., Diagnostics);
		TestTrue(TEXT("Dump exposes immutable geometry counts and historical validity"), FString::Join(Diagnostics, TEXT("\n")).Contains(
			TEXT("reason=historical_snapshot_missing pathfind=1 recording_time=2.000000 points=4 segments=1")));
	}
	else
	{
		FPathfindingIdentity Identity;
		Identity.Id = 8;
		Identity.ObjectId = 80;
		Identity.WorldId = 10;
		Model.PathfindingIdentities.Add(8, Identity);
		FNavigationStateEvent Info;
		Info.Kind = ENavigationRecordKind::Info;
		Info.NavDataId = 80;
		FNavigationStateEventRarePayload& InfoRare = Info.GetOrAddRarePayload();
		InfoRare.AgentName = TEXT("TestAgent");
		InfoRare.AgentRadius = 40.;
		Model.StateModel.Append(Info);
		FNavigationStateEvent Window;
		Window.Kind = ENavigationRecordKind::ViewerWindow;
		Window.NavDataId = 80;
		Window.Time = 1.;
		FNavigationStateEventRarePayload& WindowRare = Window.GetOrAddRarePayload();
		WindowRare.ViewerId = 1;
		const bool bPathPinnedCase = Parameters == TEXT("PathPinnedTile") || Parameters == TEXT("PathPinnedBackdated");
		if (bPathPinnedCase)
		{
			// The only viewer window is far from the tile that holds the corridor.
			Window.Tile = {5, 5, 0};
			WindowRare.WindowMax = {5, 5, 0};
		}
		Model.StateModel.Append(Window);
		TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>();
		Polygons->PolyRefBase = 100;
		Polygons->Areas = {4, 5};
		Polygons->Vertices = {FVector(0., -100., 0.), FVector(200., -100., 0.), FVector(0., 100., 0.), FVector(200., 100., 0.)};
		Polygons->TriangleIndices = {0, 1, 2, 1, 3, 2};
		Polygons->TrianglePolygons = {0, 1};
		Polygons->FittedBounds = FBox(FVector(0., -100., 0.), FVector(200., 100., 0.));
		FNavigationRecordedLink Link;
		Link.Id = 900;
		Link.Start = FVector::ZeroVector;
		Link.End = FVector(200., 0., 0.);
		Link.bValidStart = true;
		Link.bValidEnd = true;
		Polygons->Links.Add(Link);
		FNavigationStateEvent Snapshot;
		Snapshot.Kind = ENavigationRecordKind::Tiles;
		Snapshot.NavDataId = 80;
		Snapshot.Time = 1.;
		Snapshot.SetPolygons(Polygons);
		Snapshot.bPolygonChannel = true;
		if (Parameters == TEXT("PathPinnedBackdated"))
		{
			// Later rows arrive first; the pinned snapshot is then appended with the time of the pathfind.
			Info.Time = 6.;
			Model.StateModel.Append(Info);
			Snapshot.bPathPinned = true;
		}
		Model.StateModel.Append(Snapshot);
		Query.Id = 10;
		Query.NavDataId = 8;
		Query.Points[0].Link = 900;
		Append(Query);
		View.SelectQuery(View.MakeKey(10), false);
		Data = View.GetDrawData(10, 10.);
		if (Parameters == TEXT("PathPinnedTile"))
		{
			TestEqual(TEXT("A tile outside every window is unavailable without the path pin"), Data->CorridorPolygons, 0);
			TestEqual(TEXT("The unpinned outside tile is counted as missing"), Data->MissingPolygons, 2);
			Snapshot.bPathPinned = true;
			Model.StateModel.Append(Snapshot);
			++Model.Revision;
			Data = View.GetDrawData(10, 10.);
		}

		TestEqual(TEXT("Matching pathfind-time refs expose corridor geometry"), Data->CorridorPolygons, 2);
		TestEqual(TEXT("Historical corridor triangles are shared with picking"), Data->Triangles.Num(), 2);
		if (bPathPinnedCase)
		{
			TestEqual(TEXT("A path-pinned tile supplies every crossed polygon"), Data->MissingPolygons, 0);
			FNavigationCursorState State;
			Model.StateModel.ReadAt(2., 1., State);
			const FNavigationCursorMesh* const Mesh = State.Meshes.Find(80);
			if (TestNotNull(TEXT("The recorded mesh exists at the pathfind time"), Mesh))
			{
				TestFalse(TEXT("The pinned tile is outside every viewer window"), Mesh->IsTileInViewerWindow(FNavigationTileKey{}));
				TestTrue(TEXT("The pathfinding readers see the pinned tile"), Mesh->IsTileGeometryVisible(FNavigationTileKey{}));
				TestTrue(TEXT("The pathfinding polygon lookups find the pinned tile"), Mesh->GetPolygonBounds(FNavigationTileKey{}, 0).IsValid != 0);
			}

			UNavigationRewindRenderingComponent* const Rendering = NewObject<UNavigationRewindRenderingComponent>();
			UNavigationRewindSettings* const Settings = NewObject<UNavigationRewindSettings>();
			Settings->Overlays = 16;
			Settings->OverlayOpacity = 1.;
			Rendering->SetState(State, 80, {80}, *Settings);
			TArray<FString> Lines;
			Rendering->CollectDiagnostics(State, 80, {80}, *Settings, true, Lines);
			TestTrue(TEXT("The navmesh overlay still draws no tile outside the viewer windows"),
				FString::Join(Lines, TEXT("\n")).Contains(TEXT("polygon_tiles=0 ")));
			FNavigationStateEvent Removed;
			Removed.Kind = ENavigationRecordKind::Tiles;
			Removed.TileState = ENavigationTileState::Removed;
			Removed.NavDataId = 80;
			Removed.Time = 3.;
			Removed.bPolygonChannel = true;
			Model.StateModel.Append(Removed);
			Model.StateModel.ReadAt(4., 1., State);
			const FNavigationCursorMesh* const LaterMesh = State.Meshes.Find(80);
			TestTrue(TEXT("The removal releases the pin"), !LaterMesh || !LaterMesh->IsTileGeometryVisible(FNavigationTileKey{}));
			Model.StateModel.ReadAt(2., 1., State);
			const FNavigationCursorMesh* const BackMesh = State.Meshes.Find(80);
			TestTrue(TEXT("A cursor at the pathfind time still sees the pinned tile after the removal"),
				BackMesh && BackMesh->IsTileGeometryVisible(FNavigationTileKey{}));
		}
		else if (Parameters == TEXT("RecordedLink"))
		{
			TestEqual(TEXT("Only the recorded used link is drawn"), Data->Links.Num(), 1);
			const FNavigationPathfindingDrawLine* const Arc = Data->Lines.FindByPredicate([](const FNavigationPathfindingDrawLine& Line)
			{
				return Line.Target.Kind == EKind::Link && Line.Start.Z > 30. && Line.End.Z > 30.;
			});
			if (TestNotNull(TEXT("Engine link arc has raised segments"), Arc))
			{
				const FVector Center = (Arc->Start + Arc->End) * 0.5;
				const FNavigationPathfindingHit Hit = Data->Pick(Center + FVector(0., 0., 1000.), FVector(0., 0., -1.), 1., 0.);
				TestTrue(TEXT("Picking the rendered arc returns its recorded identity"), Hit.bHit && Hit.Target.Kind == EKind::Link && Hit.Target.ItemId == 900);
			}
		}
		else
		{
			UNavigationRewindRenderingComponent* const Rendering = NewObject<UNavigationRewindRenderingComponent>();
			UNavigationRewindSettings* const Settings = NewObject<UNavigationRewindSettings>();
			Settings->Overlays = 16;
			Settings->OverlayOpacity = 1.;
			const auto ReadRenderedTiles = [&Model, Rendering, Settings](double Time)
			{
				FNavigationCursorState State;
				Model.StateModel.ReadAt(Time, 1., State);
				State.Meshes.FindChecked(80).ViewerWindows.Add(1, {FNavigationTileKey{}, FNavigationTileKey{}});
				Rendering->SetState(State, 80, {80}, *Settings);
				TArray<FString> Lines;
				Rendering->CollectDiagnostics(State, 80, {80}, *Settings, true, Lines);
				return FString::Join(Lines, TEXT("\n"));
			};
			TestTrue(TEXT("Current snapshots render their tile"), ReadRenderedTiles(2.).Contains(TEXT("polygon_tiles=1 ")));
			FNavigationStateEvent Rebuilt;
			Rebuilt.Kind = ENavigationRecordKind::Tiles;
			Rebuilt.TileState = ENavigationTileState::Rebuilt;
			Rebuilt.NavDataId = 80;
			Rebuilt.Time = 1.5;
			Model.StateModel.Append(Rebuilt);
			++Model.Revision;
			Data = View.GetDrawData(10, 10.);
			TestEqual(TEXT("Stale pre-rebuild snapshots cannot supply corridor geometry"), Data->CorridorPolygons, 0);
			TestEqual(TEXT("Stale snapshots remain explicitly missing"), Data->MissingPolygons, 2);
			TestTrue(TEXT("Rebuilt tiles cannot render their old polygon snapshot"), ReadRenderedTiles(2.).Contains(TEXT("polygon_tiles=0 ")));
			Snapshot.Time = 3.;
			Model.StateModel.Append(Snapshot);
			++Model.Revision;
			Data = View.GetDrawData(10, 10.);
			TestEqual(TEXT("A snapshot captured after the rebuild supplies the pathfind's corridor"), Data->CorridorPolygons, 2);
			TestTrue(TEXT("A replacement snapshot restores current tile rendering"), ReadRenderedTiles(4.).Contains(TEXT("polygon_tiles=1 ")));
		}
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationFailedLinkHighlightTest,
	"System.Navigation.Insights.Pathfinding.Geometry.FailedLinkHighlight",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationFailedLinkHighlightTest::RunTest(const FString& Parameters)
{
	FNavigationCursorMesh Mesh;
	Mesh.AgentRadius = 40.;
	Mesh.AgentHeight = 180.;
	FNavigationRecordedLink Link;
	Link.Start = FVector::ZeroVector;
	Link.End = FVector(200., 0., 0.);
	Link.Area = RECAST_DEFAULT_AREA;
	Link.bValidStart = true;
	Link.bValidEnd = true;
	FNavMeshSceneProxyData Complete;
	UNavigationRewindRenderingComponent::GatherLinkLines(Mesh, Link, Complete);
	TestFalse(TEXT("A connected link supplies its highlight arc"), Complete.NavLinkLines.IsEmpty());
	for (int32 InvalidEnd = 0; InvalidEnd < 2; ++InvalidEnd)
	{
		Link.bValidStart = InvalidEnd != 0;
		Link.bValidEnd = InvalidEnd == 0;
		FNavMeshSceneProxyData Failed;
		UNavigationRewindRenderingComponent::GatherLinkLines(Mesh, Link, Failed);
		TestFalse(TEXT("Either disconnected endpoint retains the highlighted arc"), Failed.NavLinkLines.IsEmpty());
	}

	Link.Area = RECAST_MAX_AREAS;
	FNavMeshSceneProxyData InvalidArea;
	UNavigationRewindRenderingComponent::GatherLinkLines(Mesh, Link, InvalidArea);
	TestTrue(TEXT("An invalid area remains excluded"), InvalidArea.NavLinkLines.IsEmpty());
	Link.Area = RECAST_DEFAULT_AREA;
	Link.bValidStart = true;
	Link.bValidEnd = false;
	TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>();
	Polygons->Bounds = FBox(FVector(-1.), FVector(1.));
	Polygons->Links.Add(Link);
	FNavigationCursorTile Tile;
	Tile.Polygons = Polygons;
	Tile.PolygonTime = 1.;
	Tile.LastRebuilt = 0.;
	Mesh.Tiles.Add({}, Tile);
	Mesh.ViewerWindows.Add(1, {FNavigationTileKey{}, FNavigationTileKey{}});
	FNavigationCursorState State;
	State.Time = 1.;
	State.Meshes.Add(900, Mesh);
	UNavigationRewindRenderingComponent* const Rendering = NewObject<UNavigationRewindRenderingComponent>();
	UNavigationRewindSettings* const Settings = NewObject<UNavigationRewindSettings>();
	Settings->Overlays = 16;
	Settings->OverlayOpacity = 1.;
	Rendering->SetState(State, 900, {900}, *Settings, FString(), {900, {}, 0});
	const TArray<FDebugRenderSceneProxy::FDebugLine>& Highlights = Rendering->GetProxyData().AuxLines;
	TestFalse(TEXT("The disconnected link creates actual highlighted auxiliary lines"), Highlights.IsEmpty());
	const FBox Bounds = Rendering->CalcBounds(FTransform::Identity).GetBox();
	for (const FDebugRenderSceneProxy::FDebugLine& Line : Highlights)
	{
		TestTrue(TEXT("Public component bounds contain every failed-link highlight endpoint"),
			Bounds.IsInsideOrOn(Line.Start) && Bounds.IsInsideOrOn(Line.End));
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPinnedPathRenderingTest,
	"System.Navigation.Insights.Pathfinding.Geometry.PinnedPathReadability",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPinnedPathRenderingTest::RunTest(const FString& Parameters)
{
	FNavigationPathfindingDrawData Data;
	Data.GeometryTime = 1.;
	Data.Lines.Add({FVector(100000., 0., 0.), FVector(100100., 0., 0.)});
	Data.Points.Add({FVector(100000., 0., 0.), {}, 9.});
	Data.Bounds = FBox(FVector(100000., 0., 0.), FVector(100100., 0., 0.));
	UNavigationRewindSettings* const Settings = NewObject<UNavigationRewindSettings>();
	Settings->OverlayOpacity = 0.25;
	UNavigationRewindRenderingComponent* const Rendering = NewObject<UNavigationRewindRenderingComponent>();
	FNavigationCursorState State;
	State.Time = 1.;
	Rendering->SetState(State, 0, {}, *Settings, FString(), {}, {}, false, {}, {}, nullptr, &Data);
	TestTrue(TEXT("Pinned geometry bypasses navmesh AuxLines and its draw distance"), Rendering->GetProxyData().AuxLines.IsEmpty());
	if (TestEqual(TEXT("The distant pinned segment is retained"), Rendering->GetPathfindingLines().Num(), 1))
	{
		const FDebugRenderSceneProxy::FDebugLine& Line = Rendering->GetPathfindingLines()[0];
		TestEqual(TEXT("Distance does not change the pinned segment position"), Line.Start, Data.Lines[0].Start);
		TestTrue(TEXT("Pinned opacity exceeds general overlay opacity"), Line.Color.A >= 230 && Line.Color.A > Rendering->GetDrawAlpha());
	}

	if (TestEqual(TEXT("Markers are separate screen-space primitives"), Rendering->GetPathfindingMarkers().Num(), 1))
	{
		TestEqual(TEXT("Marker drawing retains the pixel half-size"), Rendering->GetPathfindingMarkers()[0].Size, 9.);
	}

	for (const double Depth : {100., 1000., 100000.})
	{
		const FVector2D Center(960. + 100. / Depth, 540.);
		const FBox2D Bounds = FNavigationRewindLabelHelper::GetMarkerBounds(Center, 9.);
		TestTrue(TEXT("Marker pixel dimensions stay constant at every depth"), Bounds.GetSize().Equals(FVector2D(18.), 0.0001));
	}
	for (const double DPIScale : {1., 1.5, 2.})
	{
		const double Size = FNavigationRewindLabelHelper::GetCanvasMarkerSize(10., DPIScale);
		const FBox2D Bounds = FNavigationRewindLabelHelper::GetMarkerBounds(FVector2D::ZeroVector, Size);
		TestTrue(TEXT("DPI-scaled marker bounds retain the physical picking footprint"),
			(Bounds.GetSize() * DPIScale).Equals(FVector2D(20.), 0.0001));
		TestEqual(TEXT("DPI-scaled marker strokes retain their physical width"),
			FNavigationRewindLabelHelper::GetCanvasMarkerSize(3., DPIScale) * DPIScale, 3., 0.0001);
	}

	TArray<FBox2D> Occupied;
	for (int32 LabelIndex = 0; LabelIndex < 3; ++LabelIndex)
	{
		const FBox2D Bounds = FNavigationRewindLabelHelper::PlaceLabel(FVector2D(1900., 1060.),
			FVector2D(140., 24.), FVector2D(1920., 1080.), Occupied);
		TestTrue(TEXT("Endpoint label stays inside the viewport"), Bounds.Min.X >= 0. && Bounds.Min.Y >= 0.
			&& Bounds.Max.X <= 1920. && Bounds.Max.Y <= 1080.);
		for (const FBox2D& Other : Occupied)
		{
			TestFalse(TEXT("Coincident endpoint labels have separated rectangles"), Other.Intersect(Bounds));
		}

		Occupied.Add(Bounds);
	}

	FNavigationPathfindingDrawData Picks;
	Picks.Points.Add({FVector(1000., 0., 0.), {{1, 1}, ENavigationPathfindingTargetKind::RequestedStart}, 9.});
	const FVector Direction = FVector(1000., 8., 0.).GetSafeNormal();
	TestTrue(TEXT("Picking covers the marker's pixel footprint at near depth"), Picks.Pick(FVector::ZeroVector, Direction, 0., 0.001).bHit);
	Picks.Points[0].Position.X = 100000.;
	TestTrue(TEXT("Picking covers the same pixel footprint at far depth"), Picks.Pick(FVector::ZeroVector, Direction, 0., 0.001).bHit);
	Picks.Points[0].Position = FVector::ZeroVector;
	Picks.Points[0].Size = 10.;
	TestFalse(TEXT("A marker center behind a surface cannot borrow its world-axis arm depth"),
		Picks.Pick(FVector(-10000., 0., 0.), FVector::XAxisVector, 0., 0.001, 9900.).bHit);
	TestTrue(TEXT("An unobstructed marker at the same center remains pickable"),
		Picks.Pick(FVector(-10000., 0., 0.), FVector::XAxisVector, 0., 0.001).bHit);
	FVector2D DashStart(-1.e12, 540.);
	FNavigationPathfindingDrawData PerspectiveLine;
	PerspectiveLine.Lines.Add({FVector(100., 2., 0.), FVector(10000., 20., 0.),
		{{1, 1}, ENavigationPathfindingTargetKind::Segment}});
	TestTrue(TEXT("Perspective line picking minimizes pixels rather than world distance"),
		PerspectiveLine.Pick(FVector::ZeroVector, FVector::XAxisVector, 0., 0.001).bHit);
	TestFalse(TEXT("A visible far endpoint cannot bypass foreground surface occlusion"),
		PerspectiveLine.Pick(FVector::ZeroVector, FVector::XAxisVector, 0., 0.001, 110.).bHit);
	FNavigationPathfindingPickView View;
	View.ViewProjection = FMatrix(FPlane(0., 0., 0., 1.), FPlane(1., 0., 0., 0.),
		FPlane(0., 1., 0., 0.), FPlane(0., 0., 0., 0.));
	View.ViewRect = FIntRect(0, 0, 2000, 2000);
	View.Pointer = FVector2D(1000., 1000.);
	TestTrue(TEXT("Active viewport projection picks the visible far portion of a perspective segment"),
		PerspectiveLine.Pick(FVector::ZeroVector, FVector::XAxisVector, 0., 0.001, DBL_MAX, &View).bHit);
	View.ViewProjection = FMatrix::Identity;
	View.ViewRect = FIntRect(0, 0, 1000, 1000);
	View.Pointer = FVector2D(509., 509.);
	FNavigationPathfindingDrawData Marker;
	Marker.Points.Add({FVector::ZeroVector, {{1, 1}, ENavigationPathfindingTargetKind::RequestedStart}, 10.});
	TestTrue(TEXT("Picking follows the visible diagonal of a canvas cross"),
		Marker.Pick(FVector(0., 0., 100.), -FVector::ZAxisVector, 1., 0., DBL_MAX, &View).bHit);
	View.Pointer = FVector2D(520., 500.);
	TestFalse(TEXT("Picking rejects a world-axis arm that the canvas does not draw"),
		Marker.Pick(FVector(0., 0., 100.), -FVector::ZAxisVector, 1., 0., DBL_MAX, &View).bHit);
	Marker.Points[0].Target.Kind = ENavigationPathfindingTargetKind::RequestedEnd;
	Marker.Points[0].bMerged = true;
	Marker.Points.Add({FVector::ZeroVector, {{1, 1}, ENavigationPathfindingTargetKind::Point}, 10.});
	Marker.Points.Last().Shape = ENavigationPathfindingMarkerShape::Diamond;
	View.Pointer = FVector2D(514., 514.);
	TestFalse(TEXT("A hidden coincident destination cross cannot be picked beyond the visible diamond"),
		Marker.Pick(FVector(0., 0., 100.), -FVector::ZAxisVector, 1., 0., DBL_MAX, &View).bHit);
	Marker.Points[0].Position.X = 1.01;
	Marker.Points[0].bMerged = false;
	TestTrue(TEXT("A distinct requested destination remains visible"), Marker.IsMarkerVisible(Marker.Points[0]));
	FVector WorldDashStart(-10., 0., 0.);
	FVector WorldDashEnd(10., 0., 0.);
	TestTrue(TEXT("A dash crossing the near plane keeps its visible portion"),
		FNavigationRewindLabelHelper::ClipDashedLineDepth(WorldDashStart, WorldDashEnd, -10., 10.));
	TestEqual(TEXT("The hidden endpoint moves to the near plane"), WorldDashStart, FVector::ZeroVector);
	TestEqual(TEXT("The visible endpoint stays fixed"), WorldDashEnd, FVector(10., 0., 0.));
	WorldDashStart = FVector(10., 0., 0.);
	WorldDashEnd = FVector(-10., 0., 0.);
	TestTrue(TEXT("Reversed crossing dashes also retain their visible portion"),
		FNavigationRewindLabelHelper::ClipDashedLineDepth(WorldDashStart, WorldDashEnd, 10., -10.));
	TestEqual(TEXT("The reversed hidden endpoint moves to the near plane"), WorldDashEnd, FVector::ZeroVector);
	TestFalse(TEXT("A dash wholly behind the near plane stays hidden"),
		FNavigationRewindLabelHelper::ClipDashedLineDepth(WorldDashStart, WorldDashEnd, -10., -1.));
	FVector2D DashEnd(1.e12, 540.);
	TestTrue(TEXT("A projected extent crossing the viewport is clipped"),
		FNavigationRewindLabelHelper::ClipDashedLine(DashStart, DashEnd, FVector2D(1920., 1080.)));
	TestTrue(TEXT("Dash iteration is limited to the visible segment"), (DashEnd - DashStart).Size() <= 1920.01);
	DashStart = FVector2D(-1.e12, -100.);
	DashEnd = FVector2D(1.e12, -100.);
	TestFalse(TEXT("A fully offscreen extent emits no dashes"),
		FNavigationRewindLabelHelper::ClipDashedLine(DashStart, DashEnd, FVector2D(1920., 1080.)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationWholePathfindHighlightTest,
	"System.Navigation.Insights.UI.PinnedRouteHasNoHaloAndSelectedSegmentHasDistinctGeometry",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationWholePathfindHighlightTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	using EKind = ENavigationPathfindingTargetKind;
	FNavigationEventReadModel Model;
	FPathfindingRecord Record;
	Record.Id = 1;
	Record.WorldId = 10;
	Record.RecordingTime = 2.;
	Record.Start = FVector::ZeroVector;
	Record.End = FVector(200., 0., 0.);
	Record.Points = {{Record.Start}, {FVector(100., 0., 0.)}, {Record.End}};
	Record.Result = static_cast<uint8>(ENavigationQueryResult::Success);
	Model.PathfindingQueries.Add(1, MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(Record));
	++Model.PathfindingRevision;
	++Model.Revision;
	FNavigationPathfindingViewModel& View = Model.GetPathfindingViewModel();
	const FNavigationPathfindingQueryKey Key = View.MakeKey(1);
	View.SelectQuery(Key, false);
	const TSharedPtr<const FNavigationPathfindingDrawData> Data = View.GetDrawData(10, 0.);
	if (!TestTrue(TEXT("Pinned pathfind supplies its recorded geometry"), Data.IsValid()))
	{
		return false;
	}

	UNavigationRewindRenderingComponent* const Rendering = NewObject<UNavigationRewindRenderingComponent>();
	UNavigationRewindSettings* const Settings = NewObject<UNavigationRewindSettings>();
	Settings->OverlayOpacity = 1.;
	FNavigationPathfindingDrawData DataWithLink = *Data;
	DataWithLink.Lines.Add({FVector(100., 0., 0.), FVector(150., 0., 50.),
		{Key, EKind::Link, 42}, FColor(134, 185, 239), 6.f});
	FNavigationCursorState State;
	State.Time = 2.;
	Rendering->SetState(State, 0, {}, *Settings, FString(), {}, {}, false, {}, {}, nullptr,
		&DataWithLink, &View.SelectedItem);
	const TArray<FDebugRenderSceneProxy::FDebugLine> WholeLines = Rendering->GetPathfindingLines();
	TestEqual(TEXT("Whole-path selection has no translucent halo"),
		WholeLines.FilterByPredicate([](const FDebugRenderSceneProxy::FDebugLine& Line)
		{
			return Line.Thickness == 24.f && Line.Color.A == 48;
		}).Num(), 0);
	TestEqual(TEXT("Whole-path selection preserves the normal route color and width"),
		WholeLines.FilterByPredicate([](const FDebugRenderSceneProxy::FDebugLine& Line)
		{
			return Line.Thickness == 6.f && Line.Color == FColor(134, 185, 239);
		}).Num(), 3);
	TestTrue(TEXT("Whole-path pinning preserves the eight-pixel start marker and three-pixel stroke"),
		Rendering->GetPathfindingMarkers().ContainsByPredicate([](const FNavigationPathfindingDrawPoint& Point)
		{
			return Point.Target.Kind == EKind::RequestedStart && Point.StrokeWidth == 3.f && Point.Size == 8.;
		}));
	View.InspectItem({Key, EKind::Segment, 0, 0});
	Rendering->SetState(State, 0, {}, *Settings, FString(), {}, {}, false, {}, {}, nullptr,
		&DataWithLink, &View.SelectedItem);
	const TArray<FDebugRenderSceneProxy::FDebugLine>& SegmentLines = Rendering->GetPathfindingLines();
	TestFalse(TEXT("Single-segment selection has no whole-path halo"),
		SegmentLines.ContainsByPredicate([](const FDebugRenderSceneProxy::FDebugLine& Line)
		{
			return Line.Thickness == 24.f;
		}));
	TestEqual(TEXT("Single-segment selection draws only one white twelve-pixel segment"),
		SegmentLines.FilterByPredicate([](const FDebugRenderSceneProxy::FDebugLine& Line)
		{
			return Line.Thickness == 12.f && Line.Color == FColor::White;
		}).Num(), 1);
	TestTrue(TEXT("The unselected segment retains its normal route"),
		SegmentLines.ContainsByPredicate([](const FDebugRenderSceneProxy::FDebugLine& Line)
		{
			return Line.Thickness == 6.f && Line.Color == FColor(134, 185, 239);
		}));
	View.InspectItem({Key, EKind::Segment, 59, 0});
	Rendering->SetState(State, 0, {}, *Settings, FString(), {}, {}, false, {}, {}, nullptr,
		&DataWithLink, &View.SelectedItem);
	TestEqual(TEXT("Indexed segment highlights do not depend on a reference-id hint"),
		Rendering->GetPathfindingLines().FilterByPredicate([](const FDebugRenderSceneProxy::FDebugLine& Line)
		{
			return Line.Thickness == 12.f && Line.Color == FColor::White;
		}).Num(), 1);
	View.InspectItem({Key, EKind::Point, 99, 1});
	Rendering->SetState(State, 0, {}, *Settings, FString(), {}, {}, false, {}, {}, nullptr,
		&DataWithLink, &View.SelectedItem);
	TestTrue(TEXT("Indexed point highlights use the point index without requiring its polygon reference"),
		Rendering->GetPathfindingMarkers().ContainsByPredicate([](const FNavigationPathfindingDrawPoint& Point)
		{
			return Point.Target.Kind == EKind::Point && Point.Target.Index == 1 && Point.StrokeWidth == 12.f;
		}));
	View.InspectItem({Key, EKind::Link, 99});
	Rendering->SetState(State, 0, {}, *Settings, FString(), {}, {}, false, {}, {}, nullptr,
		&DataWithLink, &View.SelectedItem);
	TestFalse(TEXT("A different link reference cannot highlight the recorded link"),
		Rendering->GetPathfindingLines().ContainsByPredicate([](const FDebugRenderSceneProxy::FDebugLine& Line)
		{
			return Line.Thickness == 12.f;
		}));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindGapRenderingTest,
	"System.Navigation.Insights.UI.SelectedAndHoveredGapStayMustardSixPixelsWithWhiteEndpointRings",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindGapRenderingTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	using EKind = ENavigationPathfindingTargetKind;
	FNavigationEventReadModel Model;
	FPathfindingRecord Record;
	Record.Id = 1;
	Record.WorldId = 10;
	Record.RecordingTime = 2.;
	Record.Start = FVector::ZeroVector;
	Record.End = FVector(200., 0., 0.);
	Record.Points = {{Record.Start}, {FVector(100., 0., 0.)}};
	Record.bPartial = true;
	Record.Result = static_cast<uint8>(ENavigationQueryResult::Success);
	Model.PathfindingQueries.Add(Record.Id, MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(Record));
	++Model.PathfindingRevision;
	++Model.Revision;
	FNavigationPathfindingViewModel& View = Model.GetPathfindingViewModel();
	const FNavigationPathfindingQueryKey Key = View.MakeKey(Record.Id);
	View.SelectQuery(Key, false);
	const TSharedPtr<const FNavigationPathfindingDrawData> Data = View.GetDrawData(10, 0.);
	if (!TestTrue(TEXT("The partial path supplies its recorded gap geometry"), Data.IsValid()))
	{
		return false;
	}

	UNavigationRewindRenderingComponent* const Rendering = NewObject<UNavigationRewindRenderingComponent>();
	UNavigationRewindSettings* const Settings = NewObject<UNavigationRewindSettings>();
	Settings->OverlayOpacity = 1.;
	FNavigationCursorState State;
	State.Time = 2.;
	const FNavigationPathfindingTarget Gap{Key, EKind::DestinationGap};
	const auto AssertGap = [this, Rendering]()
	{
		const TArray<FNavigationPathfindingDrawLine>& Dashes = Rendering->LabelHelper.PathfindingDashedLines;
		if (!TestEqual(TEXT("A selected or hovered partial gap remains one dashed line"), Dashes.Num(), 1))
		{
			return false;
		}

		TestEqual(TEXT("A selected or hovered gap keeps the mustard color"), Dashes[0].Color, FColor(242, 200, 121));
		TestEqual(TEXT("A selected or hovered gap uses the specified six-pixel stroke"), Dashes[0].Thickness, 6.f);
		int32 EndpointCount = 0;
		for (const FNavigationPathfindingDrawPoint& Marker : Rendering->GetPathfindingMarkers())
		{
			if (Marker.Target.Kind == EKind::RequestedEnd || (Marker.Target.Kind == EKind::Point && Marker.Target.Index == 1))
			{
				++EndpointCount;
				TestEqual(TEXT("Gap emphasis makes both endpoint rings white"), Marker.Color, FColor::White);
			}
		}

		TestEqual(TEXT("Gap emphasis preserves both distinct logical endpoint markers"), EndpointCount, 2);
		TestTrue(TEXT("Gap emphasis leaves the returned route blue at six pixels"),
			Rendering->GetPathfindingLines().ContainsByPredicate([](const FDebugRenderSceneProxy::FDebugLine& Line)
			{
				return Line.Color == FColor(134, 185, 239) && Line.Thickness == 6.f;
			}));

		return true;
	};
	View.InspectItem(Gap);
	Rendering->SetState(State, 0, {}, *Settings, FString(), {}, {}, false, {}, {}, nullptr,
		Data.Get(), &View.SelectedItem);
	AssertGap();
	View.InspectItem({Key, EKind::Query});
	Rendering->SetState(State, 0, {}, *Settings, FString(), {}, {}, false, {}, {}, nullptr,
		Data.Get(), &View.SelectedItem, nullptr, &Gap);
	AssertGap();
	Rendering->SetState(State, 0, {}, *Settings, FString(), {}, {}, false, {}, {}, nullptr,
		Data.Get(), &View.SelectedItem);
	const TArray<FNavigationPathfindingDrawLine>& OrdinaryDashes = Rendering->LabelHelper.PathfindingDashedLines;
	if (TestEqual(TEXT("The ordinary pinned partial path retains one gap"), OrdinaryDashes.Num(), 1))
	{
		TestEqual(TEXT("An unselected, unhovered gap keeps the normal three-pixel stroke"), OrdinaryDashes[0].Thickness, 3.f);
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPinnedPathfindCursorRoundingTest,
	"System.Navigation.Insights.Drawing.CursorRoundingKeepsPinnedSelectionDrawDataAndRendererVisible",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPinnedPathfindCursorRoundingTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	FNavigationEventReadModel Model;
	FPathfindingRecord Record;
	Record.Id = 1;
	Record.WorldId = 10;
	Record.RecordingTime = 123.456789;
	Record.Start = FVector::ZeroVector;
	Record.End = FVector(100., 0., 0.);
	Record.Points = {{Record.Start}, {Record.End}};
	Record.Result = static_cast<uint8>(ENavigationQueryResult::Success);
	Model.PathfindingQueries.Add(1, MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(Record));
	++Model.PathfindingRevision;
	++Model.Revision;
	FNavigationPathfindingViewModel& View = Model.GetPathfindingViewModel();
	View.SelectQuery(View.MakeKey(1), false);
	const double RoundedCursor = static_cast<double>(static_cast<float>(Record.RecordingTime));
	TestTrue(TEXT("The control cursor is rounded below the exact capture"), RoundedCursor < Record.RecordingTime);
	TestNotNull(TEXT("Rounded cursor retains the selected record"), Model.GetSelectedPathfindingQuery(10));
	const TSharedPtr<const FNavigationPathfindingDrawData> Data = View.GetDrawData(10, 0.);
	if (!TestTrue(TEXT("Rounded cursor retains selected draw data"), Data.IsValid()))
	{
		return false;
	}

	UNavigationRewindRenderingComponent* const Rendering = NewObject<UNavigationRewindRenderingComponent>();
	UNavigationRewindSettings* const Settings = NewObject<UNavigationRewindSettings>();
	Settings->OverlayOpacity = 1.;
	FNavigationCursorState State;
	State.Time = RoundedCursor;
	Rendering->SetState(State, 0, {}, *Settings, FString(), {}, {}, false, {}, {}, nullptr,
		Data.Get(), &View.SelectedItem);
	TestFalse(TEXT("Rounded cursor renders the path on the first selection"), Rendering->GetPathfindingLines().IsEmpty());
	State.Time = Record.RecordingTime - 5.;
	Rendering->SetState(State, 0, {}, *Settings, FString(), {}, {}, false, {}, {}, nullptr,
		Data.Get(), &View.SelectedItem);
	TestFalse(TEXT("A cursor far before the record still draws the selected pathfind"), Rendering->GetPathfindingLines().IsEmpty());
	TestFalse(TEXT("Another recorded world cannot draw this pathfind"), View.GetDrawData(20, 0.).IsValid());

	return !HasAnyErrors();
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingMergedMarkerContractTest,
	"System.Navigation.Insights.UI.EndpointGraphicsMergeWithinOneCentimeterAndKeepRoles",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingMergedMarkerContractTest::RunTest(const FString& Parameters)
{
	using EKind = ENavigationPathfindingTargetKind;
	FNavigationEventReadModel Model;
	UE::Navigation::FPathfindingRecord Query;
	Query.Id = 1;
	Query.Start = FVector::ZeroVector;
	Query.End = FVector(100., 0., 0.);
	Query.Points = {{Query.Start, 10}, {Query.End, 11}};
	Query.Result = static_cast<uint8>(ENavigationQueryResult::Success);
	Query.Diagnostics.bHasEndProjection = true;
	Query.Diagnostics.ProjectedEnd = Query.End;
	for (const double Difference : {0., 0.5, 1., 1.01})
	{
		Query.Points.Last().Location = Query.End + FVector(Difference, 0., 0.);
		Model.PathfindingQueries.Add(1, MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Query));
		const TSharedRef<FNavigationPathfindingDrawData> Data =
			FNavigationPathfindingDrawData::Build(Model, Model.GetPathfindingViewModel().MakeKey(1), 0.);
		const FNavigationPathfindingDrawPoint* const End = Data->Points.FindByPredicate(
			[](const FNavigationPathfindingDrawPoint& Point)
			{
				return !Point.bMerged && Point.Target.Kind == EKind::RequestedEnd;
			});
		if (TestNotNull(TEXT("Requested destination keeps a visible graphic"), End))
		{
			TestEqual(TEXT("Coincidence tolerance merges returned endpoint roles"),
				End->Roles.ContainsByPredicate([](const FNavigationPathfindingTarget& Role)
				{
					return Role.Kind == EKind::Point;
				}), Difference <= 1.);
			TestTrue(TEXT("Projection role remains available after merging"),
				End->Roles.ContainsByPredicate([](const FNavigationPathfindingTarget& Role)
				{
					return Role.Kind == EKind::ProjectedEnd;
				}));
		}
		TestTrue(TEXT("Complete paths never invent destination gaps"), Data->DashedLines.IsEmpty());
	}
	Query.Start = Query.End;
	Query.Points = {{Query.End, 11}};
	Model.PathfindingQueries[1] = MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Query);
	const TSharedRef<FNavigationPathfindingDrawData> Zero =
		FNavigationPathfindingDrawData::Build(Model, Model.GetPathfindingViewModel().MakeKey(1), 0.);
	TestEqual(TEXT("A zero-length route has one endpoint plate"),
		Zero->Points.FilterByPredicate([](const FNavigationPathfindingDrawPoint& Point)
		{
			return !Point.bMerged;
		}).Num(), 1);
	if (TestTrue(TEXT("A zero-length route has markers"), !Zero->Points.IsEmpty()))
	{
		TestEqual(TEXT("A zero-length plate names both roles"), Zero->Points[0].Label.ToString(), FString(TEXT("Start / End")));
	}
	return !HasAnyErrors();
}

#endif
