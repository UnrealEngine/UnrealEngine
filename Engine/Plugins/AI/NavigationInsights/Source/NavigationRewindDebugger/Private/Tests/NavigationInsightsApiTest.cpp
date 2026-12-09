// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationEventReadModel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AsyncFunctionResult/AsyncFunctionResultString.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Misc/AutomationTest.h"
#include "NavigationInsightsApi.h"
#include "NavigationInsightsLibrary.h"
#include "NavigationInsightsTestPermissionProvider.h"
#include "NavigationPathfindingPresentation.h"
#include "NavigationPathfindingViewModel.h"
#include "NavigationStateModel.h"
#include "Templates/Function.h"
#include "ToolsetRegistry/UToolsetRegistry.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::Navigation::Rewind::PythonApiTests
{
	constexpr uint64 NavmeshId = 1;
	constexpr uint64 OtherNavmeshId = 2;
	constexpr uint64 WorldId = 40;
	constexpr uint64 PolyRefBase = 1000;

	constexpr const TCHAR* NoSessionError = TEXT("No Rewind Debugger analysis session is open");
	constexpr const TCHAR* ToolsetName = TEXT("NavigationRewindDebugger.NavigationInsightsLibrary");
	constexpr const TCHAR* ToolNames[] = {
		TEXT("GetRecordingStatus"), TEXT("SetPolygonRecording"), TEXT("SetViewsOpen"), TEXT("GetNavmeshes"), TEXT("GetBuildProgress"),
		TEXT("GetTiles"), TEXT("GetTilePolygons"), TEXT("FindPolygonAt"), TEXT("GetDirtyRequests"), TEXT("GetIssues"), TEXT("GetPathfinds"),
		TEXT("GetPathfindDetails"), TEXT("ExplainPathfindItem"), TEXT("GetPathTileCoverage"), TEXT("GetSelection"), TEXT("SelectNavmesh"),
		TEXT("SelectPolygon"), TEXT("SelectTile"), TEXT("SelectLink"), TEXT("SelectPathfind"), TEXT("InspectPathfindItem"), TEXT("ClearSelection")};

	/** Calls Call inside a script context, as Python and tool calls do, and returns the script error it raised. */
	FString CaptureScriptError(TFunction<void()>&& Call)
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Call));
		return Capture.GetCapturedMessage();
	}

	/** Two triangles that share a diagonal: polygon 0 is (0, 1, 2) and polygon 1 is (0, 2, 3) of a 100 cm square. */
	static TSharedRef<FNavigationTilePolygons> MakeSquarePolygons()
	{
		const TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>();
		Polygons->Vertices = {FVector(0., 0., 0.), FVector(100., 0., 0.), FVector(100., 100., 0.), FVector(0., 100., 0.)};
		Polygons->TriangleIndices = {0, 1, 2, 0, 2, 3};
		Polygons->TrianglePolygons = {0, 1};
		Polygons->OutlineIndices = {0, 1, 1, 2, 2, 0, 0, 2, 2, 3, 3, 0};
		Polygons->Areas = {1, 1};
		Polygons->Flags = {1, 2};
		Polygons->Centers = {FVector(66., 33., 0.), FVector(33., 66., 0.)};
		Polygons->Bounds = FBox(FVector(0., 0., 0.), FVector(100., 100., 0.));
		Polygons->FittedBounds = Polygons->Bounds;
		Polygons->PolyRefBase = PolyRefBase;
		Polygons->PayloadBytes = 512;
		FNavigationRecordedLink Link;
		Link.Id = 5001;
		Link.Start = FVector(10., 10., 0.);
		Link.End = FVector(90., 90., 0.);
		Link.Area = 1;
		Link.bBidirectional = true;
		Polygons->Links.Add(Link);
		return Polygons;
	}

	static FNavigationStateEvent MakeTile(uint64 Id, double Time, int32 X, int32 Y, ENavigationTileState State, bool bWithPolygons)
	{
		FNavigationStateEvent Event;
		Event.NavDataId = Id;
		Event.Time = Time;
		Event.Kind = ENavigationRecordKind::Tiles;
		Event.Tile = {X, Y, 0};
		Event.TileState = State;
		Event.SetBounds(FBox(FVector(X * 100., Y * 100., 0.), FVector((X + 1) * 100., (Y + 1) * 100., 0.)));
		if (bWithPolygons)
		{
			Event.SetPolygons(MakeSquarePolygons());
			// A path-pinned snapshot is drawable without a viewer window, which the test model has none of.
			Event.bPathPinned = true;
		}

		return Event;
	}

	static void AddPathfind(FNavigationEventReadModel& Model, uint64 Id, double Time, ENavigationQueryResult::Type Result, bool bPartial,
		TConstArrayView<uint16> CorridorFlags = {}, bool bHasCorridorFlags = true)
	{
		UE::Navigation::FPathfindingRecord Record;
		Record.Id = Id;
		Record.NavDataId = NavmeshId;
		Record.OwnerId = 77;
		Record.WorldId = WorldId;
		Record.RecordingTime = Time;
		Record.Result = static_cast<uint8>(Result);
		Record.bPartial = bPartial;
		Record.Start = FVector(10., 10., 0.);
		Record.End = FVector(90., 90., 0.);
		Record.Cost = 12.5;
		Record.Length = 113.;
		Record.Points = {{FVector(10., 10., 0.), PolyRefBase, 0, 0}, {FVector(50., 50., 0.), PolyRefBase, 0, 0},
			{FVector(90., 90., 0.), PolyRefBase + 1, 0, 0}};
		Record.Diagnostics.Stage = ENavigationPathfindingStage::Complete;
		Record.Diagnostics.Corridor = {PolyRefBase, PolyRefBase + 1};
		Record.Diagnostics.CorridorAreas = {1, 1};
		Record.Diagnostics.CorridorCosts = {1.5, 2.5};
		Record.Diagnostics.CorridorFlags = TArray<uint16>(CorridorFlags);
		Record.Diagnostics.bHasCorridorFlags = bHasCorridorFlags;
		FNavigationStateEvent Event;
		Event.NavDataId = NavmeshId;
		Event.Time = Time;
		Event.Kind = ENavigationRecordKind::Pathfind;
		Event.SetPathfinding(MakeShared<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Record));
		Model.AppendNavigationEvent(Event);
	}

	/**
	 * Fills a model like a short recording: two navmeshes in one server world, tiles in every build state at time 2, one tile with
	 * polygons, a dirty request, an issue and ten pathfinds on navmesh 1 (five complete, three partial, two failed).
	 */
	static void FillModel(FNavigationEventReadModel& Model)
	{
		Model.SetWorldMetadata({WorldId, TEXT("TestWorld"), ENavigationRecordedWorldRole::DedicatedServer});
		Model.AddMesh({::RewindDebugger::FObjectId(NavmeshId), WorldId, TEXT("Nav1")});
		Model.AddMesh({::RewindDebugger::FObjectId(OtherNavmeshId), WorldId, TEXT("Nav2")});
		FNavigationStateEvent Info;
		Info.NavDataId = NavmeshId;
		Info.Time = 0.5;
		Info.Kind = ENavigationRecordKind::Info;
		FNavigationStateEventRarePayload& InfoRare = Info.GetOrAddRarePayload();
		InfoRare.AgentName = TEXT("Default");
		InfoRare.AgentRadius = 34.;
		InfoRare.AgentHeight = 144.;
		InfoRare.NavDataClass = TEXT("RecastNavMesh");
		InfoRare.AreaClasses.Add(1, TEXT("Ground"));
		Model.AppendNavigationEvent(Info);

		Model.AppendNavigationEvent(MakeTile(NavmeshId, 1., 0, 0, ENavigationTileState::Rebuilt, true));
		Model.AppendNavigationEvent(MakeTile(NavmeshId, 2., 1, 0, ENavigationTileState::Dirty, false));
		Model.AppendNavigationEvent(MakeTile(NavmeshId, 2., 2, 0, ENavigationTileState::Queued, false));
		Model.AppendNavigationEvent(MakeTile(NavmeshId, 2., 3, 0, ENavigationTileState::Running, false));

		FNavigationStateEvent Dirty;
		Dirty.NavDataId = NavmeshId;
		Dirty.Time = 1.5;
		Dirty.Kind = ENavigationRecordKind::Dirty;
		Dirty.SetBounds(FBox(FVector(100., 0., 0.), FVector(200., 100., 50.)));
		FNavigationStateEventDirtyPayload& DirtyPayload = Dirty.GetOrAddDirtyPayload();
		DirtyPayload.Source = TEXT("Door");
		DirtyPayload.DirtySequence = 1;
		DirtyPayload.TileMarks = 1;
		DirtyPayload.MarkedTiles = {FIntPoint(1, 0)};
		Model.AppendNavigationEvent(Dirty);

		FNavigationStateEvent Issue;
		Issue.NavDataId = NavmeshId;
		Issue.Time = 1.8;
		Issue.Kind = ENavigationRecordKind::Issue;
		FNavigationStateEventRarePayload& IssueRare = Issue.GetOrAddRarePayload();
		IssueRare.IssueKey = TEXT("issue-1");
		IssueRare.Detail = TEXT("Slow tile build");
		IssueRare.Rule = TEXT("SlowTileBuild");
		IssueRare.bIssueRaised = true;
		Model.AppendNavigationEvent(Issue);

		UE::Navigation::FPathfindingIdentity Identity;
		Identity.Id = NavmeshId;
		Identity.ObjectId = NavmeshId;
		Identity.WorldId = WorldId;
		Identity.Kind = UE::Navigation::EPathfindingOwnerKind::NavigationData;
		Model.PathfindingIdentities.Add(Identity.Id, Identity);
		for (uint64 Index = 1; Index <= 10; ++Index)
		{
			const bool bFailed = Index > 8;
			const bool bPartial = Index > 5 && !bFailed;
			AddPathfind(Model, Index, 3. + Index, bFailed ? ENavigationQueryResult::Fail : ENavigationQueryResult::Success, bPartial);
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPythonApiLimitsTest,
	"System.Navigation.Insights.Rewind.PythonApi.Limits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPythonApiLimitsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Api;
	TestEqual(TEXT("A zero count is raised to one"), ClampCount(0), 1);
	TestEqual(TEXT("A negative count is raised to one"), ClampCount(-5), 1);
	TestEqual(TEXT("A count inside the range is kept"), ClampCount(25), 25);
	TestEqual(TEXT("A huge count is cut to the ceiling"), ClampCount(MAX_int32), NavigationInsightsLimits::MaxListCount);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPythonApiNavmeshesTest,
	"System.Navigation.Insights.Rewind.PythonApi.Navmeshes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPythonApiNavmeshesTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Api;
	using namespace UE::Navigation::Rewind::PythonApiTests;
	FNavigationEventReadModel Model;
	FillModel(Model);

	TArray<FNavigationInsightsNavmesh> Navmeshes;
	BuildNavmeshes(Model, 5., 100, Navmeshes);
	if (!TestEqual(TEXT("Both navmeshes are listed"), Navmeshes.Num(), 2))
	{
		return false;
	}

	const FNavigationInsightsNavmesh& Busy = Navmeshes[0];
	TestEqual(TEXT("The navmesh with activity sorts first"), Busy.Id, static_cast<int64>(NavmeshId));
	TestEqual(TEXT("The name is the recorded name"), Busy.Name, FString(TEXT("Nav1")));
	TestEqual(TEXT("The world id is the recorded world"), Busy.WorldId, static_cast<int64>(WorldId));
	TestEqual(TEXT("The world role comes from the world metadata"), Busy.WorldRole, ENavigationInsightsWorldRole::DedicatedServer);
	TestEqual(TEXT("The world name comes from the world metadata"), Busy.WorldName, FString(TEXT("TestWorld")));
	TestEqual(TEXT("Pathfinds are counted"), Busy.PathfindCount, 10);
	TestTrue(TEXT("A navmesh with state exists at the time"), Busy.bExistsAtTime);
	TestEqual(TEXT("The agent comes from the Info row"), Busy.AgentName, FString(TEXT("Default")));
	TestEqual(TEXT("The agent radius comes from the Info row"), static_cast<double>(Busy.AgentRadius), 34.);
	TestEqual(TEXT("Every recorded tile is counted"), Busy.TileCount, 4);
	TestEqual(TEXT("One tile holds polygons"), Busy.PolygonTileCount, 1);
	TestEqual(TEXT("The area classes are listed"), Busy.Areas.Num(), 1);
	if (Busy.Areas.Num() == 1)
	{
		TestEqual(TEXT("The area name is recorded"), Busy.Areas[0].Name, FString(TEXT("Ground")));
	}

	BuildNavmeshes(Model, 5., 1, Navmeshes);
	TestEqual(TEXT("MaxCount limits the list"), Navmeshes.Num(), 1);

	uint64 Resolved = 0;
	FString Error;
	TestFalse(TEXT("Id 0 is ambiguous with two navmeshes and none selected"), ResolveNavmeshId(Model, 0, Resolved, Error));
	TestFalse(TEXT("The ambiguity names the reason"), Error.IsEmpty());
	Error.Reset();
	TestFalse(TEXT("An unknown id fails"), ResolveNavmeshId(Model, 99, Resolved, Error));
	TestTrue(TEXT("The unknown id error names the id"), Error.Contains(TEXT("99")));
	Error.Reset();
	TestTrue(TEXT("A recorded id resolves"), ResolveNavmeshId(Model, 2, Resolved, Error));
	TestEqual(TEXT("The resolved id is the one asked for"), Resolved, OtherNavmeshId);
	Model.SelectMesh(RewindDebugger::FObjectId(NavmeshId));
	TestTrue(TEXT("Id 0 resolves to the selected navmesh"), ResolveNavmeshId(Model, 0, Resolved, Error));
	TestEqual(TEXT("The selected navmesh is used"), Resolved, NavmeshId);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPythonApiTilesTest,
	"System.Navigation.Insights.Rewind.PythonApi.Tiles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPythonApiTilesTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Api;
	using namespace UE::Navigation::Rewind::PythonApiTests;
	FNavigationEventReadModel Model;
	FillModel(Model);
	FString Error;

	FNavigationInsightsBuildProgress Progress;
	if (!TestTrue(TEXT("Build progress reads"), BuildBuildProgress(Model, 5., NavmeshId, Progress, Error)))
	{
		AddError(Error);
		return false;
	}

	TestEqual(TEXT("One tile is dirty"), Progress.DirtyTiles, 1);
	TestEqual(TEXT("One tile is queued"), Progress.QueuedTiles, 1);
	TestEqual(TEXT("One tile is running"), Progress.RunningTiles, 1);
	TestEqual(TEXT("One tile holds polygons"), Progress.PolygonTiles, 1);
	TestEqual(TEXT("One issue is active"), Progress.IssueCount, 1);
	TestEqual(TEXT("One dirty request is recorded"), Progress.DirtyRequestCount, 1);
	TestEqual(TEXT("The dirty request is unfinished"), Progress.UnfinishedDirtyRequestCount, 1);

	FNavigationInsightsTileList Tiles;
	TestTrue(TEXT("All tiles read"), BuildTiles(Model, 5., NavmeshId, ENavigationInsightsTileFilter::All, false, FBox(ForceInit), 100, Tiles, Error));
	TestEqual(TEXT("All four tiles are listed"), Tiles.Tiles.Num(), 4);
	TestEqual(TEXT("The total counts every match"), Tiles.TotalCount, 4);
	TestFalse(TEXT("Nothing was cut"), Tiles.bTruncated);
	if (Tiles.Tiles.Num() == 4)
	{
		TestEqual(TEXT("Tiles sort by x"), Tiles.Tiles[1].X, 1);
		TestEqual(TEXT("A dirty tile reports its state"), Tiles.Tiles[1].State, ENavigationInsightsTileState::Dirty);
		TestTrue(TEXT("A dirty tile is flagged"), Tiles.Tiles[1].bDirty);
		TestTrue(TEXT("The polygon tile says so"), Tiles.Tiles[0].bHasPolygons);
		TestEqual(TEXT("The polygon tile counts its polygons"), Tiles.Tiles[0].PolygonCount, 2);
		TestEqual(TEXT("The polygon tile counts its links"), Tiles.Tiles[0].LinkCount, 1);
	}

	TestTrue(TEXT("Waiting tiles read"), BuildTiles(Model, 5., NavmeshId, ENavigationInsightsTileFilter::Waiting, false, FBox(ForceInit), 100, Tiles, Error));
	TestEqual(TEXT("Dirty, queued and running tiles wait"), Tiles.Tiles.Num(), 3);
	TestTrue(TEXT("Polygon tiles read"), BuildTiles(Model, 5., NavmeshId, ENavigationInsightsTileFilter::WithPolygons, false, FBox(ForceInit), 100, Tiles, Error));
	TestEqual(TEXT("One tile has polygons"), Tiles.Tiles.Num(), 1);
	TestTrue(TEXT("A limit reads"), BuildTiles(Model, 5., NavmeshId, ENavigationInsightsTileFilter::All, false, FBox(ForceInit), 2, Tiles, Error));
	TestEqual(TEXT("MaxCount limits the tiles"), Tiles.Tiles.Num(), 2);
	TestEqual(TEXT("The total still counts every match"), Tiles.TotalCount, 4);
	TestTrue(TEXT("The cut is reported"), Tiles.bTruncated);

	const FBox Window(FVector(150., 0., 0.), FVector(250., 100., 0.));
	TestTrue(TEXT("A bounds filter reads"), BuildTiles(Model, 5., NavmeshId, ENavigationInsightsTileFilter::All, true, Window, 100, Tiles, Error));
	TestEqual(TEXT("Only the tiles that overlap the bounds in XY are listed"), Tiles.Tiles.Num(), 2);

	TestTrue(TEXT("Time before the tiles reads"), BuildTiles(Model, 0.8, NavmeshId, ENavigationInsightsTileFilter::All, false, FBox(ForceInit), 100, Tiles, Error));
	TestEqual(TEXT("No tile exists before its first event"), Tiles.Tiles.Num(), 0);

	TestFalse(TEXT("An unknown navmesh fails"), BuildTiles(Model, 5., 99, ENavigationInsightsTileFilter::All, false, FBox(ForceInit), 100, Tiles, Error));
	TestFalse(TEXT("The failure says why"), Error.IsEmpty());
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPythonApiPolygonsTest,
	"System.Navigation.Insights.Rewind.PythonApi.Polygons",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPythonApiPolygonsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Api;
	using namespace UE::Navigation::Rewind::PythonApiTests;
	FNavigationEventReadModel Model;
	FillModel(Model);
	FString Error;

	FNavigationInsightsTilePolygons Polygons;
	if (!TestTrue(TEXT("Tile polygons read"), BuildTilePolygons(Model, 5., NavmeshId, 0, 0, 0, 100, Polygons, Error)))
	{
		AddError(Error);
		return false;
	}

	TestEqual(TEXT("The polygon id base is the recorded base"), Polygons.PolygonIdBase, static_cast<int64>(PolyRefBase));
	TestEqual(TEXT("Two polygons are recorded"), Polygons.TotalPolygons, 2);
	if (!TestEqual(TEXT("Two polygons are returned"), Polygons.Polygons.Num(), 2))
	{
		return false;
	}

	TestEqual(TEXT("A polygon id is the base plus its index"), Polygons.Polygons[1].PolygonId, static_cast<int64>(PolyRefBase + 1));
	if (TestEqual(TEXT("A polygon has three corners"), Polygons.Polygons[0].Vertices.Num(), 3))
	{
		TestEqual(TEXT("The outline order is kept"), Polygons.Polygons[0].Vertices[1], FVector(100., 0., 0.));
	}
	TestEqual(TEXT("The area name comes from the navmesh"), Polygons.Polygons[0].AreaName, FString(TEXT("Ground")));
	TestEqual(TEXT("Flags are recorded"), static_cast<int32>(Polygons.Polygons[1].Flags), 2);
	TestEqual(TEXT("The center is the recorded center"), Polygons.Polygons[0].Center, FVector(66., 33., 0.));
	TestTrue(TEXT("The bounds hold the corners"), Polygons.Polygons[1].Bounds.IsInsideOrOn(FVector(0., 100., 0.)));
	if (TestEqual(TEXT("The link is listed"), Polygons.Links.Num(), 1))
	{
		TestEqual(TEXT("The link id is recorded"), Polygons.Links[0].Id, static_cast<int64>(5001));
		TestEqual(TEXT("The link index is the index in the tile"), Polygons.Links[0].LinkIndex, 0);
		TestTrue(TEXT("The link direction is recorded"), Polygons.Links[0].bBidirectional);
		TestEqual(TEXT("The link area name comes from the navmesh"), Polygons.Links[0].AreaName, FString(TEXT("Ground")));
	}

	TestTrue(TEXT("A limit reads"), BuildTilePolygons(Model, 5., NavmeshId, 0, 0, 0, 1, Polygons, Error));
	TestEqual(TEXT("MaxPolygons limits the polygons"), Polygons.Polygons.Num(), 1);
	TestTrue(TEXT("The cut is reported"), Polygons.bTruncated);
	TestEqual(TEXT("The total still counts every polygon"), Polygons.TotalPolygons, 2);

	Error.Reset();
	TestFalse(TEXT("A tile without polygons fails"), BuildTilePolygons(Model, 5., NavmeshId, 1, 0, 0, 100, Polygons, Error));
	TestFalse(TEXT("The failure says why"), Error.IsEmpty());
	TestEqual(TEXT("A failed read leaves no polygons"), Polygons.Polygons.Num(), 0);

	FNavigationInsightsPolygon Found;
	TestTrue(TEXT("A polygon is found by location"), BuildPolygonAt(Model, 5., NavmeshId, FVector(70., 30., 0.), Found, Error));
	TestEqual(TEXT("The location is inside polygon 0"), Found.PolygonIndex, 0);
	TestEqual(TEXT("The found polygon names its id"), Found.PolygonId, static_cast<int64>(PolyRefBase));
	TestTrue(TEXT("The other half is found too"), BuildPolygonAt(Model, 5., NavmeshId, FVector(30., 70., 0.), Found, Error));
	TestEqual(TEXT("The location is inside polygon 1"), Found.PolygonIndex, 1);
	Error.Reset();
	TestFalse(TEXT("A location off the navmesh fails"), BuildPolygonAt(Model, 5., NavmeshId, FVector(5000., 5000., 0.), Found, Error));
	TestFalse(TEXT("The failure says why"), Error.IsEmpty());

	// Without a usable outline the corners come from the detail triangles.
	FNavigationTilePolygons NoOutline = *MakeSquarePolygons();
	NoOutline.OutlineIndices.Reset();
	TArray<TArray<FVector>> Corners;
	GetPolygonCorners(NoOutline, Corners);
	if (TestEqual(TEXT("The fallback gives one corner list per polygon"), Corners.Num(), 2))
	{
		TestEqual(TEXT("The fallback polygon has three corners"), Corners[0].Num(), 3);
		TestEqual(TEXT("The second polygon shares two corners with the first"), Corners[1].Num(), 3);
	}

	// An outline that ends mid-polygon is not trusted.
	FNavigationTilePolygons BrokenOutline = *MakeSquarePolygons();
	BrokenOutline.OutlineIndices = {0, 1, 1, 2};
	GetPolygonCorners(BrokenOutline, Corners);
	TestEqual(TEXT("A broken outline falls back to the triangles"), Corners.Num(), 2);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPythonApiDirtyAndIssuesTest,
	"System.Navigation.Insights.Rewind.PythonApi.DirtyAndIssues",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPythonApiDirtyAndIssuesTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Api;
	using namespace UE::Navigation::Rewind::PythonApiTests;
	FNavigationEventReadModel Model;
	FillModel(Model);
	FString Error;

	FNavigationInsightsDirtyRequestList Requests;
	TestTrue(TEXT("Dirty requests read"), BuildDirtyRequests(Model, 5., NavmeshId, false, 100, Requests, Error));
	if (TestEqual(TEXT("One dirty request is listed"), Requests.Requests.Num(), 1))
	{
		TestEqual(TEXT("The source is recorded"), Requests.Requests[0].Source, FString(TEXT("Door")));
		TestEqual(TEXT("The sequence is recorded"), Requests.Requests[0].Sequence, static_cast<int64>(1));
		TestFalse(TEXT("The request has not completed"), Requests.Requests[0].bCompleted);
		TestEqual(TEXT("The request marked one tile"), Requests.Requests[0].MarkedTileCount, 1);
	}

	TestTrue(TEXT("Unfinished requests read"), BuildDirtyRequests(Model, 5., NavmeshId, true, 100, Requests, Error));
	TestEqual(TEXT("The unfinished request is listed"), Requests.Requests.Num(), 1);
	TestTrue(TEXT("Requests before their time read"), BuildDirtyRequests(Model, 1.2, NavmeshId, false, 100, Requests, Error));
	TestEqual(TEXT("A request after the time is not listed"), Requests.Requests.Num(), 0);

	FNavigationInsightsIssueList Issues;
	TestTrue(TEXT("Issues read"), BuildIssues(Model, 5., NavmeshId, 100, Issues, Error));
	if (TestEqual(TEXT("One issue is listed"), Issues.Issues.Num(), 1))
	{
		TestEqual(TEXT("The issue key is recorded"), Issues.Issues[0].Key, FString(TEXT("issue-1")));
		TestEqual(TEXT("The issue rule is recorded"), Issues.Issues[0].Rule, FString(TEXT("SlowTileBuild")));
		TestEqual(TEXT("The issue message is recorded"), Issues.Issues[0].Message, FString(TEXT("Slow tile build")));
		TestFalse(TEXT("The issue has a readable title"), Issues.Issues[0].Title.IsEmpty());
	}

	TestTrue(TEXT("Issues before their time read"), BuildIssues(Model, 1., NavmeshId, 100, Issues, Error));
	TestEqual(TEXT("An issue after the time is not listed"), Issues.Issues.Num(), 0);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPythonApiPathfindsTest,
	"System.Navigation.Insights.Rewind.PythonApi.Pathfinds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPythonApiPathfindsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Api;
	using namespace UE::Navigation::Rewind::PythonApiTests;
	FNavigationEventReadModel Model;
	FillModel(Model);
	FString Error;

	FNavigationInsightsPathfindList List;
	if (!TestTrue(TEXT("Pathfinds read"), BuildPathfinds(Model, 0, 0, -1., -1., ENavigationInsightsPathfindFilter::All, 0, 100, List, Error)))
	{
		AddError(Error);
		return false;
	}

	TestEqual(TEXT("Every pathfind is counted"), List.TotalCount, 10);
	if (!TestEqual(TEXT("Every pathfind is listed"), List.Pathfinds.Num(), 10))
	{
		return false;
	}

	TestEqual(TEXT("Pathfinds are listed oldest first"), List.Pathfinds[0].Id, static_cast<int64>(1));
	TestEqual(TEXT("The pathfind names its navmesh"), List.Pathfinds[0].NavmeshId, static_cast<int64>(NavmeshId));
	TestEqual(TEXT("The pathfind time is recorded"), List.Pathfinds[0].Time, 4.);
	TestEqual(TEXT("The path point count is recorded"), List.Pathfinds[0].PointCount, 3);
	TestEqual(TEXT("The corridor count is recorded"), List.Pathfinds[0].CorridorPolygonCount, 2);
	TestEqual(TEXT("The stage is recorded"), List.Pathfinds[0].Stage, ENavigationInsightsPathfindStage::Complete);
	TestEqual(TEXT("A complete pathfind says so"), List.Pathfinds[0].ResultText, FString(TEXT("Complete")));

	TestTrue(TEXT("Complete pathfinds read"), BuildPathfinds(Model, 0, 0, -1., -1., ENavigationInsightsPathfindFilter::Complete, 0, 100, List, Error));
	TestEqual(TEXT("Five pathfinds are complete"), List.TotalCount, 5);
	TestTrue(TEXT("Partial pathfinds read"), BuildPathfinds(Model, 0, 0, -1., -1., ENavigationInsightsPathfindFilter::Partial, 0, 100, List, Error));
	TestEqual(TEXT("Three pathfinds are partial"), List.TotalCount, 3);
	TestTrue(TEXT("Failed pathfinds read"), BuildPathfinds(Model, 0, 0, -1., -1., ENavigationInsightsPathfindFilter::Failed, 0, 100, List, Error));
	TestEqual(TEXT("Two pathfinds failed"), List.TotalCount, 2);
	if (TestEqual(TEXT("The failed pathfinds are listed"), List.Pathfinds.Num(), 2))
	{
		TestEqual(TEXT("A failed pathfind says so"), List.Pathfinds[0].ResultText, FString(TEXT("Failed")));
		TestEqual(TEXT("The failed result is recorded"), List.Pathfinds[0].Result, ENavigationQueryResult::Fail);
	}

	TestTrue(TEXT("A time window reads"), BuildPathfinds(Model, 0, 0, 6., 8., ENavigationInsightsPathfindFilter::All, 0, 100, List, Error));
	TestEqual(TEXT("Only pathfinds inside the window are listed"), List.TotalCount, 3);
	TestTrue(TEXT("A navmesh filter reads"), BuildPathfinds(Model, OtherNavmeshId, 0, -1., -1., ENavigationInsightsPathfindFilter::All, 0, 100, List, Error));
	TestEqual(TEXT("The other navmesh has no pathfinds"), List.TotalCount, 0);
	TestTrue(TEXT("A world filter reads"), BuildPathfinds(Model, 0, WorldId, -1., -1., ENavigationInsightsPathfindFilter::All, 0, 100, List, Error));
	TestEqual(TEXT("The recorded world matches"), List.TotalCount, 10);
	TestTrue(TEXT("Another world reads"), BuildPathfinds(Model, 0, 41, -1., -1., ENavigationInsightsPathfindFilter::All, 0, 100, List, Error));
	TestEqual(TEXT("Another world has no pathfinds"), List.TotalCount, 0);

	TestTrue(TEXT("A first page reads"), BuildPathfinds(Model, 0, 0, -1., -1., ENavigationInsightsPathfindFilter::All, 0, 4, List, Error));
	TestEqual(TEXT("A page holds MaxCount pathfinds"), List.Pathfinds.Num(), 4);
	TestTrue(TEXT("The page is marked as cut"), List.bTruncated);
	TestEqual(TEXT("The total still counts every match"), List.TotalCount, 10);
	TestTrue(TEXT("A last page reads"), BuildPathfinds(Model, 0, 0, -1., -1., ENavigationInsightsPathfindFilter::All, 8, 4, List, Error));
	TestEqual(TEXT("The last page holds the rest"), List.Pathfinds.Num(), 2);
	TestFalse(TEXT("The last page is not cut"), List.bTruncated);
	if (List.Pathfinds.Num() == 2)
	{
		TestEqual(TEXT("StartIndex skips matches"), List.Pathfinds[0].Id, static_cast<int64>(9));
	}

	Error.Reset();
	TestFalse(TEXT("An unknown navmesh fails"), BuildPathfinds(Model, 99, 0, -1., -1., ENavigationInsightsPathfindFilter::All, 0, 100, List, Error));
	TestFalse(TEXT("The failure says why"), Error.IsEmpty());
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPythonApiPathfindDetailsTest,
	"System.Navigation.Insights.Rewind.PythonApi.PathfindDetails",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPythonApiPathfindDetailsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Api;
	using namespace UE::Navigation::Rewind::PythonApiTests;
	FNavigationEventReadModel Model;
	FillModel(Model);
	FString Error;

	FNavigationInsightsPathfindDetails Details;
	if (!TestTrue(TEXT("One pathfind reads in full"), BuildPathfindDetails(Model, 1, 100, 100, Details, Error)))
	{
		AddError(Error);
		return false;
	}

	TestEqual(TEXT("The summary names the pathfind"), Details.Summary.Id, static_cast<int64>(1));
	TestEqual(TEXT("The summary cost is recorded"), Details.Summary.Cost, 12.5);
	TestEqual(TEXT("The summary start is recorded"), Details.Summary.Start, FVector(10., 10., 0.));
	TestEqual(TEXT("The stage is repeated at the top"), Details.Stage, ENavigationInsightsPathfindStage::Complete);
	if (TestEqual(TEXT("Every path point is returned"), Details.Points.Num(), 3))
	{
		TestEqual(TEXT("A path point keeps its location"), Details.Points[1].Location, FVector(50., 50., 0.));
		TestEqual(TEXT("A path point names its polygon"), Details.Points[2].PolygonId, static_cast<int64>(PolyRefBase + 1));
	}
	if (TestEqual(TEXT("Every corridor polygon is returned"), Details.Corridor.Num(), 2))
	{
		TestEqual(TEXT("A corridor polygon keeps its id"), Details.Corridor[1].PolygonId, static_cast<int64>(PolyRefBase + 1));
		TestEqual(TEXT("A corridor polygon keeps its cost"), Details.Corridor[1].Cost, 2.5);
		TestEqual(TEXT("A corridor polygon keeps its index"), Details.Corridor[1].Index, 1);
		TestEqual(TEXT("A corridor polygon names its area from the navmesh"), Details.Corridor[0].AreaName, FString(TEXT("Ground")));
	}

	TestFalse(TEXT("A full read is not cut"), Details.bTruncated);
	TestTrue(TEXT("Limits read"), BuildPathfindDetails(Model, 1, 2, 1, Details, Error));
	TestEqual(TEXT("MaxPoints limits the path points"), Details.Points.Num(), 2);
	TestEqual(TEXT("MaxCorridor limits the corridor"), Details.Corridor.Num(), 1);
	TestTrue(TEXT("The cut is reported"), Details.bTruncated);

	Error.Reset();
	TestFalse(TEXT("An unknown pathfind fails"), BuildPathfindDetails(Model, 999, 100, 100, Details, Error));
	TestTrue(TEXT("The failure names the id"), Error.Contains(TEXT("999")));
	TestEqual(TEXT("A failed read leaves nothing"), Details.Points.Num(), 0);

	FNavigationInsightsItemExplanation Explanation;
	TestTrue(TEXT("A corridor polygon is explained"), BuildItemExplanation(Model, 1, PolyRefBase + 1, false, Explanation, Error));
	TestTrue(TEXT("The pathfind is found"), Explanation.bPathfindFound);
	TestTrue(TEXT("The polygon is in the corridor"), Explanation.bIsInCorridor);
	TestEqual(TEXT("The corridor index is reported"), Explanation.CorridorIndex, 1);
	TestTrue(TEXT("A polygon outside the corridor is explained"), BuildItemExplanation(Model, 1, 424242, false, Explanation, Error));
	TestFalse(TEXT("The outside polygon is not in the corridor"), Explanation.bIsInCorridor);
	TestFalse(TEXT("The outside polygon has a reason"), Explanation.Reason.IsEmpty());
	TestTrue(TEXT("A polygon outside a recorded corridor is known to be outside"), Explanation.bIsCorridorMembershipKnown);
	TestTrue(TEXT("A link without recorded geometry is explained"), BuildItemExplanation(Model, 1, 31337, true, Explanation, Error));
	TestFalse(TEXT("A link without recorded geometry is not reported in the corridor"), Explanation.bIsInCorridor);
	TestFalse(TEXT("A link without recorded geometry has unknown corridor membership"), Explanation.bIsCorridorMembershipKnown);
	Error.Reset();
	TestFalse(TEXT("An unknown pathfind cannot be explained"), BuildItemExplanation(Model, 999, 1, false, Explanation, Error));
	TestFalse(TEXT("The failure says why"), Error.IsEmpty());

	TArray<FNavigationInsightsPathTileCoverage> Coverage;
	BuildPathTileCoverage(Model, 3, Coverage);
	TestEqual(TEXT("Coverage lists the newest pathfinds"), Coverage.Num(), 3);
	if (Coverage.Num() == 3)
	{
		TestEqual(TEXT("Coverage is newest first"), Coverage[0].PathfindId, static_cast<int64>(10));
		TestEqual(TEXT("Coverage counts the corridor"), Coverage[0].CorridorPolygons, 2);
	}

	AddPathfind(Model, 50, 14., ENavigationQueryResult::Success, false, {3, 4});
	AddPathfind(Model, 51, 15., ENavigationQueryResult::Success, false, {0, 0}, false);
	TestTrue(TEXT("A pathfind with captured flags reads"), BuildPathfindDetails(Model, 50, 100, 100, Details, Error));
	if (TestEqual(TEXT("The pathfind with captured flags has its corridor"), Details.Corridor.Num(), 2))
	{
		TestEqual(TEXT("Captured corridor flags are returned"), Details.Corridor[1].Flags, 4);
	}
	TestTrue(TEXT("A version 1 pathfind reads"), BuildPathfindDetails(Model, 51, 100, 100, Details, Error));
	if (TestEqual(TEXT("The version 1 pathfind has its corridor"), Details.Corridor.Num(), 2))
	{
		TestEqual(TEXT("Uncaptured corridor flags read as unknown, not zero"), Details.Corridor[0].Flags, -1);
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPythonApiPathTileCoverageTest,
	"System.Navigation.Insights.Rewind.PythonApi.PathTileCoverage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPythonApiPathTileCoverageTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Api;
	using namespace UE::Navigation::Rewind::PythonApiTests;
	FNavigationEventReadModel Model;
	FillModel(Model);

	// Two corridor polygons on the recorded tile and two on tile ref 2000, which has no recorded geometry.
	const auto AddLongPathfind = [&Model](uint64 Id, double Time)
	{
		UE::Navigation::FPathfindingRecord Record;
		Record.Id = Id;
		Record.NavDataId = NavmeshId;
		Record.OwnerId = 77;
		Record.WorldId = WorldId;
		Record.RecordingTime = Time;
		Record.Result = static_cast<uint8>(ENavigationQueryResult::Success);
		Record.Start = FVector(10., 10., 0.);
		Record.End = FVector(590., 90., 0.);
		Record.Points = {{FVector(10., 10., 0.), PolyRefBase, 0, 0}, {FVector(590., 90., 0.), 2001, 0, 0}};
		Record.Diagnostics.Stage = ENavigationPathfindingStage::Complete;
		Record.Diagnostics.Corridor = {PolyRefBase, PolyRefBase + 1, 2000, 2001};
		FNavigationStateEvent Event;
		Event.NavDataId = NavmeshId;
		Event.Time = Time;
		Event.Kind = ENavigationRecordKind::Pathfind;
		Event.SetPathfinding(MakeShared<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Record));
		Model.AppendNavigationEvent(Event);
	};
	const auto FindCoverage = [](const TArray<FNavigationInsightsPathTileCoverage>& Coverage, int64 Id)
	{
		return Coverage.FindByPredicate([Id](const FNavigationInsightsPathTileCoverage& Entry)
		{
			return Entry.PathfindId == Id;
		});
	};

	AddLongPathfind(11, 20.);
	AddLongPathfind(12, 25.);
	TArray<FNavigationInsightsPathTileCoverage> Coverage;
	BuildPathTileCoverage(Model, 100, Coverage);
	const FNavigationInsightsPathTileCoverage* Full = FindCoverage(Coverage, 1);
	const FNavigationInsightsPathTileCoverage* Partial = FindCoverage(Coverage, 11);
	if (!TestNotNull(TEXT("A fully covered pathfind is listed"), Full) || !TestNotNull(TEXT("A partial pathfind is listed"), Partial)
		|| !Full || !Partial)
	{
		return false;
	}

	TestEqual(TEXT("Every corridor polygon of the short pathfind is recorded"), Full->CoveredPolygons, Full->CorridorPolygons);
	TestTrue(TEXT("Full coverage has no summary"), Full->Summary.IsEmpty());
	TestEqual(TEXT("The long pathfind has four corridor polygons"), Partial->CorridorPolygons, 4);
	TestEqual(TEXT("Two of them are recorded"), Partial->CoveredPolygons, 2);
	TestEqual(TEXT("Without a drop none is reported dropped"), Partial->DroppedPolygons, 0);
	TestEqual(TEXT("Partial coverage has a summary"), Partial->Summary, FString(TEXT("2 of 4 corridor polygons recorded")));

	// The runtime dropped tile ref 2000 after the pathfinds between 19 s and 21 s waited past the limit.
	const TSharedRef<FNavigationPathTileDrop> Drop = MakeShared<FNavigationPathTileDrop>();
	Drop->NavDataId = NavmeshId;
	Drop->Coordinate = FIntPoint(5, 0);
	Drop->FirstRequestTime = 19.;
	Drop->LastRequestTime = 21.;
	Drop->MaxWaitSeconds = 30.;
	Drop->PolyRefMask = 0xF;
	Drop->TileRefs = {2000};
	FNavigationStateEvent DropEvent;
	DropEvent.NavDataId = NavmeshId;
	DropEvent.Time = 49.;
	DropEvent.Kind = ENavigationRecordKind::PathTileDropped;
	DropEvent.Tile = {5, 0, 0};
	DropEvent.SetPathTileDrop(Drop);
	Model.AppendNavigationEvent(DropEvent);
	BuildPathTileCoverage(Model, 100, Coverage);
	const FNavigationInsightsPathTileCoverage* Dropped = FindCoverage(Coverage, 11);
	const FNavigationInsightsPathTileCoverage* Later = FindCoverage(Coverage, 12);
	if (!TestNotNull(TEXT("The dropped pathfind is listed"), Dropped) || !TestNotNull(TEXT("The later pathfind is listed"), Later)
		|| !Dropped || !Later)
	{
		return false;
	}

	TestEqual(TEXT("A dropped pathfind still reports partial coverage"), Dropped->CoveredPolygons, 2);
	TestEqual(TEXT("Its polygons on the dropped tile are counted"), Dropped->DroppedPolygons, 2);
	TestEqual(TEXT("The wait limit is reported"), Dropped->MaxWaitSeconds, 30.);
	TestEqual(TEXT("The summary says the polygons were dropped"), Dropped->Summary,
		FString(TEXT("2 of 4 corridor polygons recorded; 2 were dropped after waiting more than 30 s for a tile build")));
	TestEqual(TEXT("A pathfind after the last request of the drop is not affected"), Later->DroppedPolygons, 0);
	TestEqual(TEXT("The later pathfind keeps the plain summary"), Later->Summary, FString(TEXT("2 of 4 corridor polygons recorded")));

	Model.Reset();
	TestTrue(TEXT("A reset forgets the drops"), Model.PathTileDrops.IsEmpty());

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathTileCoverageTextTest,
	"System.Navigation.Insights.Rewind.PythonApi.PathTileCoverageText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathTileCoverageTextTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind;
	TestTrue(TEXT("Full coverage shows no label"), GetPathTileCoverageText(41, 41, 0, 30.).IsEmpty());
	TestTrue(TEXT("An empty corridor shows no label"), GetPathTileCoverageText(0, 0, 0, 30.).IsEmpty());
	TestEqual(TEXT("Partial coverage counts the recorded polygons"), GetPathTileCoverageText(41, 14, 0, 30.).ToString(),
		FString(TEXT("14 of 41 corridor polygons recorded")));
	TestEqual(TEXT("Dropped tiles are named in plain words"), GetPathTileCoverageText(41, 14, 20, 30.).ToString(),
		FString(TEXT("14 of 41 corridor polygons recorded; 20 were dropped after waiting more than 30 s for a tile build")));
	TestEqual(TEXT("A fractional wait limit keeps one decimal"), GetPathTileCoverageText(4, 1, 3, 2.5).ToString(),
		FString(TEXT("1 of 4 corridor polygons recorded; 3 were dropped after waiting more than 2.5 s for a tile build")));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPythonApiStatsAndSelectionTest,
	"System.Navigation.Insights.Rewind.PythonApi.StatsAndSelection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPythonApiStatsAndSelectionTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Api;
	using namespace UE::Navigation::Rewind::PythonApiTests;
	FNavigationEventReadModel Model;
	FillModel(Model);

	FNavigationInsightsMemoryStats Memory;
	BuildMemoryStats(Model, 5., Memory);
	TestTrue(TEXT("Events are counted"), Memory.EventCount > 0);
	TestEqual(TEXT("One polygon payload is retained"), Memory.PolygonPayloadCount, static_cast<int64>(1));
	TestTrue(TEXT("Process memory is reported"), Memory.ProcessMemoryMB > 0.);

	FNavigationInsightsPerfStats Perf;
	BuildPerfStats(Perf);
	TestTrue(TEXT("Process memory is reported for perf"), Perf.ProcessMemoryMB > 0.);

	FNavigationInsightsRecordingStatus Status;
	BuildRecordingCounts(Model, Status);
	TestEqual(TEXT("Both navmeshes are counted"), Status.NavmeshCount, 2);
	TestEqual(TEXT("Every pathfind is counted"), Status.PathfindCount, 10);
	TestTrue(TEXT("Events are counted in the status"), Status.EventCount > 0);

	FNavigationInsightsSelection Selection;
	BuildSelection(Model, Selection);
	TestEqual(TEXT("Nothing is pinned at first"), Selection.ItemKind, ENavigationInsightsSelectionKind::None);
	TestEqual(TEXT("No pathfind is selected at first"), Selection.PathfindId, static_cast<int64>(0));

	FNavigationPathfindingViewModel& View = Model.GetPathfindingViewModel();
	TestTrue(TEXT("A pathfind can be selected"), View.SelectQuery(View.MakeKey(3), false));
	Model.SelectMesh(RewindDebugger::FObjectId(NavmeshId));
	BuildSelection(Model, Selection);
	TestEqual(TEXT("The selected pathfind is reported"), Selection.PathfindId, static_cast<int64>(3));
	TestEqual(TEXT("The selected navmesh is reported"), Selection.NavmeshId, static_cast<int64>(NavmeshId));

	Model.HoveredPolygon = FNavigationPolygonKey{NavmeshId, FNavigationTileKey{0, 0, 0}, 1};
	Model.bHoverPinned = true;
	BuildSelection(Model, Selection);
	TestEqual(TEXT("A pinned polygon is reported"), Selection.ItemKind, ENavigationInsightsSelectionKind::Polygon);
	TestEqual(TEXT("The pinned polygon index is reported"), Selection.PolygonIndex, 1);
	TestEqual(TEXT("The pinned polygon navmesh is reported"), Selection.ItemNavmeshId, static_cast<int64>(NavmeshId));

	Model.HoveredPolygon = FNavigationPolygonKey{NavmeshId, FNavigationTileKey{2, 0, 0}, INDEX_NONE};
	BuildSelection(Model, Selection);
	TestEqual(TEXT("A pinned tile has no polygon index"), Selection.ItemKind, ENavigationInsightsSelectionKind::Tile);
	TestEqual(TEXT("The pinned tile x is reported"), Selection.TileX, 2);

	Model.HoveredPolygon = FNavigationPolygonKey();
	Model.HoveredLink = FNavigationLinkKey{NavmeshId, FNavigationTileKey{0, 0, 0}, 0};
	BuildSelection(Model, Selection);
	TestEqual(TEXT("A pinned link is reported"), Selection.ItemKind, ENavigationInsightsSelectionKind::Link);
	TestEqual(TEXT("The pinned link index is reported"), Selection.LinkIndex, 0);

	Model.bHoverPinned = false;
	BuildSelection(Model, Selection);
	TestEqual(TEXT("A hover that is not pinned is not a selection"), Selection.ItemKind, ENavigationInsightsSelectionKind::None);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPythonApiLibraryErrorsTest,
	"System.Navigation.Insights.Rewind.PythonApi.LibraryErrors",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPythonApiLibraryErrorsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::PythonApiTests;

	// The automation run opens no analysis session, so every reader must raise the reason and return an empty result.
	TArray<FNavigationInsightsNavmesh> Navmeshes;
	const FString NavmeshesError = CaptureScriptError([&Navmeshes]()
	{
		Navmeshes = UNavigationInsightsLibrary::GetNavmeshes(-1.);
	});
	if (NavmeshesError.IsEmpty())
	{
		AddInfo(TEXT("An analysis session is open in this run; the no-session checks are skipped."));
		return !HasAnyErrors();
	}

	TestEqual(TEXT("A failed call raises the reason"), NavmeshesError, FString(NoSessionError));
	TestEqual(TEXT("A failed call returns an empty list"), Navmeshes.Num(), 0);

	FNavigationInsightsPathfindList Pathfinds;
	TestEqual(TEXT("GetPathfinds raises without a session"), CaptureScriptError([&Pathfinds]()
	{
		Pathfinds = UNavigationInsightsLibrary::GetPathfinds(0, 0, -1., -1., ENavigationInsightsPathfindFilter::All, 0);
	}), FString(NoSessionError));
	TestEqual(TEXT("A failed GetPathfinds returns no pathfinds"), Pathfinds.Pathfinds.Num(), 0);

	FNavigationInsightsPathfindDetails Details;
	TestEqual(TEXT("GetPathfindDetails raises without a session"), CaptureScriptError([&Details]()
	{
		Details = UNavigationInsightsLibrary::GetPathfindDetails(1);
	}), FString(NoSessionError));
	TestEqual(TEXT("A failed GetPathfindDetails returns no points"), Details.Points.Num(), 0);

	TestEqual(TEXT("GetSelection raises without a session"), CaptureScriptError([]()
	{
		UNavigationInsightsLibrary::GetSelection();
	}), FString(NoSessionError));
	TestEqual(TEXT("SelectPathfind raises without a session"), CaptureScriptError([]()
	{
		UNavigationInsightsLibrary::SelectPathfind(1);
	}), FString(NoSessionError));
	TestEqual(TEXT("SelectPolygon raises without a session"), CaptureScriptError([]()
	{
		UNavigationInsightsLibrary::SelectPolygon(-1., 0, 0, 0, 0, 0);
	}), FString(NoSessionError));
	TestEqual(TEXT("ClearSelection raises without a session"), CaptureScriptError([]()
	{
		UNavigationInsightsLibrary::ClearSelection(false);
	}), FString(NoSessionError));

	FString OutsideScriptError;
	{
		FScopedScriptExceptionCapture Capture;
		Navmeshes = UNavigationInsightsLibrary::GetNavmeshes(-1.);
		OutsideScriptError = Capture.GetCapturedMessage();
	}
	TestTrue(TEXT("A direct C++ call outside a script context raises nothing"), OutsideScriptError.IsEmpty());
	TestEqual(TEXT("A direct C++ call outside a script context returns the empty value"), Navmeshes.Num(), 0);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPythonApiToolsetTest,
	"System.Navigation.Insights.Rewind.PythonApi.Toolset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPythonApiToolsetTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::PythonApiTests;

	const UNavigationInsightsLibrary* const Library = GetDefault<UNavigationInsightsLibrary>();
	const TStrongObjectPtr<UNavigationInsightsTestPermissionProvider> Permissions(NewObject<UNavigationInsightsTestPermissionProvider>());
	TestFalse(TEXT("The toolset is listed outside restricted mode"), IToolsetProvider::Execute_IsToolsetHidden(Library, Permissions.Get()));
	Permissions->bRestricted = true;
	TestTrue(TEXT("The toolset is hidden in restricted mode"), IToolsetProvider::Execute_IsToolsetHidden(Library, Permissions.Get()));

	if (!UToolsetRegistry::IsAvailable())
	{
		AddInfo(TEXT("The toolset registry is not loaded in this run; the registry checks are skipped."));
		return !HasAnyErrors();
	}

	if (!TestTrue(TEXT("The module registers the toolset"), UToolsetRegistry::IsToolsetRegistered(ToolsetName)))
	{
		return false;
	}

	// The schema names each tool "<toolset>.<function>".
	const FString Schema = UToolsetRegistry::GetToolsetJsonSchema(UNavigationInsightsLibrary::StaticClass());
	for (const TCHAR* const ToolName : ToolNames)
	{
		TestTrue(FString::Printf(TEXT("The toolset lists %s"), ToolName), Schema.Contains(FString::Printf(TEXT("\"%s.%s\""), ToolsetName, ToolName)));
	}
	TestFalse(TEXT("The toolset does not list GetLastError"), Schema.Contains(FString::Printf(TEXT("\"%s.GetLastError\""), ToolsetName)));

	const TStrongObjectPtr<UAsyncFunctionResultString> Status(UToolsetRegistry::ExecuteTool(ToolsetName, TEXT("GetRecordingStatus"), TEXT("{}")));
	if (TestNotNull(TEXT("GetRecordingStatus returns a result"), Status.Get()))
	{
		TestTrue(TEXT("GetRecordingStatus completes"), Status->bIsComplete);
		TestEqual(TEXT("GetRecordingStatus has no error"), Status->Error, FString());
		TestTrue(TEXT("GetRecordingStatus returns the status struct"), Status->Value.Contains(TEXT("HasSession")));
	}

	const TStrongObjectPtr<UAsyncFunctionResultString> Navmeshes(UToolsetRegistry::ExecuteTool(ToolsetName, TEXT("GetNavmeshes"), TEXT("{\"Time\":-1}")));
	if (TestNotNull(TEXT("GetNavmeshes returns a result"), Navmeshes.Get()))
	{
		TestTrue(TEXT("GetNavmeshes completes"), Navmeshes->bIsComplete);
		if (Navmeshes->Error.IsEmpty())
		{
			AddInfo(TEXT("An analysis session is open in this run; the tool error check is skipped."));
		}
		else
		{
			TestTrue(TEXT("A failed tool call returns the library error text"), Navmeshes->Error.Contains(NoSessionError));
		}
	}

	return !HasAnyErrors();
}

#endif // WITH_DEV_AUTOMATION_TESTS
