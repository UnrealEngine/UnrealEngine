// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationPathfindingAnalysis.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Navigation/NavigationTypes.h"
#include "Detour/DetourNavMeshQuery.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Internationalization/Internationalization.h"
#include "NavigationEventReadModel.h"
#include "NavigationHistoricalGeometry.h"
#include "NavigationPathfindingPresentation.h"
#include "NavigationPathfindingViewModel.h"
#include "NavigationRewindRenderingComponent.h"
#include "NavigationRewindSettings.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Navigation::Rewind::AnalysisTests
{
	static FPathfindingRecord MakeQuery(uint64 Id, uint64 OwnerId = 7, double Time = 1.)
	{
		FPathfindingRecord Query;
		Query.Id = Id;
		Query.OwnerId = OwnerId;
		Query.NavDataId = 8;
		Query.WorldId = 77;
		Query.FilterId = 9;
		Query.RecordingTime = Time;
		Query.Result = static_cast<uint8>(ENavigationQueryResult::Success);
		Query.Start = FVector::ZeroVector;
		Query.End = FVector(100., 0., 0.);
		Query.Points = {{Query.Start, 100, 0, 0}, {Query.End, 101, 0, 0}};
		Query.Diagnostics.Stage = ENavigationPathfindingStage::Complete;
		Query.Diagnostics.Extent = FVector(20., 30., 40.);
		return Query;
	}

	static void Append(FNavigationEventReadModel& Model, FPathfindingRecord Query)
	{
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Pathfind;
		Event.Time = Query.RecordingTime;
		Event.SetPathfinding(MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(MoveTemp(Query)));
		Model.AppendNavigationEvent(Event);
	}

	static const FNavigationPathfindingIssue* FindIssue(const TArray<FNavigationPathfindingIssue>& Issues,
		ENavigationPathfindingIssueRule Rule, uint64 QueryId)
	{
		return Issues.FindByPredicate([Rule, QueryId](const FNavigationPathfindingIssue& Issue)
		{
			return Issue.Rule == Rule && Issue.QueryIds.Contains(QueryId);
		});
	}

	static int32 CountRule(const TArray<FNavigationPathfindingIssue>& Issues, ENavigationPathfindingIssueRule Rule)
	{
		int32 Count = 0;
		for (const FNavigationPathfindingIssue& Issue : Issues)
		{
			Count += Issue.Rule == Rule;
		}
		return Count;
	}
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNavigationPathfindingAnalysisTest,
	"System.Navigation.Insights.Pathfinding.Analysis",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

void FNavigationPathfindingAnalysisTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	const TCHAR* Cases[] = {TEXT("OutcomeIssues"), TEXT("RepeatedFailures"),
		TEXT("CountsRetention"), TEXT("OwnerTime"), TEXT("Segments"),
		TEXT("ItemExplanation"), TEXT("DrawData"), TEXT("Dump")};
	for (const TCHAR* Case : Cases)
	{
		OutBeautifiedNames.Add(Case);
		OutTestCommands.Add(Case);
	}
}

bool FNavigationPathfindingAnalysisTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	using namespace UE::Navigation::Rewind::AnalysisTests;
	using UE::Navigation::Rewind::ReadHistoricalItemMetadata;
	using FRule = ENavigationPathfindingIssueRule;
	FNavigationEventReadModel Model;
	if (Parameters == TEXT("OutcomeIssues"))
	{
		FPathfindingRecord Query = MakeQuery(1);
		Query.bStartNotNavigable = true;
		Query.Diagnostics.Stage = ENavigationPathfindingStage::StartProjection;
		Append(Model, Query);
		Query = MakeQuery(2);
		Query.bEndNotNavigable = true;
		Query.Diagnostics.Stage = ENavigationPathfindingStage::EndProjection;
		Append(Model, Query);
		Query = MakeQuery(3);
		Query.Diagnostics.Stage = ENavigationPathfindingStage::NoNavigationData;
		Append(Model, Query);
		Query = MakeQuery(4);
		Query.bPartial = true;
		Query.Diagnostics.bOutOfNodes = true;
		Query.Diagnostics.Status = DT_FAILURE | DT_OUT_OF_NODES;
		Query.Diagnostics.NodePoolCount = 8;
		Append(Model, Query);
		UE::Navigation::FPathfindingFilterSnapshot Filter;
		Filter.MaxSearchNodes = 8;
		Model.PathfindingFilters.Add(9, MakeShared<UE::Navigation::FPathfindingFilterSnapshot, ESPMode::ThreadSafe>(Filter));
		Query = MakeQuery(5);
		Query.bPartial = true;
		Append(Model, Query);
		Query = MakeQuery(8);
		Query.bPartial = false;
		Query.Diagnostics.bOutOfNodes = true;
		Query.Diagnostics.Status = DT_FAILURE | DT_OUT_OF_NODES;
		Query.Diagnostics.NodePoolCount = 8;
		Append(Model, Query);
		TArray<FNavigationPathfindingIssue> Issues;
		Model.GetPathfindingIssues(Issues);
		TestNotNull(TEXT("Failed non-partial searches report their recorded node exhaustion"), FindIssue(Issues, FRule::OutOfNodes, 8));
		TestNotNull(TEXT("Start projection failure has an endpoint Issue"), FindIssue(Issues, FRule::EndpointNotNavigable, 1));
		TestNotNull(TEXT("Destination projection failure has an endpoint Issue"), FindIssue(Issues, FRule::EndpointNotNavigable, 2));
		const FNavigationPathfindingIssue* const NoData = FindIssue(Issues, FRule::NoNavigationData, 3);
		if (TestNotNull(TEXT("No navigation data has a distinct Issue"), NoData))
		{
			TestEqual(TEXT("No data severity is an error"), NoData->Severity, ENavigationPathfindingIssueSeverity::Error);
		}
		const FNavigationPathfindingIssue* const Nodes = FindIssue(Issues, FRule::OutOfNodes, 4);
		if (TestNotNull(TEXT("Out-of-nodes is distinguished from other partial results"), Nodes))
		{
			TestTrue(TEXT("The actual recorded node budget is in the reason"), Nodes->Reason.Contains(TEXT("node budget=8")));
		}
		TestEqual(TEXT("An isolated partial result adds no extra issue"), Issues.Num(), 5);
		return !HasAnyErrors();
	}

	if (Parameters == TEXT("RepeatedFailures"))
	{
		for (int32 Index = 0; Index < 3; ++Index)
		{
			FPathfindingRecord Query = MakeQuery(Index + 1, 7, 1. + Index * 0.5);
			Query.Result = static_cast<uint8>(ENavigationQueryResult::Fail);
			Query.End.X += Index * 5.;
			Append(Model, Query);
			Query = MakeQuery(Index + 10, 8, 1. + Index * 0.5);
			Query.Result = static_cast<uint8>(ENavigationQueryResult::Fail);
			Query.End.X += Index * 100.;
			Append(Model, Query);
			Query = MakeQuery(Index + 20, 9, 1. + Index * 3.);
			Query.Result = static_cast<uint8>(ENavigationQueryResult::Fail);
			Append(Model, Query);
			Query = MakeQuery(Index + 30, 0, 1. + Index * 0.5);
			Query.Result = static_cast<uint8>(ENavigationQueryResult::Fail);
			Append(Model, Query);
		}
		TArray<FNavigationPathfindingIssue> Issues;
		Model.GetPathfindingIssues(Issues);
		TestEqual(TEXT("Only one owner repeats nearby failures in the window"), CountRule(Issues, FRule::RepeatedFailure), 1);
		const FNavigationPathfindingIssue* const Repeated = FindIssue(Issues, FRule::RepeatedFailure, 3);
		if (TestNotNull(TEXT("The Issue links the triggering failing pathfind"), Repeated))
		{
			TestEqual(TEXT("The Issue retains all three linked pathfinds"), Repeated->QueryIds.Num(), 3);
			TestEqual(TEXT("The Issue identifies the actual owner"), Repeated->OwnerId, uint64(7));
		}
		return !HasAnyErrors();
	}

	if (Parameters == TEXT("CountsRetention"))
	{
		Append(Model, MakeQuery(1));
		FPathfindingRecord Query = MakeQuery(2, 7, 2.);
		Query.Result = static_cast<uint8>(ENavigationQueryResult::Fail);
		Query.bPartial = true;
		Append(Model, Query);
		Model.SelectPathfindingQuery(1);
		Append(Model, MakeQuery(3, 0, 121.));
		TestEqual(TEXT("All pathfinds contribute to the recording total"), Model.PathfindingTotals.Queries, uint64(3));
		TestEqual(TEXT("A failing partial result contributes to failed"), Model.PathfindingTotals.Failed, uint64(1));
		TestEqual(TEXT("A failing partial result independently contributes to partial"), Model.PathfindingTotals.Partial, uint64(1));
		TestEqual(TEXT("Unowned pathfinds have their own count"), Model.PathfindingCountsByOwner.FindRef(0).Queries, uint64(1));
		TestEqual(TEXT("Every pathfind payload stays reachable"), Model.PathfindingQueries.Num(), 3);
		TestEqual(TEXT("The owner count covers every pathfind"), Model.PathfindingCountsByOwner.FindRef(7).Queries, uint64(2));
		TestEqual(TEXT("The selection stays on the oldest pathfind"), Model.SelectedPathfindingQueryId, uint64(1));
		Append(Model, MakeQuery(4, 8, 3.));
		TestEqual(TEXT("A late pathfind contributes to totals"), Model.PathfindingTotals.Queries, uint64(4));
		TestEqual(TEXT("The late owner is counted"), Model.PathfindingCountsByOwner.FindRef(8).Queries, uint64(1));
		TestEqual(TEXT("The late pathfind payload stays reachable"), Model.PathfindingQueries.Num(), 4);
		Model.Reset();
		TestEqual(TEXT("A new session resets recording totals"), Model.PathfindingTotals.Queries, uint64(0));
		TestTrue(TEXT("A new session resets owner counts"), Model.PathfindingCountsByOwner.IsEmpty());
		return !HasAnyErrors();
	}

	if (Parameters == TEXT("OwnerTime"))
	{
		FPathfindingRecord Query = MakeQuery(20, 7, 2.);
		Query.PathId = 12;
		Query.Revision = 2;
		Append(Model, Query);
		Query = MakeQuery(10, 7, 1.);
		Query.PathId = 12;
		Query.Revision = 1;
		Append(Model, Query);
		Query = MakeQuery(30, 7, 3.);
		Query.PathId = 12;
		Query.Revision = 3;
		Append(Model, Query);
		Append(Model, MakeQuery(21, 7, 2.));
		Append(Model, MakeQuery(22, 0, 2.));
		TArray<TSharedPtr<const FPathfindingRecord, ESPMode::ThreadSafe>> Queries;
		Model.GetPathfindingQueriesAtOrBefore({7}, 2., Queries);
		TestEqual(TEXT("Owner/time lookup includes the boundary and excludes other owners and the future"), Queries.Num(), 3);
		if (Queries.Num() == 3)
		{
			TestEqual(TEXT("Out-of-order arrival is sorted by recording time"), Queries[0]->Id, uint64(10));
			TestEqual(TEXT("Equal-time pathfinds have a deterministic ID order"), Queries[2]->Id, uint64(21));
		}
		const FPathfindingRecord* const Current = Model.FindCurrentPathfindingQuery(7, 2.);
		if (TestNotNull(TEXT("An owner has a current pathfind at the boundary"), Current))
		{
			TestEqual(TEXT("The latest pathfind wins a timestamp tie by ID"), Current->Id, uint64(21));
		}
		TestNull(TEXT("No pathfind is current before the owner's first pathfind"), Model.FindCurrentPathfindingQuery(7, 0.));
		Model.GetPathfindingQueriesAtOrBefore({0}, 2., Queries);
		TestEqual(TEXT("Owner zero explicitly selects unowned pathfinds"), Queries.Num(), 1);
		Model.GetPathfindingRepathChain(20, Queries);
		TestEqual(TEXT("A repath chain excludes later revisions and unrelated paths"), Queries.Num(), 2);
		TestTrue(TEXT("A retained pathfind can be selected"), Model.SelectPathfindingQuery(20));
		TestFalse(TEXT("Unknown IDs cannot replace the selection"), Model.SelectPathfindingQuery(999));
		TestNull(TEXT("A selected pathfind is hidden in another recorded world"), Model.GetSelectedPathfindingQuery(78));
		TestNotNull(TEXT("A selected pathfind stays available at any cursor time in its recorded world"), Model.GetSelectedPathfindingQuery(77));
		Query = MakeQuery(40, 7, 2.);
		Query.WorldId = 0;
		Append(Model, Query);
		Model.SelectPathfindingQuery(40);
		TestNull(TEXT("Missing world metadata cannot draw in a recorded world"), Model.GetSelectedPathfindingQuery(77));
		FPathfindingIdentity NavData;
		NavData.Id = 8;
		NavData.WorldId = 77;
		Model.PathfindingIdentities.Add(8, NavData);
		TestNotNull(TEXT("Late identity metadata repairs selected-pathfind world matching"), Model.GetSelectedPathfindingQuery(77));
		Model.SelectPathfindingQuery(0);
		TestNull(TEXT("Clearing selection removes the pathfind"), Model.GetSelectedPathfindingQuery(77));
		Query = MakeQuery(41, 7, 1.5);
		Query.WorldId = 0;
		Query.PathId = 12;
		Query.Revision = 1;
		Query.NavDataId = 9;
		Append(Model, Query);
		NavData.Id = 9;
		NavData.WorldId = 78;
		Model.PathfindingIdentities.Add(9, NavData);
		Query.Id = 42;
		Query.NavDataId = 8;
		Append(Model, Query);
		Model.GetPathfindingRepathChain(20, Queries);
		TestEqual(TEXT("Late world metadata separates reused path identities"), Queries.Num(), 3);
		TestTrue(TEXT("The chain retains the query whose world resolves through navigation data"),
			Queries.ContainsByPredicate([](const TSharedPtr<const FPathfindingRecord, ESPMode::ThreadSafe>& Item)
			{
				return Item->Id == 42;
			}));
		return !HasAnyErrors();
	}

	if (Parameters == TEXT("Segments"))
	{
		FPathfindingRecord Query = MakeQuery(1);
		Query.Points = {{FVector(0., 0., 0.), 100, 0, 0}, {FVector(30., 40., 0.), 102, 555, 0},
			{FVector(30., 40., 120.), 104, 0, 0}};
		Query.Diagnostics.Corridor = {100, 101, 102, 103, 104};
		Query.Diagnostics.CorridorCosts = {1., 2., 3., 4., 5.};
		Append(Model, Query);
		TArray<FNavigationPathfindingSegment> Segments;
		Model.BuildPathfindingSegments(1, Segments);
		if (TestEqual(TEXT("Each pair of returned points has segment hit data"), Segments.Num(), 2))
		{
			TestEqual(TEXT("A segment retains its actual endpoints"), Segments[0].End, Query.Points[1].Location);
			TestEqual(TEXT("Segment length is in world units"), Segments[0].Length, 50.);
			TestEqual(TEXT("A vertical link leg has its actual length"), Segments[1].Length, 120.);
			TestTrue(TEXT("Crossed corridor refs preserve traversal order"), Segments[0].CrossedPolygons == TArray<uint64>({100, 101, 102}));
			TestEqual(TEXT("The first leg includes the first polygon's recorded cost"), Segments[0].LegCost.Get(-1.), 6.);
			TestEqual(TEXT("The next leg does not count the shared polygon cost twice"), Segments[1].LegCost.Get(-1.), 9.);
			TestTrue(TEXT("Nav-link identity is retained in hit data"), Segments[1].bIsNavLink && Segments[1].LinkId == 555);
		}
		Query = MakeQuery(2);
		Append(Model, Query);
		Model.BuildPathfindingSegments(2, Segments);
		if (TestEqual(TEXT("A points-only pathfind produces one segment"), Segments.Num(), 1))
		{
			TestTrue(TEXT("Points-only recording leaves corridor membership unknown"), Segments[0].CrossedPolygons.IsEmpty());
			TestFalse(TEXT("Points-only recording does not invent a leg cost"), Segments[0].LegCost.IsSet());
		}
		Model.BuildPathfindingSegments(999, Segments);
		TestTrue(TEXT("An unknown pathfind has no segment hit data"), Segments.IsEmpty());
		Query = MakeQuery(3);
		Query.Points.Last().Polygon = 0;
		Query.Diagnostics.Corridor = {100, 101};
		Query.Diagnostics.CorridorCosts = {1., 2.};
		Append(Model, Query);
		Model.BuildPathfindingSegments(3, Segments);
		if (TestEqual(TEXT("An endpoint with no polygon ref still has a segment"), Segments.Num(), 1))
		{
			TestEqual(TEXT("The final corridor ref bounds an endpoint with no ref"), Segments[0].CrossedPolygons.Num(), 2);
			TestEqual(TEXT("A two-point path retains its full recorded search cost"), Segments[0].LegCost.Get(-1.), 3.);
		}
		Query = MakeQuery(4);
		Query.Points = {{FVector::ZeroVector, 100, 0, 0}, {FVector(1., 0., 0.), 100, 0, 0},
			{FVector(2., 0., 0.), 100, 0, 0}, {FVector(3., 0., 0.), 101, 0, 0}};
		Query.Diagnostics.Corridor = {100, 101};
		Query.Diagnostics.CorridorCosts = {1., 2.};
		Append(Model, Query);
		Model.BuildPathfindingSegments(4, Segments);
		if (TestEqual(TEXT("Repeated polygon references retain each returned leg"), Segments.Num(), 3))
		{
			TestEqual(TEXT("The first same-polygon leg attributes its corridor cost"), Segments[0].LegCost.Get(-1.), 1.);
			TestEqual(TEXT("A later same-polygon leg does not repeat consumed corridor cost"), Segments[1].LegCost.Get(-1.), 0.);
			TestEqual(TEXT("The next polygon retains its own cost"), Segments[2].LegCost.Get(-1.), 2.);
		}
		Query = MakeQuery(5);
		Query.Points = {{FVector::ZeroVector, 100, 0, 0}, {FVector(1., 0., 0.), 101, 0, 0},
			{FVector(2., 0., 0.), 101, 0, 0}};
		Query.Diagnostics.Corridor = {100, 101};
		Query.Diagnostics.CorridorCosts = {0., 10.};
		Append(Model, Query);
		Model.BuildPathfindingSegments(5, Segments);
		if (TestEqual(TEXT("An area crossing and endpoint retain both segments"), Segments.Num(), 2))
		{
			TestEqual(TEXT("The crossing consumes the entered polygon cost"), Segments[0].LegCost.Get(-1.), 10.);
			TestEqual(TEXT("The endpoint does not charge that polygon again"), Segments[1].LegCost.Get(-1.), 0.);
		}
		return !HasAnyErrors();
	}

	if (Parameters == TEXT("ItemExplanation"))
	{
		FPathfindingRecord Query = MakeQuery(1, 7, 2.);
		Query.Diagnostics.Corridor = {100, 101};
		Query.Diagnostics.CorridorAreas = {2, 3};
		Query.Diagnostics.CorridorFlags = {1, 1};
		Query.Points[0].Link = 555;
		Append(Model, Query);
		UE::Navigation::FPathfindingFilterSnapshot Filter;
		Filter.bHasRecastFilter = true;
		Filter.IncludeFlags = 1;
		Filter.ExcludeFlags = 4;
		for (float& Cost : Filter.AreaCosts)
		{
			Cost = 2.f;
		}
		Filter.AreaCosts[5] = FLT_MAX;
		Model.PathfindingFilters.Add(9, MakeShared<UE::Navigation::FPathfindingFilterSnapshot, ESPMode::ThreadSafe>(Filter));
		FPathfindingIdentity NavData;
		NavData.Id = 8;
		NavData.ObjectId = 88;
		Model.PathfindingIdentities.Add(8, NavData);
		TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>();
		Polygons->PolyRefBase = 100;
		Polygons->Areas = {2, 6, 4, 5, 6};
		Polygons->Flags = {1, 4, 4, 1, 1};
		FNavigationRecordedLink& Link = Polygons->Links.AddDefaulted_GetRef();
		Link.Id = Query.Points[0].Link;
		Link.Start = Query.Start;
		Link.End = Query.End;
		Link.Area = 6;
		FNavigationStateEvent Geometry;
		Geometry.Kind = ENavigationRecordKind::Tiles;
		Geometry.bPolygonChannel = true;
		Geometry.NavDataId = 88;
		Geometry.Time = 1.;
		Geometry.SetPolygons(Polygons);
		Model.StateModel.Append(Geometry);
		FNavigationStateEvent Window;
		Window.Kind = ENavigationRecordKind::ViewerWindow;
		Window.NavDataId = 88;
		Window.Time = 1.;
		Window.GetOrAddRarePayload().ViewerId = 1;
		Model.StateModel.Append(Window);
		FNavigationPathfindingItemExplanation Explanation = Model.ExplainPathfindingItem(1, 101);
		TestTrue(TEXT("A corridor polygon has a recorded index"), Explanation.bInCorridor && Explanation.CorridorIndex == 1);
		TestEqual(TEXT("Area cost comes from the pathfind filter snapshot"), Explanation.AreaCost.Get(-1.f), 2.f);
		TestEqual(TEXT("The corridor keeps the area captured after the in-place edit"), Explanation.Area.Get(255), uint8(3));
		TestTrue(TEXT("A pre-solve flag edit wins over an older snapshot with the same ref"),
			Explanation.ExcludedByFilter.IsSet() && !Explanation.ExcludedByFilter.GetValue());
		const FHistoricalItemMetadata PolygonMetadata = ReadHistoricalItemMetadata(&Query, *Polygons, 1);
		TestTrue(TEXT("Historical polygon details and connection rows use captured corridor area and flags"),
			PolygonMetadata.bInCorridor && PolygonMetadata.Area.Get(255) == 3 && PolygonMetadata.Flags.Get(0) == 1);
		const FHistoricalItemMetadata LinkMetadata = ReadHistoricalItemMetadata(&Query, *Polygons, INDEX_NONE, 0, 0);
		TestTrue(TEXT("Historical link details use the area and flags of the selected traversal's corridor polygon"),
			LinkMetadata.bInCorridor && LinkMetadata.Area.Get(255) == 2 && LinkMetadata.Flags.Get(0) == 1);
		const FHistoricalItemMetadata NeighborMetadata = ReadHistoricalItemMetadata(&Query, *Polygons, 2);
		TestTrue(TEXT("A non-corridor connection uses the snapshot area"),
			!NeighborMetadata.bInCorridor && NeighborMetadata.Area.Get(255) == 4);

		FPathfindingRecord LaterQuery = MakeQuery(2, 7, 3.);
		LaterQuery.Diagnostics.Corridor = {101};
		LaterQuery.Diagnostics.CorridorAreas = {4};
		LaterQuery.Diagnostics.CorridorFlags = {4};
		Append(Model, LaterQuery);
		const TSharedRef<FNavigationTilePolygons> LaterPolygons = MakeShared<FNavigationTilePolygons>(*Polygons);
		LaterPolygons->Areas[1] = 6;
		LaterPolygons->Flags[1] = 1;
		FNavigationStateEvent CollectedGeometry = Geometry;
		CollectedGeometry.Time = LaterQuery.RecordingTime;
		CollectedGeometry.SetPolygons(LaterPolygons);
		Model.StateModel.Append(CollectedGeometry);
		const FNavigationPathfindingItemExplanation LaterExplanation = Model.ExplainPathfindingItem(2, 101);
		TestEqual(TEXT("A same-ref edit after the solve cannot replace the captured area"), LaterExplanation.Area.Get(255), uint8(4));
		TestTrue(TEXT("The exclusion reason uses the solve-time flags after a same-ref snapshot change"),
			LaterExplanation.ExcludedByFilter.Get(false));
		TestTrue(TEXT("The polygon after the recorded link is marked as entered through it"), Explanation.EnteredThroughLink.Get(false));
		Explanation = Model.ExplainPathfindingItem(1, 102);
		TestTrue(TEXT("A historical noncorridor polygon can be excluded by flags"), Explanation.ExcludedByFilter.Get(false) && !Explanation.bInCorridor);
		Explanation = Model.ExplainPathfindingItem(1, 103);
		TestTrue(TEXT("An unwalkable area cost explains exclusion"), Explanation.ExcludedByFilter.Get(false));
		Explanation = Model.ExplainPathfindingItem(1, 104);
		TestTrue(TEXT("A historical admitted polygon outside the corridor stays distinguishable"), Explanation.ExcludedByFilter.IsSet() && !Explanation.ExcludedByFilter.GetValue());
		Explanation = Model.ExplainPathfindingItem(1, 555, ENavigationPathfindingItemKind::Link);
		TestTrue(TEXT("A recorded link has membership and area information"), Explanation.bInCorridor && Explanation.Area.Get(255) == 2);
		FPathfindingRecord LegacyQuery = Query;
		LegacyQuery.Id = 3;
		LegacyQuery.Diagnostics.CorridorFlags = {0, 0};
		LegacyQuery.Diagnostics.bHasCorridorFlags = false;
		Append(Model, LegacyQuery);
		TestFalse(TEXT("Historical polygon details do not present placeholder flags as captured flags"),
			ReadHistoricalItemMetadata(&LegacyQuery, *Polygons, 1).Flags.IsSet());
		TestFalse(TEXT("Missing legacy flags do not trigger filter exclusion"),
			Model.ExplainPathfindingItem(3, 101).ExcludedByFilter.Get(true));
		FPathfindingRecord MissingAreaQuery = Query;
		MissingAreaQuery.Id = 4;
		MissingAreaQuery.Diagnostics.CorridorAreas.Reset();
		Append(Model, MissingAreaQuery);
		TestFalse(TEXT("The link explanation cannot substitute a snapshot area for missing corridor metadata"),
			Model.ExplainPathfindingItem(4, 555, ENavigationPathfindingItemKind::Link).Area.IsSet());
		TestFalse(TEXT("The historical link card cannot substitute a snapshot area for missing corridor metadata"),
			ReadHistoricalItemMetadata(&MissingAreaQuery, *Polygons, INDEX_NONE, 0).Area.IsSet());
		Explanation = Model.ExplainPathfindingItem(1, 999);
		TestFalse(TEXT("Missing geometry leaves exclusion unknown"), Explanation.ExcludedByFilter.IsSet());
		Filter.bIsVirtualFilter = true;
		Model.PathfindingFilters.Add(9, MakeShared<UE::Navigation::FPathfindingFilterSnapshot, ESPMode::ThreadSafe>(Filter));
		Explanation = Model.ExplainPathfindingItem(1, 102);
		TestFalse(TEXT("Custom filter predicates are not inferred from flags"), Explanation.ExcludedByFilter.IsSet());
		Filter.bIsVirtualFilter = false;
		Model.PathfindingFilters.Add(9, MakeShared<UE::Navigation::FPathfindingFilterSnapshot, ESPMode::ThreadSafe>(Filter));
		Geometry.SetPolygons(nullptr);
		Geometry.Kind = ENavigationRecordKind::Tiles;
		Geometry.TileState = ENavigationTileState::Rebuilt;
		Geometry.bPolygonChannel = false;
		Geometry.Time = 1.5;
		Model.StateModel.Append(Geometry);
		Explanation = Model.ExplainPathfindingItem(1, 102);
		TestTrue(TEXT("A snapshot captured after the rebuild explains the pathfind's exclusion"), Explanation.ExcludedByFilter.Get(false));
		Geometry.Time = 2.5;
		Model.StateModel.Append(Geometry);
		Explanation = Model.ExplainPathfindingItem(1, 102);
		TestFalse(TEXT("A rebuild between the pathfind and the later snapshot leaves exclusion unknown"), Explanation.ExcludedByFilter.IsSet());
		TestFalse(TEXT("An unknown pathfind is explicit"), Model.ExplainPathfindingItem(999, 100).bQueryFound);
		return !HasAnyErrors();
	}

	if (Parameters == TEXT("DrawData"))
	{
		FPathfindingRecord Query = MakeQuery(1);
		Query.bPartial = true;
		Query.Points.Last().Location = FVector(50., 0., 0.);
		UNavigationRewindRenderingComponent* const Component = NewObject<UNavigationRewindRenderingComponent>();
		UNavigationRewindSettings* const Settings = NewObject<UNavigationRewindSettings>();
		Settings->DrawZOffset = 0.;
		Settings->OverlayOpacity = 1.;
		FNavigationCursorState State;
		State.Time = 1.;
		const auto Draw = [Component, Settings, &State](const FPathfindingRecord* Selected)
		{
			Component->SetState(State, 0, {}, *Settings, FString(), {}, {}, false, {}, {}, Selected);
		};
		Draw(&Query);
		const FNavMeshSceneProxyData& Data = Component->GetProxyData();
		const TArray<FDebugRenderSceneProxy::FDebugLine>& PathLines = Component->GetPathfindingLines();
		TestFalse(TEXT("A selected pathfind draws without recorded navmesh geometry"), PathLines.IsEmpty());
		TestEqual(TEXT("Start, destination and partial endpoint have distinct labels"), Component->GetLabels().Num(), 3);
		TestTrue(TEXT("The projection extent boxes contribute their full bounds"), Data.Bounds.IsInsideOrOn(FVector(-20., -30., -40.))
			&& Data.Bounds.IsInsideOrOn(FVector(120., 30., 40.)));
		TestTrue(TEXT("The partial endpoint has its own marker color"), Component->GetPathfindingMarkers().ContainsByPredicate(
			[](const FNavigationPathfindingDrawPoint& Point)
			{
				return Point.Color == FColor(242, 200, 121);
			}));
		TestTrue(TEXT("Returned segments use palette A blue"), PathLines.ContainsByPredicate(
			[](const FDebugRenderSceneProxy::FDebugLine& Line)
			{
				return Line.Start == FVector::ZeroVector && Line.End == FVector(50., 0., 0.) && Line.Color == FColor(134, 185, 239);
			}));
		Settings->OverlayOpacity = 0.;
		Draw(&Query);
		TestTrue(TEXT("Zero opacity removes selected path lines and labels"), PathLines.IsEmpty() && Component->GetLabels().IsEmpty());
		Settings->OverlayOpacity = 1.;
		State.Time = 0.5;
		Draw(&Query);
		TestFalse(TEXT("The renderer keeps drawing a selected pathfind before its record"), PathLines.IsEmpty());
		State.Time = 1.;
		Draw(nullptr);
		TestTrue(TEXT("Clearing selection removes all path draw data"), PathLines.IsEmpty() && Component->GetLabels().IsEmpty());
		Query.bPartial = false;
		Draw(&Query);
		TestTrue(TEXT("A complete success uses blue"), PathLines.ContainsByPredicate(
			[](const FDebugRenderSceneProxy::FDebugLine& Line)
			{
				return Line.Color == FColor(134, 185, 239);
			}));
		Query.Result = static_cast<uint8>(ENavigationQueryResult::Fail);
		Draw(&Query);
		TestTrue(TEXT("A failed pathfind uses pink endpoints"), Component->GetPathfindingMarkers().ContainsByPredicate(
			[](const FNavigationPathfindingDrawPoint& Point)
			{
				return Point.Color == FColor(239, 158, 172);
			}));
		return !HasAnyErrors();
	}

	if (Parameters == TEXT("Dump"))
	{
		FPathfindingRecord Query = MakeQuery(1);
		Query.bStartNotNavigable = true;
		Append(Model, Query);
		Model.SelectPathfindingQuery(1);
		TArray<FString> Lines;
		Model.CollectPathfindingDump(1., Lines);
		const FString Dump = FString::Join(Lines, TEXT("\n"));
		TestTrue(TEXT("The dump includes recording-wide summary counts"), Dump.Contains(TEXT("PathfindSummary pathfinds=1 failed=0 partial=0")));
		TestTrue(TEXT("The dump includes current owner/time selection and chain size"), Dump.Contains(TEXT("time=1.000000 current=1 chain=1")));
		TestTrue(TEXT("The dump exposes issue records"), Dump.Contains(TEXT("PathfindIssue")));
		TestTrue(TEXT("The dump exposes selected segment hit data"), Dump.Contains(TEXT("PathfindSegment pathfind=1 segment=0")));
		Query = MakeQuery(2, 7, 10.);
		Query.bStartNotNavigable = true;
		Append(Model, Query);
		Lines.Reset();
		Model.CollectPathfindingDump(1., Lines);
		const FString EarlyDump = FString::Join(Lines, TEXT("\n"));
		TestTrue(TEXT("The cursor-time dump retains an already detected issue"), EarlyDump.Contains(TEXT("pathfind_ids=[1]")));
		TestFalse(TEXT("The cursor-time dump excludes a future issue"), EarlyDump.Contains(TEXT("pathfind_ids=[2]")));
		Lines.Reset();
		Model.CollectPathfindingDump(10., Lines);
		TestTrue(TEXT("The issue is included at its detection time"),
			FString::Join(Lines, TEXT("\n")).Contains(TEXT("pathfind_ids=[2]")));
		Model.SelectPathfindingQuery(2);
		Lines.Reset();
		Model.CollectPathfindingDump(1., Lines);
		const FString FutureSelectionDump = FString::Join(Lines, TEXT("\n"));
		TestFalse(TEXT("A future selected pathfind has no cursor-time record"), FutureSelectionDump.Contains(TEXT("PathfindRecord id=2")));
		TestFalse(TEXT("A future selected pathfind has no cursor-time segments"), FutureSelectionDump.Contains(TEXT("PathfindSegment pathfind=2")));
		Lines.Reset();
		Model.CollectPathfindingDump(10., Lines);
		TestTrue(TEXT("The selected record appears at its capture time"), FString::Join(Lines, TEXT("\n")).Contains(TEXT("PathfindRecord id=2")));
		return !HasAnyErrors();
	}

	AddError(TEXT("Unknown pathfinding analysis case."));
	return false;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingPresentationContractsTest,
	"System.Navigation.Insights.UI.TitlesOwnerUnitsAndNodeLimitEvidence",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingPresentationContractsTest::RunTest(const FString& Parameters)
{
	FInternationalization& Internationalization = FInternationalization::Get();
	FInternationalization::FCultureStateSnapshot CultureState;
	Internationalization.BackupCultureState(CultureState);
	ON_SCOPE_EXIT
	{
		Internationalization.RestoreCultureState(CultureState);
	};
	Internationalization.SetCurrentCulture(TEXT("en-US"));
	using namespace UE::Navigation::Rewind;
	using EKind = ENavigationPathfindingTargetKind;
	const FNavigationPathfindingQueryKey Key{1, 1194};
	TestEqual(TEXT("Whole-query title is its short identity"),
		GetPathfindingItemTitle({Key}, 3).ToString(), FString(TEXT("Pathfind #1194")));
	TestEqual(TEXT("Single-point title preserves both endpoint roles"),
		GetPathfindingItemTitle({Key, EKind::Point, 0, 0}, 1).ToString(), FString(TEXT("Returned start / end")));
	TestEqual(TEXT("Interior-point title includes its position"),
		GetPathfindingItemTitle({Key, EKind::Point, 0, 1}, 3).ToString(), FString(TEXT("Path point 1")));
	TestEqual(TEXT("Segment title includes its position"),
		GetPathfindingItemTitle({Key, EKind::Segment, 0, 2}, 4).ToString(), FString(TEXT("Path segment 2")));
	for (const EKind Kind : {EKind::Polygon, EKind::Link, EKind::RequestedStart, EKind::RequestedEnd,
		EKind::ProjectedStart, EKind::ProjectedEnd, EKind::StartExtent, EKind::EndExtent, EKind::DestinationGap})
	{
		TestFalse(TEXT("Every selectable kind has an explicit title"), GetPathfindingItemTitle({Key, Kind}, 3).IsEmpty());
	}
	TestEqual(TEXT("Only anchored generated suffixes are hidden"),
		GetReadablePathfindingOwnerName(TEXT("NavProfileHost_g1wq2oujwt7d3_1268841619")), FString(TEXT("NavProfileHost")));
	TestEqual(TEXT("A short generated session suffix is removed"),
		GetReadablePathfindingOwnerName(TEXT("NavProfileHost_a1_1268841619")), FString(TEXT("NavProfileHost")));
	TestEqual(TEXT("A globally unique actor id with a name number is removed"),
		GetReadablePathfindingOwnerName(TEXT("StaticMeshActor_UAID_E04F43E60CCA14A401_2106052870")), FString(TEXT("StaticMeshActor")));
	TestEqual(TEXT("A globally unique actor id without a name number is removed"),
		GetReadablePathfindingOwnerName(TEXT("StaticMeshActor_UAID_001122334455667788")), FString(TEXT("StaticMeshActor")));
	TestEqual(TEXT("Authored numeric suffixes remain visible"),
		GetReadablePathfindingOwnerName(TEXT("Waypoint_123")), FString(TEXT("Waypoint_123")));
	TestEqual(TEXT("Tiny positive lengths stay positive"), GetPathfindingLengthText(0.5).ToString(), FString(TEXT("<0.01 m")));
	TestEqual(TEXT("Tiny positive solve durations stay positive"),
		GetPathfindingDurationText(0.0000005).ToString(), FString(TEXT("<0.001 ms")));
	UE::Navigation::FPathfindingRecord Query;
	Query.Kind = UE::Navigation::EPathfindingRecordKind::EngineQuery;
	Query.Diagnostics.Stage = ENavigationPathfindingStage::Search;
	Query.Diagnostics.bOutOfNodes = true;
	Query.Diagnostics.Status = DT_FAILURE | DT_OUT_OF_NODES;
	TestTrue(TEXT("Explicit search status establishes exhaustion even when post-processing reset counters"),
		FNavigationPathfindingViewModel::HasRecordedNodeLimit(Query));
	Query.Diagnostics.NodePoolCount = 8;
	TestTrue(TEXT("Search status and positive count establish exhaustion"), FNavigationPathfindingViewModel::HasRecordedNodeLimit(Query));
	Query.Diagnostics.Status = 0;
	TestFalse(TEXT("Contradictory status cannot establish exhaustion"), FNavigationPathfindingViewModel::HasRecordedNodeLimit(Query));
	Query.Diagnostics.NodePoolCount = 0;
	Query.Diagnostics.bOutOfNodes = false;
	TestFalse(TEXT("Default counters and absent status cannot imply exhaustion"), FNavigationPathfindingViewModel::HasRecordedNodeLimit(Query));
	Query.Diagnostics.Status = DT_FAILURE | DT_OUT_OF_NODES;
	TestFalse(TEXT("Status without the recorded exhaustion flag is insufficient"), FNavigationPathfindingViewModel::HasRecordedNodeLimit(Query));
	Query.Diagnostics.bOutOfNodes = true;
	Query.Diagnostics.Status = DT_FAILURE | DT_OUT_OF_NODES;
	Query.Diagnostics.Stage = ENavigationPathfindingStage::StartProjection;
	TestFalse(TEXT("Projection counters cannot establish search exhaustion"), FNavigationPathfindingViewModel::HasRecordedNodeLimit(Query));
	Query.Diagnostics.Stage = ENavigationPathfindingStage::Search;
	Query.Kind = UE::Navigation::EPathfindingRecordKind::RejectedAttempt;
	TestFalse(TEXT("Rejected attempts cannot exhaust an engine search"), FNavigationPathfindingViewModel::HasRecordedNodeLimit(Query));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationSharedLinkEvidenceTest,
	"System.Navigation.Insights.Pathfinding.Analysis.SharedLinkInstances",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationSharedLinkEvidenceTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	using namespace UE::Navigation::Rewind::AnalysisTests;
	FNavigationEventReadModel Model;
	FPathfindingRecord Query = MakeQuery(1, 7, 2.);
	Query.Points = {{FVector(0., 0., 0.), 100, 555, 0}, {FVector(100., 0., 0.), 101, 0, 0},
		{FVector(200., 0., 0.), 102, 555, 0}, {FVector(300., 0., 0.), 103, 0, 0}};
	Query.Diagnostics.Corridor = {100, 101, 102, 103};
	Query.Diagnostics.CorridorAreas = {2, 3, 4, 5};
	Query.Diagnostics.CorridorFlags = {1, 1, 2, 1};
	Append(Model, Query);
	FPathfindingIdentity NavData;
	NavData.Id = 8;
	NavData.ObjectId = 88;
	Model.PathfindingIdentities.Add(8, NavData);
	TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>();
	Polygons->PolyRefBase = 100;
	Polygons->Areas = {6, 3, 7, 5};
	FNavigationRecordedLink First;
	First.Id = 555;
	First.Start = Query.Points[0].Location;
	First.End = Query.Points[1].Location;
	First.bValidStart = true;
	First.bValidEnd = true;
	First.Area = 6;
	FNavigationRecordedLink Second = First;
	Second.Start = Query.Points[2].Location;
	Second.End = Query.Points[3].Location;
	Second.Area = 7;
	Polygons->Links = {First, Second};
	FNavigationStateEvent Geometry;
	Geometry.Kind = ENavigationRecordKind::Tiles;
	Geometry.bPolygonChannel = true;
	Geometry.NavDataId = 88;
	Geometry.Time = 1.;
	Geometry.SetPolygons(Polygons);
	Model.StateModel.Append(Geometry);
	FNavigationStateEvent Window;
	Window.Kind = ENavigationRecordKind::ViewerWindow;
	Window.NavDataId = 88;
	Window.Time = 1.;
	Window.GetOrAddRarePayload().ViewerId = 1;
	Model.StateModel.Append(Window);
	const FNavigationPathfindingItemExplanation Ambiguous =
		Model.ExplainPathfindingItem(1, 555, ENavigationPathfindingItemKind::Link);
	TestFalse(TEXT("A shared id without an instance cannot claim corridor membership"), Ambiguous.bInCorridor);
	const FNavigationPathfindingItemExplanation FirstEvidence =
		Model.ExplainPathfindingItem(1, 555, ENavigationPathfindingItemKind::Link, 0);
	const FNavigationPathfindingItemExplanation SecondEvidence =
		Model.ExplainPathfindingItem(1, 555, ENavigationPathfindingItemKind::Link, 1);
	TestEqual(TEXT("First traversal uses its own polygon area"), FirstEvidence.Area.Get(255), uint8(2));
	TestEqual(TEXT("Second traversal uses its own polygon area"), SecondEvidence.Area.Get(255), uint8(4));
	TestEqual(TEXT("The second traversal uses its own corridor index"), SecondEvidence.CorridorIndex, 2);
	const FHistoricalItemMetadata FirstMetadata =
		UE::Navigation::Rewind::ReadHistoricalItemMetadata(&Query, *Polygons, INDEX_NONE, 0);
	const FHistoricalItemMetadata SecondMetadata =
		UE::Navigation::Rewind::ReadHistoricalItemMetadata(&Query, *Polygons, INDEX_NONE, 1);
	TestTrue(TEXT("Each historical link instance uses its own solve-time area and flags"),
		FirstMetadata.Area.Get(255) == 2 && FirstMetadata.Flags.Get(0) == 1
		&& SecondMetadata.Area.Get(255) == 4 && SecondMetadata.Flags.Get(0) == 2);
	FNavigationPathfindingTarget Target{{Model.GetSessionGeneration(), 1}, ENavigationPathfindingTargetKind::Link, 555};
	Target.SetLinkInstance(Second);
	const FNavigationPathfindingItemExplanation NativeEvidence =
		Model.ExplainPathfindingItem(1, 555, ENavigationPathfindingItemKind::Link, INDEX_NONE, nullptr, &Target);
	TestEqual(TEXT("An exact native instance uses its own area without a filtered index"), NativeEvidence.Area.Get(255), uint8(4));
	TestEqual(TEXT("An exact native instance uses its own corridor index"), NativeEvidence.CorridorIndex, 2);
	FNavigationPathfindingViewModel ViewModel(Model);
	const FBox Bounds = ViewModel.GetItemBounds(Target);
	TestTrue(TEXT("An exact native instance has focus bounds"), Bounds.IsValid != 0);
	TestEqual(TEXT("Focus bounds exclude the other shared-id instance"), Bounds.GetCenter(), FVector(250., 0., 0.));
	const FNavigationPathfindingItemDetails Details = ViewModel.ReadItemDetails(Target);
	TestTrue(TEXT("Details retain the native instance for row selection"),
		Details.Polygons.Num() == 1 && Details.Polygons[0].Target.LinkInstance == Target.LinkInstance);
	FNavigationRecordedLink Unavailable = Second;
	Unavailable.Start += FVector(1000., 0., 0.);
	Unavailable.End += FVector(1000., 0., 0.);
	Target.SetLinkInstance(Unavailable);
	const FNavigationPathfindingItemExplanation MissingEvidence =
		Model.ExplainPathfindingItem(1, 555, ENavigationPathfindingItemKind::Link, INDEX_NONE, nullptr, &Target);
	TestFalse(TEXT("An unavailable specific instance cannot borrow traversal from the shared id"),
		MissingEvidence.bInCorridor);
	TestFalse(TEXT("Missing instance geometry leaves link traversal unknown"),
		MissingEvidence.EnteredThroughLink.IsSet());

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingLogicalTraversalTest,
	"System.Navigation.Insights.Pathfinding.Analysis.LogicalLinkTraversalWithoutGeometry",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingLogicalTraversalTest::RunTest(const FString&)
{
	using namespace UE::Navigation;
	using namespace UE::Navigation::Rewind::AnalysisTests;
	FNavigationEventReadModel Model;
	FPathfindingRecord Query = MakeQuery(1);
	Query.Points = {{FVector::ZeroVector, 101, 88, 0}, {FVector(100., 0., 0.), 102, 0, 0},
		{FVector(200., 0., 0.), 103, 88, 0}, {FVector(300., 0., 0.), 104, 0, 0}};
	Query.Diagnostics.Corridor = {101, 102, 103, 104};
	Query.Diagnostics.CorridorAreas = {3, 4, 9, 10};
	Append(Model, Query);
	FNavigationPathfindingTarget Target{{Model.GetSessionGeneration(), 1}, ENavigationPathfindingTargetKind::Link, 88};
	const FNavigationPathfindingItemExplanation Ambiguous =
		Model.ExplainPathfindingItem(1, 88, ENavigationPathfindingItemKind::Link, INDEX_NONE, nullptr, &Target);
	TestFalse(TEXT("A repeated logical link cannot choose the first traversal"), Ambiguous.bInCorridor);
	Target.TraversalPointIndex = 2;
	const FNavigationPathfindingItemExplanation Selected =
		Model.ExplainPathfindingItem(1, 88, ENavigationPathfindingItemKind::Link, INDEX_NONE, nullptr, &Target);
	TestEqual(TEXT("The selected second traversal keeps its corridor polygon"), Selected.CorridorIndex, 2);
	TestEqual(TEXT("The selected second traversal keeps its corridor area"), Selected.Area.Get(0), uint8(9));
	TArray<FNavigationPathfindingSegment> Segments;
	Model.BuildPathfindingSegments(1, Segments);
	FNavigationCursorMesh Mesh;
	const TArray<FNavigationConnection> Connections = Mesh.GetConnections(
		{Target.Query, ENavigationPathfindingTargetKind::Segment, 0, 2}, Query, Segments);
	TestTrue(TEXT("Segment-derived logical links retain the selected traversal point"),
		Connections.ContainsByPredicate([](const FNavigationConnection& Connection)
		{
			return Connection.PathfindingTarget.Kind == ENavigationPathfindingTargetKind::Link
				&& Connection.PathfindingTarget.TraversalPointIndex == 2;
		}));
	FNavigationDirtyRequest Empty;
	Empty.Bounds = FBox(FVector(-100.), FVector(100.));
	TestTrue(TEXT("Zero marked tiles form a complete exact set"), Empty.HasAllMarkedTiles());
	TestFalse(TEXT("An exact empty request cannot dirty an overlapping tile"),
		Empty.MarksTile({0, 0, 0}, Empty.Bounds));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationInferredRepathWorkTest,
	"System.Navigation.Insights.Pathfinding.Analysis.InferredRepathEndpointIndex",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationInferredRepathWorkTest::RunTest(const FString&)
{
	using namespace UE::Navigation;
	using namespace UE::Navigation::Rewind::AnalysisTests;
	FNavigationEventReadModel Model;
	constexpr int32 CandidateCount = 256;
	for (int32 Index = 0; Index < CandidateCount; ++Index)
	{
		FPathfindingRecord Candidate = MakeQuery(1000 + Index);
		Candidate.PathId = 1000 + Index;
		Candidate.Revision = 1;
		Candidate.Start.X = 80.;
		Append(Model, Candidate);
		FPathfindingInvalidation Invalidation;
		Invalidation.PathId = Candidate.PathId;
		Invalidation.NavDataId = Candidate.NavDataId;
		Invalidation.Revision = 1;
		Invalidation.RecordingTime = Index == 0 ? 2.9 : 2.;
		Model.PathfindingInvalidations.Add(MakeShared<FPathfindingInvalidation, ESPMode::ThreadSafe>(Invalidation));
	}

	FPathfindingRecord Consuming = MakeQuery(2000, 7, 2.25);
	Consuming.Start.X = 80.;
	Append(Model, Consuming);
	for (int32 Index = 0; Index < 1024; ++Index)
	{
		FPathfindingRecord Noise = MakeQuery(3000 + Index, 7, 2.5);
		Noise.Start.X = -80.;
		Append(Model, Noise);
	}

	FPathfindingRecord Selected = MakeQuery(5000, 7, 3.);
	Selected.PathId = 5000;
	Selected.Revision = 1;
	Append(Model, Selected);
	uint64 Visits = 0;
	const TSharedPtr<const FPathfindingRecord, ESPMode::ThreadSafe> Previous =
		Model.FindInferredPathfindingPreviousQuery(Selected.Id, &Visits);
	TestTrue(TEXT("The exact compatible-time rule selects the sole unconsumed candidate"),
		Previous && Previous->Id == 1000);
	TestTrue(TEXT("Spatially incompatible newer history does not require a full scan per candidate"),
		Visits < uint64(CandidateCount * 100));
	Model.PathfindingInvalidations.RemoveAt(0);
	TestFalse(TEXT("Without the sole unconsumed invalidation no predecessor is inferred"),
		Model.FindInferredPathfindingPreviousQuery(Selected.Id).IsValid());
	return !HasAnyErrors();
}

#endif
