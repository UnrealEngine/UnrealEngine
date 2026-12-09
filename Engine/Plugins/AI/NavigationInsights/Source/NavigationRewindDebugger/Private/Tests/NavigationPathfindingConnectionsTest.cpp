// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationPathfindingViewModel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Navigation/NavigationTypes.h"
#include "Algo/Count.h"
#include "HAL/IConsoleManager.h"
#include "HAL/UnrealMemory.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationEventReadModel.h"
#include "NavigationPathfindingTrack.h"
#include "NavigationPathfindingPresentation.h"
#include "SNavigationPathfindingBrowser.h"
#include "SNavigationViewportOverlay.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNavigationPathfindingConnectionsTest,
	"System.Navigation.Insights.Pathfinding.Connections",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FNavigationPathfindingConnectionsTest::GetTests(TArray<FString>& OutNames, TArray<FString>& OutCommands) const
{
	for (const TCHAR* Case : {TEXT("Point"), TEXT("Segment"), TEXT("Polygon"), TEXT("Link"), TEXT("CompleteCorridor"),
		TEXT("QueryFirst"), TEXT("RepathTrail"), TEXT("RepathReasonOnly"), TEXT("AttemptWire"),
		TEXT("AttemptAnalysis"), TEXT("AttemptTimeline"), TEXT("AttemptCard"), TEXT("AlwaysCorridor"), TEXT("WidgetRows"),
		TEXT("InferredLinked"), TEXT("InferredOwner"), TEXT("InferredWorld"), TEXT("InferredNavData"),
		TEXT("InferredStart"), TEXT("InferredGoal"), TEXT("InferredBoundary"), TEXT("InferredAmbiguous"),
		TEXT("InferredConcurrent"), TEXT("InferredConsumed"), TEXT("InferredNoInvalidation"), TEXT("InferredBefore"),
		TEXT("InferredEqualTime"), TEXT("InferredExpired"), TEXT("InferredInvalidationNavData"),
		TEXT("InferredInvalidationRevision"), TEXT("InferredStaleRevision"), TEXT("InferredRecordedReason"),
		TEXT("InferredMissingIdentity"), TEXT("InferredRejected"), TEXT("InferredWidget"), TEXT("DensePolygonInspection")})
	{
		OutNames.Add(Case);
		OutCommands.Add(Case);
	}
}

bool FNavigationPathfindingConnectionsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	using EKind = ENavigationPathfindingTargetKind;
	TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	const auto Append = [Model](FPathfindingRecord Query)
	{
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Pathfind;
		Event.Time = Query.RecordingTime;
		Event.SetPathfinding(MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(MoveTemp(Query)));
		Model->AppendNavigationEvent(Event);
	};
	FPathfindingRecord Query;
	Query.Id = 1;
	Query.OwnerId = 7;
	Query.NavDataId = 20;
	Query.WorldId = 10;
	Query.PathId = 50;
	Query.Revision = 1;
	Query.RecordingTime = 1.;
	Query.Result = static_cast<uint8>(ENavigationQueryResult::Success);
	Query.Points = {{FVector::ZeroVector, 100, 0, 0}, {FVector(100., 0., 0.), 101, 88, 0},
		{FVector(200., 0., 0.), 102, 0, 0}, {FVector(300., 0., 0.), 103, 0, 0}};
	if (Parameters == TEXT("Link"))
	{
		Query.Points[1].Location = FVector(5., 5., 0.);
		Query.Points[2].Location = FVector(15., 5., 0.);
	}
	Query.Diagnostics.Corridor = {100, 101, 102, 103};
	Append(Query);
	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	const FNavigationPathfindingQueryKey Key = View.MakeKey(1);
	FNavigationCursorMesh Mesh;
	if (Parameters == TEXT("DensePolygonInspection"))
	{
		constexpr int32 PolygonCount = 256;
		constexpr int32 LinkCount = 128;
		TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>();
		for (int32 Index = 0; Index < PolygonCount; ++Index)
		{
			const double X = Index * 100.;
			const int32 FirstVertex = Polygons->Vertices.Num();
			Polygons->Vertices.Append({FVector(X, 0., 0.), FVector(X + 90., 0., 0.), FVector(X, 90., 0.)});
			Polygons->TriangleIndices.Append({FirstVertex, FirstVertex + 1, FirstVertex + 2});
			Polygons->TrianglePolygons.Add(Index);
			Polygons->Areas.Add(RECAST_DEFAULT_AREA);
		}

		for (int32 Index = 0; Index < LinkCount; ++Index)
		{
			FNavigationRecordedLink Link;
			Link.Id = Index + 1;
			Link.Start = FVector(1., 1., 0.);
			Link.End = FVector(101., 1., 0.);
			Link.bValidStart = true;
			Link.bValidEnd = true;
			Polygons->Links.Add(Link);
		}

		FNavigationCursorTile Tile;
		Tile.bHasState = true;
		Tile.Polygons = Polygons;
		const FNavigationTileKey TileKey{0, 0, 0};
		Mesh.Tiles.Add(TileKey, Tile);
		Mesh.ViewerWindows.Add(7, {TileKey, TileKey});
		uint64 Visits = 0;
		const TArray<FNavigationConnection> Connections = Mesh.GetPolygonConnections(TileKey, 0, &Visits);
		TestEqual(TEXT("Dense inspection preserves every recorded outgoing link"), Connections.Num(), LinkCount);
		TestTrue(TEXT("Dense inspection shares geometry rather than scanning every triangle for every link"),
			Visits < uint64(PolygonCount + LinkCount * 16));
		TestTrue(TEXT("Indexed inspection preserves the endpoint's outgoing direction"),
			!Connections.IsEmpty() && !Connections[0].bIncoming);
		AddInfo(FString::Printf(TEXT("DensePolygonInspection polygons=%d links=%d geometry_visits=%llu"),
			PolygonCount, LinkCount, Visits));

		return !HasAnyErrors();
	}
	TArray<FNavigationPathfindingSegment> Segments;
	Model->BuildPathfindingSegments(1, Segments);
	const auto CountKind = [](const TArray<FNavigationConnection>& Connections, EKind Kind)
	{
		int32 Count = 0;
		for (const FNavigationConnection& Connection : Connections)
		{
			Count += Connection.PathfindingTarget.Kind == Kind ? 1 : 0;
		}

		return Count;
	};
	if (Parameters == TEXT("Point"))
	{
		const TArray<FNavigationConnection> Connections = Mesh.GetConnections({Key, EKind::Point, 0, 1}, Query, Segments);
		TestEqual(TEXT("An interior point has both adjacent segments, its polygon and link"), Connections.Num(), 4);
		TestEqual(TEXT("Both adjacent segments are distinct"), CountKind(Connections, EKind::Segment), 2);
		TestTrue(TEXT("Exact polygon is retained without a tile snapshot"), Connections.ContainsByPredicate(
			[](const FNavigationConnection& Connection)
			{
				return Connection.PathfindingTarget.ItemId == 101;
			}));
		TestTrue(TEXT("Exact link is retained without a tile snapshot"), Connections.ContainsByPredicate(
			[](const FNavigationConnection& Connection)
			{
				return Connection.PathfindingTarget.ItemId == 88;
			}));
		TestEqual(TEXT("The first point has no previous segment"),
			CountKind(Mesh.GetConnections({Key, EKind::Point, 0, 0}, Query, Segments), EKind::Segment), 1);
		FNavigationPathfindingTarget LogicalLink{Key, EKind::Link, 88};
		LogicalLink.TraversalPointIndex = 1;
		const TArray<FNavigationConnection> LinkConnections = Mesh.GetConnections(LogicalLink, Query, Segments);
		TestEqual(TEXT("Missing link geometry preserves the recorded outgoing point"), CountKind(LinkConnections, EKind::Point), 1);
		TestEqual(TEXT("Missing link geometry preserves the recorded traversal segment"), CountKind(LinkConnections, EKind::Segment), 1);
		const FNavigationPathfindingItemDetails LinkDetails = Model->GetPathfindingViewModel().ReadItemDetails(LogicalLink);
		TestTrue(TEXT("Missing geometry still exposes the selected traversal in details"),
			LinkDetails.Rows.ContainsByPredicate([](const FNavigationPathfindingDetailRow& Row)
			{
				return Row.Target.Kind == EKind::Segment && Row.Target.Index == 1;
			}));
	}
	else if (Parameters == TEXT("Segment") || Parameters == TEXT("CompleteCorridor"))
	{
		if (!TestTrue(TEXT("The route has an interior segment"), Segments.IsValidIndex(1)))
		{
			return false;
		}
		if (Parameters == TEXT("CompleteCorridor"))
		{
			Segments[1].CrossedPolygons.Reset();
			for (uint64 Polygon = 100; Polygon < 200; ++Polygon)
			{
				Segments[1].CrossedPolygons.Add(Polygon);
			}
		}

		const TArray<FNavigationConnection> Connections = Mesh.GetConnections({Key, EKind::Segment, 0, 1}, Query, Segments);
		TestEqual(TEXT("A segment exposes both endpoint identities"), CountKind(Connections, EKind::Point), 2);
		TestEqual(TEXT("An interior segment exposes previous and next"), CountKind(Connections, EKind::Segment), 2);
		TestEqual(TEXT("Every crossed polygon is listed without a display cap"),
			CountKind(Connections, EKind::Polygon), Segments[1].CrossedPolygons.Num());
		TestEqual(TEXT("Its link is included"), CountKind(Connections, EKind::Link), 1);
	}
	else if (Parameters == TEXT("Polygon") || Parameters == TEXT("Link"))
	{
		const bool bLink = Parameters == TEXT("Link");
		const auto MakeTile = [](double MinX, uint64 PolyRef)
		{
			TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>();
			Polygons->PolyRefBase = PolyRef;
			Polygons->Areas = {RECAST_DEFAULT_AREA};
			Polygons->Vertices = {FVector(MinX, 0., 0.), FVector(MinX + 10., 0., 0.),
				FVector(MinX + 10., 10., 0.), FVector(MinX, 10., 0.)};
			Polygons->TriangleIndices = {0, 1, 2, 0, 2, 3};
			Polygons->TrianglePolygons = {0, 0};
			Polygons->OutlineIndices = {0, 1, 1, 2, 2, 3, 3, 0};
			Polygons->ConnectedEdgeIndices = Polygons->OutlineIndices;
			Polygons->Bounds = FBox(FVector(MinX, 0., -1.), FVector(MinX + 10., 10., 1.));
			FNavigationCursorTile Tile;
			Tile.bHasState = true;
			Tile.Bounds = Polygons->Bounds;
			Tile.Polygons = Polygons;
			return Tile;
		};
		const FNavigationTileKey TileA{0, 0, 0};
		const FNavigationTileKey TileB{1, 0, 0};
		Mesh.Tiles.Add(TileA, MakeTile(0., 101));
		Mesh.Tiles.Add(TileB, MakeTile(10., 102));
		TSharedRef<FNavigationTilePolygons> WithLink = MakeShared<FNavigationTilePolygons>(*Mesh.Tiles[TileA].Polygons);
		FNavigationRecordedLink Link;
		Link.Id = 88;
		Link.Start = FVector(5., 5., 0.);
		Link.End = FVector(15., 5., 0.);
		Link.bValidStart = true;
		Link.bValidEnd = true;
		WithLink->Links.Add(Link);
		Mesh.Tiles[TileA].Polygons = WithLink;
		Mesh.ViewerWindows.Add(7, {TileA, TileB});
		const TArray<FNavigationConnection> Connections = Mesh.GetConnections(
			{Key, bLink ? EKind::Link : EKind::Polygon, bLink ? uint64(88) : uint64(101)}, Query, Segments);
		TestEqual(TEXT("Recorded points on the selected item are included"), CountKind(Connections, EKind::Point), 1);
		TestEqual(TEXT("All associated segments are included"), CountKind(Connections, EKind::Segment), bLink ? 1 : 2);
		TestEqual(TEXT("Existing native polygon connections remain available"), CountKind(Connections, EKind::Polygon), bLink ? 2 : 1);
		TestEqual(TEXT("Existing native links remain available"), CountKind(Connections, EKind::Link), bLink ? 0 : 1);
		if (bLink)
		{
			WithLink->Links.Add(Link);
			const TArray<FNavigationConnection> Ambiguous = Mesh.GetConnections({Key, EKind::Link, 88}, Query, Segments);
			TestEqual(TEXT("An unindexed shared link has no guessed recorded points"), CountKind(Ambiguous, EKind::Point), 0);
			const TArray<FNavigationConnection> Indexed = Mesh.GetConnections({Key, EKind::Link, 88, 0}, Query, Segments);
			TestEqual(TEXT("An indexed shared link retains its recorded point"), CountKind(Indexed, EKind::Point), 1);
			TestEqual(TEXT("An indexed shared link retains its native endpoints"), CountKind(Indexed, EKind::Polygon), 2);
			WithLink->Links.Pop();
			FNavigationRecordedLink Other = Link;
			Other.Start += FVector(100., 0., 0.);
			Other.End += FVector(100., 0., 0.);
			WithLink->Links.Add(Other);
			const int32 OriginalPointCount = Query.Points.Num();
			Query.Points.Add({Other.Start, 101, Other.Id, 0});
			Query.Points.Add({Other.End, 102, 0, 0});
			const TArray<FNavigationConnection> FromPoint = Mesh.GetConnections({Key, EKind::Point, 101, 1}, Query, Segments);
			const FNavigationConnection* const PointLink = FromPoint.FindByPredicate([](const FNavigationConnection& Connection)
			{
				return Connection.PathfindingTarget.Kind == EKind::Link;
			});
			TestTrue(TEXT("A point identifies its outgoing traversal among reused link IDs"),
				PointLink && PointLink->LinkIndex == 0 && PointLink->PathfindingTarget.MatchesLink(Link));
			Query.Points.SetNum(OriginalPointCount);
			WithLink->Links.Pop();
		}
		else
		{
			const FNavigationConnection* const NativeLink = Connections.FindByPredicate([](const FNavigationConnection& Connection)
			{
				return Connection.PathfindingTarget.Kind == EKind::Link;
			});
			if (TestNotNull(TEXT("A polygon exposes the off-path link"), NativeLink))
			{
				TestEqual(TEXT("Selecting its exact off-path instance exposes both connected polygons"),
					CountKind(Mesh.GetConnections(NativeLink->PathfindingTarget, Query, Segments), EKind::Polygon), 2);
			}
			const TSharedPtr<const FNavigationTilePolygons> Original = Mesh.Tiles[TileB].Polygons;
			Mesh.AgentStepHeight = 10.;
			for (const double Slope : {100., -100.})
			{
				const TSharedRef<FNavigationTilePolygons> Sloped = MakeShared<FNavigationTilePolygons>(*Original);
				Sloped->Vertices[2].Z = Slope;
				Sloped->Vertices[3].Z = Slope;
				Sloped->Bounds = FBox(Sloped->Vertices);
				Mesh.Tiles[TileB].Polygons = Sloped;
				Mesh.Tiles[TileB].Bounds = Sloped->Bounds;
				const TArray<FNavigationConnection> Partial = Mesh.GetPolygonConnections(TileA, 0);
				const FNavigationConnection* const Neighbor = Partial.FindByPredicate([TileB](const FNavigationConnection& Connection)
				{
					return Connection.Tile == TileB && Connection.PolygonIndex == 0;
				});
				TestTrue(TEXT("Shared length includes only the interval within the height gap"),
					Neighbor && FMath::IsNearlyEqual(Neighbor->SharedEdgeLength, 1.1, 0.001));
			}
			Mesh.Tiles[TileB].Polygons = Original;
			Mesh.Tiles[TileB].Bounds = Original->Bounds;
		}
		FPathfindingIdentity MeshIdentity;
		MeshIdentity.Id = Query.NavDataId;
		MeshIdentity.ObjectId = 900;
		Model->PathfindingIdentities.Add(Query.NavDataId, MeshIdentity);
		Model->AddMesh({RewindDebugger::FObjectId(900), Query.WorldId, TEXT("Recorded mesh")});
		FNavigationStateEvent Window;
		Window.Kind = ENavigationRecordKind::ViewerWindow;
		Window.NavDataId = 900;
		Window.Time = Query.RecordingTime;
		Window.Tile = TileA;
		FNavigationStateEventRarePayload& WindowRare = Window.GetOrAddRarePayload();
		WindowRare.ViewerId = 7;
		WindowRare.WindowMax = {2, 0, 0};
		Model->StateModel.Append(Window);
		for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Entry : Mesh.Tiles)
		{
			FNavigationStateEvent Snapshot;
			Snapshot.Kind = ENavigationRecordKind::Tiles;
			Snapshot.NavDataId = 900;
			Snapshot.Tile = Entry.Key;
			Snapshot.Time = Query.RecordingTime;
			Snapshot.SetPolygons(Entry.Value.Polygons);
			Model->StateModel.Append(Snapshot);
		}
		View.SelectQuery(Key, false);
		View.InspectItem({Key, EKind::Polygon, 101});
		FNavigationCursorState State;
		State.Time = 1.;
		State.Meshes.Add(900, Mesh);
		FNavigationHoverHit Hit;
		Hit.NavDataId = 900;
		Hit.Tile = TileB;
		Hit.PolygonIndex = 0;
		FNavigationScopedCardExpansion ExpandCards(true);
		const TSharedRef<SNavigationViewportOverlay> Overlay = SNew(SNavigationViewportOverlay).Model(Model);
		Overlay->LastHit = Hit;
		Overlay->UpdateInspector(Hit, State);
		const TArray<FNavigationConnection> HoverConnections = Mesh.GetConnections({Key, EKind::Polygon, 102}, Query, Segments);
		TestEqual(TEXT("Hover connections describe polygon B while polygon A remains selected"),
			Overlay->TabLabels[static_cast<int32>(SNavigationViewportOverlay::ECardTab::Connections)].ToString(),
			FString::Printf(TEXT("Connections (%d)"), HoverConnections.Num()));
		TestEqual(TEXT("Hover does not replace the selected polygon"), View.SelectedItem.ItemId, uint64(101));
		TArray<TSharedRef<SWidget>> HoverWidgets;
		HoverWidgets.Add(Overlay->TabPanels[static_cast<int32>(SNavigationViewportOverlay::ECardTab::Connections)].ToSharedRef());
		bool bShowsPointB = false;
		bool bShowsPointA = false;
		while (!HoverWidgets.IsEmpty())
		{
			const TSharedRef<SWidget> Widget = HoverWidgets.Pop();
			if (Widget->GetTypeAsString() == TEXT("STextBlock"))
			{
				const FString Text = StaticCastSharedRef<STextBlock>(Widget)->GetText().ToString();
				bShowsPointB |= Text == TEXT("Path point 2");
				bShowsPointA |= Text == TEXT("Path point 1");
			}
			FChildren* const Children = Widget->GetChildren();
			for (int32 Index = 0; Index < Children->Num(); ++Index)
			{
				HoverWidgets.Add(Children->GetChildAt(Index));
			}
		}
		TestTrue(TEXT("Hover B shows its distinct recorded point, not selected A's point"), bShowsPointB && !bShowsPointA);
		Overlay->SelectHitAt(Hit, State);
		TestTrue(TEXT("A click selects the exact polygon"), Overlay->bItemSelected && Overlay->LastHit.PolygonIndex == 0
			&& Overlay->LastHit.Tile == TileB);
		const FNavigationHoverHit SelectedHit = Overlay->LastHit;
		Overlay->PublishHighlight();
		TestEqual(TEXT("Only the selected polygon is highlighted, never its whole tile"),
			Model->HoveredPolygon.PolygonIndex, 0);
		Overlay->UpdateInspector(SelectedHit, State);
		TestFalse(TEXT("The card of a selected polygon never says the item is missing"),
			Overlay->Title.ToString().Contains(TEXT("not present")));
		State.Time = 2.;
		State.Meshes[900].Tiles[TileB].LastRebuilt = 2.;
		Overlay->RefreshSelectedLink(State);
		TestEqual(TEXT("A newer snapshot keeps the selected polygon"), Overlay->LastHit.PolygonIndex, 0);
		const FNavigationPathfindingTarget BeforeForeignSelection = View.SelectedItem;
		State.Meshes.Add(901, Mesh);
		Hit.NavDataId = 901;
		Overlay->SelectHitAt(Hit, State);
		TestTrue(TEXT("A native selection on another mesh cannot reinterpret a pathfind-local polygon"), View.SelectedItem == BeforeForeignSelection);
		TestEqual(TEXT("The foreign native mesh still becomes selected"), Overlay->LastHit.NavDataId, uint64(901));
		const FNavigationTileKey UnrelatedTile{2, 0, 0};
		FNavigationStateEvent UnrelatedSnapshot;
		UnrelatedSnapshot.Kind = ENavigationRecordKind::Tiles;
		UnrelatedSnapshot.NavDataId = 900;
		UnrelatedSnapshot.Tile = UnrelatedTile;
		UnrelatedSnapshot.Time = Query.RecordingTime;
		UnrelatedSnapshot.SetPolygons(MakeTile(20., 199).Polygons);
		Model->StateModel.Append(UnrelatedSnapshot);
		FNavigationCursorState RecordedState;
		Model->StateModel.ReadAt(Query.RecordingTime, 1., RecordedState);
		const FNavigationCursorMesh* const RecordedMesh = RecordedState.Meshes.Find(900);
		const FNavigationCursorTile* const RecordedTile = RecordedMesh ? RecordedMesh->Tiles.Find(UnrelatedTile) : nullptr;
		TestTrue(TEXT("The routing fixture retains a current snapshot inside its recorded viewer window"),
			RecordedMesh && RecordedTile && RecordedTile->HasCurrentPolygons()
			&& RecordedMesh->IsTileInViewerWindow(UnrelatedTile));
		View.SelectQuery(Key, false);
		View.InspectItem({Key, EKind::Polygon, 101});
		Overlay->UpdatePathfindInspector(TOptional<double>(Query.RecordingTime));
		TestTrue(TEXT("A corridor polygon with a snapshot opens the native historical card"),
			Overlay->bPathfindingGeometryCard);
		TestTrue(TEXT("The native corridor card exposes verified pathfind context"),
			Overlay->bTabVisible[static_cast<int32>(SNavigationViewportOverlay::ECardTab::Pathfind)]);
		TArray<TSharedRef<SWidget>> ContextWidgets;
		ContextWidgets.Add(Overlay->TabPanels[
			static_cast<int32>(SNavigationViewportOverlay::ECardTab::Pathfind)].ToSharedRef());
		TSet<FString> ContextText;
		while (!ContextWidgets.IsEmpty())
		{
			const TSharedRef<SWidget> Widget = ContextWidgets.Pop();
			if (Widget->GetTypeAsString() == TEXT("STextBlock"))
			{
				ContextText.Add(StaticCastSharedRef<STextBlock>(Widget)->GetText().ToString());
			}

			FChildren* const Children = Widget->GetChildren();
			for (int32 ChildIndex = 0; ChildIndex < Children->Num(); ++ChildIndex)
			{
				ContextWidgets.Add(Children->GetChildAt(ChildIndex));
			}
		}

		TestTrue(TEXT("The native Pathfind tab uses separate grid labels and a query title"),
			ContextText.Contains(TEXT("Pathfind #1")) && ContextText.Contains(TEXT("Corridor position")) &&
			ContextText.Contains(TEXT("Travel cost")) && ContextText.Contains(TEXT("Entering cost")));
		View.InspectItem({Key, EKind::Polygon, 199});
		Overlay->UpdatePathfindInspector(TOptional<double>(Query.RecordingTime));
		TestTrue(TEXT("A recorded unrelated polygon opens its native historical card"),
			Overlay->bPathfindingGeometryCard);
		TestEqual(TEXT("The unrelated card selects its own recorded polygon"), Overlay->LastHit.PolygonIndex, 0);
		TestFalse(TEXT("The unrelated native card hides pathfind context"),
			Overlay->bTabVisible[static_cast<int32>(SNavigationViewportOverlay::ECardTab::Pathfind)]);
		Overlay->ClearSelectionButton->SimulateClick();
		TestFalse(TEXT("Clear exits the historical geometry card"), Overlay->bPathfindingGeometryCard);
		TestFalse(TEXT("Clear releases native query-details routing"), View.bQueryDetails);
		TestFalse(TEXT("Clear removes the cached native hit"), Overlay->bHasHit);
		Window.Tile = {10, 10, 0};
		Window.RarePayload = MakeShared<FNavigationStateEventRarePayload, ESPMode::ThreadSafe>(WindowRare);
		Window.RarePayload->WindowMax = {11, 11, 0};
		Model->StateModel.Append(Window);
		View.InspectItem({Key, EKind::Polygon, 199});
		Overlay->UpdatePathfindInspector(TOptional<double>(Query.RecordingTime));
		TestFalse(TEXT("Stored geometry outside the recorded viewer window cannot open a historical card"),
			Overlay->bPathfindingGeometryCard);
		FNavigationActiveIssue Issue;
		Issue.Time = State.Time;
		Issue.Tile = FIntPoint(TileB.X, TileB.Y);
		Issue.Message = TEXT("Recorded tile issue");
		State.Meshes[900].IssueDetails.Add(TEXT("Issue"), Issue);
		Hit.NavDataId = 900;
		Overlay->LastHit = Hit;
		Overlay->UpdateInspector(Hit, State);
		if (TestTrue(TEXT("The tile issue creates a focus target"), !Overlay->CardIssueTargets.IsEmpty()))
		{
			TestEqual(TEXT("Issue focus preserves the recorded world"),
				Overlay->CardIssueTargets[0].WorldId, Query.WorldId);
		}
		Overlay->Deactivate();
	}
	else if (Parameters == TEXT("QueryFirst"))
	{
		View.SelectQuery(Key, false);
		for (const TCHAR* Entry : {TEXT("Owner timeline"), TEXT("Browser"), TEXT("Issues"), TEXT("Dirty"), TEXT("Console")})
		{
			View.InspectItem({Key, EKind::Segment, 0, 1});
			Model->HoveredPolygon = {900, {}, 4};
			Model->HoveredLink = {900, {}, 3};
			TestTrue(Entry, View.SelectQuery(Key, false));
			TestTrue(TEXT("Re-selecting the same pathfind resets the item to Pathfind"), View.SelectedItem.Kind == EKind::Query);
			TestTrue(TEXT("The pathfind card is authoritative despite a cached native hit"), View.bQueryDetails);
		}
	}
	else if (Parameters == TEXT("WidgetRows"))
	{
		View.SelectQuery(Key, false);
		View.InspectItem({Key, EKind::Segment, 0, 1});
		FNavigationScopedCardExpansion ExpandCards(true);
		const TSharedRef<SNavigationViewportOverlay> Overlay = SNew(SNavigationViewportOverlay).Model(Model);
		Overlay->UpdatePathfindInspector();
		TArray<FString> Lines;
		Overlay->CollectPathfindingWidgetDiagnostics(Lines);
		TestTrue(TEXT("A selected segment exposes the existing Connections tab"),
			FString::Join(Lines, TEXT("\n")).Contains(TEXT("NavigationPathfindConnections visible=1")));
		TArray<TSharedRef<SWidget>> Pending;
		Overlay->PolygonTab = SNavigationViewportOverlay::ECardTab::Connections;
		Pending.Add(Overlay->TabPanels[static_cast<int32>(SNavigationViewportOverlay::ECardTab::Connections)].ToSharedRef());
		TSharedPtr<SWidget> ConnectionRow;
		int32 RowCount = 0;
		bool bFormattedPosition = false;
		bool bRawVector = false;
		while (!Pending.IsEmpty())
		{
			const TSharedRef<SWidget> Widget = Pending.Pop();
			if (Widget->GetTypeAsString() == TEXT("SConnectionRow"))
			{
				++RowCount;
				ConnectionRow = Widget;
			}
			if (Widget->GetTypeAsString() == TEXT("STextBlock"))
			{
				const FString Text = StaticCastSharedRef<STextBlock>(Widget)->GetText().ToString();
				bFormattedPosition |= Text == UE::Navigation::Rewind::GetPathfindingPositionText(
					Query.Points[1].Location).ToString();
				bRawVector |= Text.Contains(TEXT("V(X=")) || Text.Contains(TEXT("X="));
			}

			FChildren* const Children = Widget->GetChildren();
			for (int32 Index = 0; Index < Children->Num(); ++Index)
			{
				Pending.Add(Children->GetChildAt(Index));
			}
		}

		TestEqual(TEXT("Unique relationships retain SConnectionRow after duplicate point rows are removed"), RowCount, 5);
		TestEqual(TEXT("The Connections tab counts the displayed rows"),
			Overlay->TabLabels[static_cast<int32>(SNavigationViewportOverlay::ECardTab::Connections)].ToString(),
			FString::Printf(TEXT("Connections (%d)"), RowCount));
		TestTrue(TEXT("Connections consume the same coordinate format as Endpoints"), bFormattedPosition);
		TestFalse(TEXT("Connections contain no raw vector text"), bRawVector);
		if (TestTrue(TEXT("Connections construct their shared row widget"), ConnectionRow.IsValid()))
		{
			const FPointerEvent Click(0, FVector2f::ZeroVector, FVector2f::ZeroVector,
				TSet<FKey>{EKeys::LeftMouseButton}, EKeys::LeftMouseButton, 0.f, FModifierKeysState());
			const int32 Builds = Overlay->CardBuilds;
			ConnectionRow->OnMouseEnter(FGeometry(), Click);
			TestTrue(TEXT("Hover publishes the connected path item for the renderer"), View.HoveredItem.Kind != EKind::Query);
			const FNavigationPathfindingTarget ExpectedTarget = View.HoveredItem;
			Overlay->UpdatePathfindInspector();
			TestEqual(TEXT("Hover does not rebuild its own row"), Overlay->CardBuilds, Builds);
			View.InspectItem({Key});
			TestFalse(TEXT("The click starts from a different item"), View.SelectedItem == ExpectedTarget);
			StaticCastSharedRef<SButton>(ConnectionRow.ToSharedRef())->SimulateClick();
			TestTrue(TEXT("A connection row selects its exact connected item"), View.SelectedItem == ExpectedTarget);
			ConnectionRow->OnMouseLeave(Click);
			TestTrue(TEXT("Leaving the row clears its transient highlight"), View.HoveredItem.Kind == EKind::Query);
		}

		View.bQueryDetails = false;
		Overlay->LastHit.NavDataId = 901;
		Overlay->TabPanels[static_cast<int32>(SNavigationViewportOverlay::ECardTab::Connections)]->ClearChildren();
		Overlay->FillConnectionsTab(Mesh, {});
		TestEqual(TEXT("A different mesh's native card retains its two existing connection sections"),
			Overlay->TabPanels[static_cast<int32>(SNavigationViewportOverlay::ECardTab::Connections)]->NumSlots(), 4);
		FNavigationConnection Missing;
		Missing.Tile = {99, 99, 0};
		Overlay->TabPanels[static_cast<int32>(SNavigationViewportOverlay::ECardTab::Connections)]->ClearChildren();
		Overlay->FillConnectionsTab(Mesh, {Missing});
		Pending.Reset();
		Pending.Add(Overlay->TabPanels[static_cast<int32>(SNavigationViewportOverlay::ECardTab::Connections)].ToSharedRef());
		bool bFoundMissingRow = false;
		while (!Pending.IsEmpty())
		{
			const TSharedRef<SWidget> Widget = Pending.Pop();
			if (Widget->GetTypeAsString() == TEXT("SConnectionRow"))
			{
				bFoundMissingRow = true;
				const FNavigationHoverHit Before = Overlay->LastHit;
				const FPointerEvent Click(0, FVector2f::ZeroVector, FVector2f::ZeroVector,
					TSet<FKey>{EKeys::LeftMouseButton}, EKeys::LeftMouseButton, 0.f, FModifierKeysState());
				Widget->OnMouseEnter(FGeometry(), Click);
				TestEqual(TEXT("An unrecorded neighbor cannot publish a hover target"), Overlay->RowHover.NavDataId, uint64(0));
				Widget->OnMouseButtonDown(FGeometry(), Click);
				Widget->OnKeyDown(FGeometry(), FKeyEvent(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0));
				TestTrue(TEXT("An unrecorded neighbor cannot replace the native pin"),
					Overlay->LastHit.NavDataId == Before.NavDataId && Overlay->LastHit.Tile == Before.Tile);
			}
			FChildren* const Children = Widget->GetChildren();
			for (int32 Index = 0; Index < Children->Num(); ++Index)
			{
				Pending.Add(Children->GetChildAt(Index));
			}
		}
		TestTrue(TEXT("The unrecorded neighbor remains visible as a row"), bFoundMissingRow);
		Overlay->Deactivate();
	}
	else if (Parameters == TEXT("RepathTrail") || Parameters == TEXT("RepathReasonOnly"))
	{
		FPathfindingRecord Next = Query;
		Next.Id = 2;
		Next.Revision = 2;
		Next.RecordingTime = 2.;
		Next.RepathReason = ENavPathUpdateType::NavigationChanged;
		Append(Next);
		FPathfindingRecord Other = Query;
		Other.Id = 3;
		Other.OwnerId = 8;
		Other.RecordingTime = 1.99;
		Append(Other);
		if (Parameters == TEXT("RepathTrail"))
		{
			FPathfindingInvalidation Invalidation;
			Invalidation.PathId = Query.PathId;
			Invalidation.Revision = Query.Revision;
			Invalidation.RecordingTime = 1.5;
			Invalidation.NavDataId = Query.NavDataId;
			Model->PathfindingInvalidations.Add(MakeShared<FPathfindingInvalidation, ESPMode::ThreadSafe>(Invalidation));
			Invalidation.Revision = 99;
			Invalidation.RecordingTime = 1.9;
			Model->PathfindingInvalidations.Add(MakeShared<FPathfindingInvalidation, ESPMode::ThreadSafe>(Invalidation));
		}

		TArray<FNavigationPathfindingRepathRow> Rows;
		View.ReadRepathRows(View.MakeKey(2), 1.99, Rows);
		TestTrue(TEXT("Cause rows do not leak a later pathfind"), Rows.IsEmpty());
		View.ReadRepathRows(View.MakeKey(2), 2., Rows);
		if (TestEqual(TEXT("Only recorded exact revision evidence appears"), Rows.Num(), Parameters == TEXT("RepathTrail") ? 3 : 2))
		{
			TestTrue(TEXT("Previous pathfind uses path revision and owner, never nearest time"),
				Rows[0].Query.QueryId == 1 && Rows[0].Kind == ENavigationPathfindingRepathRowKind::PreviousQuery);
			TestTrue(TEXT("NavigationChanged remains a recorded reason without Dirty"), Rows.Last().Text.ToString().Contains(TEXT("Recorded RepathReason")));
		}
		const int32 VisibleRows = Rows.Num();
		View.ReadRepathRows(View.MakeKey(2), 1.99, Rows);
		TestTrue(TEXT("Scrubbing backward hides even an already cached repath trail"), Rows.IsEmpty());
		View.ReadRepathRows(View.MakeKey(2), 3., Rows);
		TestEqual(TEXT("Scrubbing forward restores pathfind-time evidence from the cache"), Rows.Num(), VisibleRows);
		View.ReadRepathRows(View.MakeKey(2), 2., Rows);
		TestEqual(TEXT("Visible repath evidence stays bounded by the selected pathfind time"), Rows.Num(), VisibleRows);
	}
	else if (Parameters.StartsWith(TEXT("Inferred")))
	{
		TSharedRef<FNavigationEventReadModel> InferredModel = MakeShared<FNavigationEventReadModel>();
		const auto AppendInferred = [InferredModel](FPathfindingRecord Record)
		{
			FNavigationStateEvent Event;
			Event.Kind = ENavigationRecordKind::Pathfind;
			Event.Time = Record.RecordingTime;
			Event.SetPathfinding(MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(MoveTemp(Record)));
			InferredModel->AppendNavigationEvent(Event);
		};
		FPathfindingRecord Earlier = Query;
		Earlier.NavDataId = 20;
		Earlier.End = FVector(300., 0., 0.);
		AppendInferred(Earlier);
		FPathfindingRecord Later = Earlier;
		Later.Id = 2;
		Later.PathId = 51;
		Later.RecordingTime = 2.;
		FPathfindingInvalidation Invalidation;
		Invalidation.PathId = Earlier.PathId;
		Invalidation.NavDataId = Earlier.NavDataId;
		Invalidation.Revision = Earlier.Revision;
		Invalidation.RecordingTime = 1.5;
		if (Parameters == TEXT("InferredOwner"))
		{
			Later.OwnerId = 8;
		}
		else if (Parameters == TEXT("InferredWorld"))
		{
			Later.WorldId = 11;
		}
		else if (Parameters == TEXT("InferredNavData"))
		{
			Later.NavDataId = 21;
		}
		else if (Parameters == TEXT("InferredStart"))
		{
			Later.Start.X += 100.01;
		}
		else if (Parameters == TEXT("InferredGoal"))
		{
			Later.End.X += 25.01;
		}
		else if (Parameters == TEXT("InferredBoundary"))
		{
			Later.Start.X += 100.;
			Later.End.X += 25.;
			Later.RecordingTime = 6.5;
		}
		else if (Parameters == TEXT("InferredBefore"))
		{
			Invalidation.RecordingTime = 2.1;
		}
		else if (Parameters == TEXT("InferredEqualTime"))
		{
			Invalidation.RecordingTime = 2.;
		}
		else if (Parameters == TEXT("InferredExpired"))
		{
			Later.RecordingTime = 6.501;
		}
		else if (Parameters == TEXT("InferredInvalidationNavData"))
		{
			Invalidation.NavDataId = 21;
		}
		else if (Parameters == TEXT("InferredInvalidationRevision"))
		{
			Invalidation.Revision = 2;
		}
		else if (Parameters == TEXT("InferredMissingIdentity"))
		{
			Later.WorldId = 0;
		}
		else if (Parameters == TEXT("InferredRejected"))
		{
			Later.Kind = EPathfindingRecordKind::RejectedAttempt;
		}
		else if (Parameters == TEXT("InferredRecordedReason"))
		{
			Later.RepathReason = ENavPathUpdateType::NavigationChanged;
		}

		if (Parameters != TEXT("InferredNoInvalidation"))
		{
			InferredModel->PathfindingInvalidations.Add(MakeShared<FPathfindingInvalidation, ESPMode::ThreadSafe>(Invalidation));
		}
		if (Parameters == TEXT("InferredAmbiguous"))
		{
			FPathfindingRecord Other = Earlier;
			Other.Id = 3;
			Other.PathId = 52;
			AppendInferred(Other);
			Invalidation.PathId = Other.PathId;
			InferredModel->PathfindingInvalidations.Add(MakeShared<FPathfindingInvalidation, ESPMode::ThreadSafe>(Invalidation));
		}
		else if (Parameters == TEXT("InferredConcurrent") || Parameters == TEXT("InferredConsumed")
			|| Parameters == TEXT("InferredStaleRevision"))
		{
			FPathfindingRecord Other = Later;
			Other.Id = 3;
			Other.PathId = Parameters == TEXT("InferredStaleRevision") ? Earlier.PathId : 52;
			Other.Revision = Parameters == TEXT("InferredStaleRevision") ? 2 : 1;
			Other.RecordingTime = Parameters == TEXT("InferredConcurrent") ? 2. : 1.75;
			AppendInferred(Other);
		}
		AppendInferred(Later);
		FNavigationPathfindingViewModel& InferredView = InferredModel->GetPathfindingViewModel();
		const FNavigationPathfindingQueryKey LaterKey = InferredView.MakeKey(Later.Id);
		TArray<FNavigationPathfindingRepathRow> Rows;
		InferredView.ReadRepathRows(LaterKey, Later.RecordingTime - 0.001, Rows);
		TestTrue(TEXT("Inferred evidence is hidden before the replacement pathfind"), Rows.IsEmpty());
		InferredView.ReadRepathRows(LaterKey, Later.RecordingTime, Rows);
		const bool bExpectedLink = Parameters == TEXT("InferredLinked") || Parameters == TEXT("InferredBoundary")
			|| Parameters == TEXT("InferredWidget");
		TestEqual(TEXT("Only a unique compatible invalidated path is linked"),
			InferredModel->FindInferredPathfindingPreviousQuery(Later.Id).IsValid(), bExpectedLink);
		if (bExpectedLink && TestEqual(TEXT("An inferred link produces one distinct row"), Rows.Num(), 1))
		{
			TestTrue(TEXT("Inferred evidence never fabricates RecordedReason"),
				Rows[0].Kind == ENavigationPathfindingRepathRowKind::InferredPreviousQuery);
			TestEqual(TEXT("The link targets the earlier pathfind"), Rows[0].Query.QueryId, Earlier.Id);
			TestEqual(TEXT("Inferred wording is explicit and consistent"), Rows[0].Text.ToString(),
				FString(TEXT("Likely repath of path #50 (inferred: same owner, requested again after invalidation)")));
			TestTrue(TEXT("The earlier path can be opened through the recorded-pathfind navigation"), InferredView.SelectQuery(Rows[0].Query, false));
			TestEqual(TEXT("Opening the link pins the earlier pathfind"), InferredView.SelectedQuery.QueryId, Earlier.Id);
		}
		else if (Parameters == TEXT("InferredRecordedReason"))
		{
			TestEqual(TEXT("An explicit reason produces only recorded evidence"), Rows.Num(), 1);
			TestTrue(TEXT("An explicit recorded reason wins over inference"),
				Rows.Num() == 1 && Rows[0].Kind == ENavigationPathfindingRepathRowKind::RecordedReason);
		}
		else
		{
			TestTrue(TEXT("Rejected matches have no cause rows"), Rows.IsEmpty());
		}
		InferredView.ReadRepathRows(LaterKey, Later.RecordingTime - 0.001, Rows);
		TestTrue(TEXT("Cached inference remains hidden when scrubbing backward"), Rows.IsEmpty());
		if (Parameters == TEXT("InferredWidget"))
		{
			InferredView.SelectQuery(LaterKey, false);
			InferredView.bQueryDetails = true;
			FNavigationScopedCardExpansion ExpandCards(true);
			TSharedRef<SNavigationViewportOverlay> Overlay = SNew(SNavigationViewportOverlay).Model(InferredModel);
			Overlay->FillPathfindTab(Later.RecordingTime);
			TArray<TSharedRef<SWidget>> Pending;
			Pending.Add(Overlay->TabPanels[static_cast<int32>(SNavigationViewportOverlay::ECardTab::Repath)].ToSharedRef());
			bool bFoundInferredHeading = false;
			bool bFoundRecordedHeading = false;
			while (!Pending.IsEmpty())
			{
				const TSharedRef<SWidget> Widget = Pending.Pop();
				if (Widget->GetTypeAsString() == TEXT("STextBlock"))
				{
					const FString Text = StaticCastSharedRef<STextBlock>(Widget)->GetText().ToString();
					bFoundInferredHeading |= Text == TEXT("Inferred repath link");
					bFoundRecordedHeading |= Text == TEXT("Recorded cause trail");
				}
				FChildren* const Children = Widget->GetChildren();
				for (int32 Index = 0; Index < Children->Num(); ++Index)
				{
					Pending.Add(Children->GetChildAt(Index));
				}
			}
			TestTrue(TEXT("The pathfind details UI labels the inferred link"), bFoundInferredHeading);
			TestFalse(TEXT("The UI never labels inferred evidence as a recorded cause trail"), bFoundRecordedHeading);
			Overlay->Deactivate();
		}
	}
	else if (Parameters.StartsWith(TEXT("Attempt")))
	{
		FPathfindingRecord Attempt;
		Attempt.Id = 10;
		Attempt.OwnerId = 7;
		Attempt.WorldId = 10;
		Attempt.Kind = EPathfindingRecordKind::RejectedAttempt;
		Attempt.RejectionReason = ENavigationPathfindingRejectionReason::InvalidContext;
		Attempt.CallerResultLabel = TEXT("Invalid instigator");
		Attempt.RecordingTime = 2.;
		Attempt.Start = FVector(1., 2., 3.);
		Attempt.End = FVector(4., 5., 6.);
		Attempt.Result = static_cast<uint8>(ENavigationQueryResult::Error);
		Append(Attempt);
		View.Refresh();
		if (Parameters == TEXT("AttemptWire"))
		{
			TArray<uint8> Bytes;
			EncodePathfindingRecord(Attempt, Bytes);
			FPathfindingRecord Decoded;
			TestTrue(TEXT("Rejected attempts use the real trace encoder and decoder"), DecodePathfindingRecord(Bytes, Decoded));
			TestTrue(TEXT("Attempt kind and exact rejection reason survive"), Decoded.Kind == Attempt.Kind && Decoded.RejectionReason == Attempt.RejectionReason);
			TestEqual(TEXT("Requested start survives"), Decoded.Start, Attempt.Start);
			TestEqual(TEXT("Requested destination survives"), Decoded.End, Attempt.End);
			TestEqual(TEXT("Caller result survives"), Decoded.CallerResultLabel, Attempt.CallerResultLabel);
			const int32 InvalidLabelCount = MAX_int32;
			FMemory::Memcpy(Bytes.GetData() + 2 * sizeof(uint8), &InvalidLabelCount, sizeof(InvalidLabelCount));
			AddExpectedError(TEXT("String is too large"), EAutomationExpectedErrorFlags::Contains, 1);
			TestFalse(TEXT("A forged caller-label size is rejected before allocation"), DecodePathfindingRecord(Bytes, Decoded));
		}
		else if (Parameters == TEXT("AttemptAnalysis"))
		{
			for (uint64 Index = 11; Index <= 12; ++Index)
			{
				Attempt.Id = Index;
				Attempt.RecordingTime += 0.1;
				Append(Attempt);
			}

			View.Refresh();
			TestEqual(TEXT("Every rejected attempt is counted as failed"), View.CountQueries({}).Failed, uint64(3));
			TArray<FNavigationPathfindingIssue> Issues;
			View.ReadIssues({}, Issues);
			TestTrue(TEXT("Rejected attempts contribute to the repeated-failure rule"), Issues.ContainsByPredicate(
				[](const FNavigationPathfindingIssue& Issue)
				{
					return Issue.Rule == ENavigationPathfindingIssueRule::RepeatedFailure && Issue.QueryIds.Num() == 3;
				}));
			Model->AddMesh({RewindDebugger::FObjectId(900), 10, TEXT("Recorded mesh")});
			FNavigationPathfindingScope Scope;
			Scope.NavmeshObjectId = 900;
			Scope.WorldId = 10;
			TestEqual(TEXT("Mesh-scoped failure counts leave out attempts that name no navmesh"), View.CountQueries(Scope).Failed, uint64(0));
			TArray<FNavigationPathfindingViewModel::FQueryPtr> Rows;
			View.ReadQueries(Scope, Rows);
			TestEqual(TEXT("The mesh-scoped browser lists no attempt that names no navmesh"), Rows.Num(), 0);
			Scope.NavmeshObjectId = 0;
			View.ReadQueries(Scope, Rows);
			TestEqual(TEXT("The all-navmeshes browser retains all three rejected attempts"),
				static_cast<int32>(Algo::CountIf(Rows, [](const FNavigationPathfindingViewModel::FQueryPtr& Row)
				{
					return Row->Kind == EPathfindingRecordKind::RejectedAttempt;
				})), 3);
			TestEqual(TEXT("The all-navmeshes browser also lists the recorded query"), Rows.Num(), 4);
			View.ReadIssues(Scope, Issues);
			TestTrue(TEXT("All-navmeshes Issues include rejected repeated failures"), Issues.ContainsByPredicate(
				[](const FNavigationPathfindingIssue& Issue)
				{
					return Issue.Rule == ENavigationPathfindingIssueRule::RepeatedFailure;
				}));
		}
		else if (Parameters == TEXT("AttemptTimeline"))
		{
			Model->AddMesh({RewindDebugger::FObjectId(900), 10, TEXT("Recorded mesh")});
			Model->AddMesh({RewindDebugger::FObjectId(901), 11, TEXT("Other world mesh")});
			TArray<uint64> Owners;
			View.ReadOwners(900, Owners);
			TestFalse(TEXT("A rejected owner without a navmesh is not listed under a mesh group"), Owners.Contains(7));
			TArray<FNavigationPathfindingTimelineBar> Bars;
			FNavigationPathfindingTrack::BuildBars(*Model, 900, 7, 1.5, 3., Bars);
			TestTrue(TEXT("A rejected attempt without a navmesh has no bar on a mesh row"), Bars.IsEmpty());
			FNavigationPathfindingTrack::BuildBars(*Model, 0, 7, 1.5, 3., Bars);
			if (TestEqual(TEXT("The unscoped owner timeline includes the rejected attempt"), Bars.Num(), 1))
			{
				TestTrue(TEXT("A rejected attempt has a marker without a duration bar"), Bars[0].bNoSolve && Bars[0].Begin == Bars[0].End);
			}
		}
		else
		{
			View.SelectQuery(View.MakeKey(10), false);
			FNavigationScopedCardExpansion ExpandCards(true);
			const TSharedRef<SNavigationViewportOverlay> Overlay = SNew(SNavigationViewportOverlay).Model(Model);
			Overlay->ShowQueryDetails();
			TestTrue(TEXT("The card reports the exact pre-solve reason"), View.GetFailureText(Attempt).ToString().Contains(TEXT("invalid caller context")));
			const FNavigationPathfindingItemDetails Details = View.ReadItemDetails({View.MakeKey(Attempt.Id), EKind::Query});
			TestTrue(TEXT("Engine details retain the caller-supplied result label"), Details.Rows.ContainsByPredicate([&Attempt](const FNavigationPathfindingDetailRow& Row)
			{
				return Row.Label.ToString() == TEXT("Caller result") && Row.Value.ToString() == Attempt.CallerResultLabel;
			}));
			const TSharedPtr<const FNavigationPathfindingDrawData> AttemptData = View.GetDrawData(10, 0.);
			TestTrue(TEXT("The attempt draws requested endpoints without fabricating solve geometry"),
				AttemptData && AttemptData->Points.Num() == 2 && AttemptData->Segments.IsEmpty());
			const TSharedRef<SNavigationPathfindingBrowser> Browser = SNew(SNavigationPathfindingBrowser).Model(Model);
			Browser->RangeBegin = 0.;
			Browser->RangeEnd = 3.;
			Browser->RefreshRows();
			TArray<FString> Lines;
			Browser->CollectDiagnostics(Lines);
			TestTrue(TEXT("The browser includes the rejected attempt alongside engine pathfinds"), Lines[0].Contains(TEXT("shown=2 total=2")));
			Overlay->Deactivate();
		}
	}
	else if (Parameters == TEXT("AlwaysCorridor"))
	{
		TestNull(TEXT("Recording no longer exposes a points-only detail choice"),
			IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.Pathfinding.Detail")));
	}

	return !HasAnyErrors();
}

#endif
