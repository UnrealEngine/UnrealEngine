// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Navigation/NavigationTypes.h"
#include "Internationalization/Internationalization.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "NavigationEventReadModel.h"
#include "NavigationPathfindingDrawData.h"
#include "NavigationPathfindingViewModel.h"

#include <cfloat>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingRouteInformationTest,
	"System.Navigation.Insights.Pathfinding.Information.RouteAreasAndMergedFacts",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingRouteInformationTest::RunTest(const FString& Parameters)
{
	FInternationalization& Internationalization = FInternationalization::Get();
	FInternationalization::FCultureStateSnapshot CultureState;
	Internationalization.BackupCultureState(CultureState);
	ON_SCOPE_EXIT
	{
		Internationalization.RestoreCultureState(CultureState);
	};
	Internationalization.SetCurrentCulture(TEXT("en-US"));
	using namespace UE::Navigation;
	using EKind = ENavigationPathfindingTargetKind;
	using ESection = ENavigationPathfindingDetailSection;
	FNavigationEventReadModel Model;
	Model.AddMesh({RewindDebugger::FObjectId(80), 10, TEXT("RouteMesh")});
	FPathfindingIdentity Identity;
	Identity.Id = 8;
	Identity.ObjectId = 80;
	Identity.WorldId = 10;
	Model.PathfindingIdentities.Add(8, Identity);
	FNavigationStateEvent Info;
	Info.Kind = ENavigationRecordKind::Info;
	Info.NavDataId = 80;
	FNavigationStateEventRarePayload& InfoRare = Info.GetOrAddRarePayload();
	InfoRare.AgentName = TEXT("RouteAgent");
	InfoRare.AreaClasses.Add(4, TEXT("/Script/NavigationSystem.NavArea_Default"));
	InfoRare.AreaClasses.Add(5, TEXT("/Script/NavigationSystem.NavArea_Water"));
	Model.StateModel.Append(Info);
	FNavigationStateEvent Window;
	Window.Kind = ENavigationRecordKind::ViewerWindow;
	Window.NavDataId = 80;
	Window.Time = 1.95;
	Window.GetOrAddRarePayload().ViewerId = 1;
	Model.StateModel.Append(Window);
	TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>();
	Polygons->PolyRefBase = 100;
	Polygons->Areas = {4, 5, 5};
	Polygons->Vertices = {
		FVector(0., -100., 0.), FVector(100., -100., 0.), FVector(0., 100., 0.), FVector(100., 100., 0.),
		FVector(200., -100., 0.), FVector(200., 100., 0.),
		FVector(0., -100., 1000.), FVector(200., -100., 1000.),
		FVector(0., 100., 1000.), FVector(200., 100., 1000.)};
	Polygons->TriangleIndices = {0, 1, 2, 1, 3, 2, 1, 4, 3, 4, 5, 3, 6, 7, 8, 7, 9, 8};
	Polygons->TrianglePolygons = {0, 0, 1, 1, 2, 2};
	Polygons->FittedBounds = FBox(FVector(0., -100., 0.), FVector(200., 100., 1000.));
	FNavigationStateEvent Snapshot;
	Snapshot.Kind = ENavigationRecordKind::Tiles;
	Snapshot.NavDataId = 80;
	Snapshot.Time = 1.95;
	Snapshot.SetPolygons(Polygons);
	Snapshot.bPolygonChannel = true;
	Model.StateModel.Append(Snapshot);
	FPathfindingRecord Record;
	Record.Id = 1;
	Record.WorldId = 10;
	Record.NavDataId = 8;
	Record.RecordingTime = 2.;
	Record.Start = FVector::ZeroVector;
	Record.End = FVector(300., 0., 0.);
	Record.Points = {{Record.Start, 100}, {Record.End, 101}};
	Record.Length = 300.;
	Record.Result = static_cast<uint8>(ENavigationQueryResult::Success);
	Record.Diagnostics.Stage = ENavigationPathfindingStage::Complete;
	Record.Diagnostics.NodePoolCount = 12;
	Record.Diagnostics.Corridor = {100, 101, 102};
	Record.Diagnostics.CorridorAreas = {4, 5, 5};
	Record.FilterId = 9;
	FPathfindingFilterSnapshot Filter;
	Filter.IncludeFlags = 0xFFFF;
	Filter.ExcludeFlags = 0;
	Filter.MaxSearchNodes = 64;
	Model.PathfindingFilters.Add(9, MakeShared<FPathfindingFilterSnapshot, ESPMode::ThreadSafe>(Filter));
	FNavigationStateEvent Event;
	Event.Kind = ENavigationRecordKind::Pathfind;
	Event.Time = Record.RecordingTime;
	Event.SetPathfinding(MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(Record));
	Model.AppendNavigationEvent(Event);
	FNavigationPathfindingViewModel& View = Model.GetPathfindingViewModel();
	const TSharedRef<FNavigationPathfindingDrawData> Geometry =
		FNavigationPathfindingDrawData::Build(Model, View.MakeKey(1), 0.);
	TestEqual(TEXT("The route fixture retains all six historical corridor triangles"),
		Geometry->Triangles.Num(), 6);
	const FNavigationPathfindingItemDetails Details = View.ReadItemDetails({View.MakeKey(1), EKind::Query});
	const auto FindRow = [&Details](const TCHAR* Label)
	{
		return Details.Rows.FindByPredicate([Label](const FNavigationPathfindingDetailRow& Row)
		{
			return Row.Label.ToString() == Label;
		});
	};
	const FNavigationPathfindingDetailRow* const Areas = FindRow(TEXT("Route areas"));
	if (TestNotNull(TEXT("The returned route has an area summary"), Areas))
	{
		TestEqual(TEXT("Triangle boundaries and stacked shapes do not double-count route lengths"),
			Areas->Value.ToString(), FString(TEXT("Default 1.00 m, Not recorded 1.00 m, Water 1.00 m")));
	}

	// A vertical link above stacked polygons: its XY span is a point inside both, yet none of its length is on them. The upper
	// polygon's recorded area 6 has no class name in the navmesh info.
	FPathfindingRecord LinkRecord = Record;
	LinkRecord.Id = 2;
	LinkRecord.RecordingTime = 2.5;
	LinkRecord.End = FVector(150., 0., 1000.);
	LinkRecord.Points = {{Record.Start, 100}, {FVector(50., 0., 0.), 100, 7}, {FVector(50., 0., 1000.), 102}, {LinkRecord.End, 102}};
	LinkRecord.Length = 1150.;
	LinkRecord.Diagnostics.Corridor = {100, 102};
	LinkRecord.Diagnostics.CorridorAreas = {4, 6};
	FNavigationStateEvent LinkEvent = Event;
	LinkEvent.Time = LinkRecord.RecordingTime;
	LinkEvent.SetPathfinding(MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(LinkRecord));
	Model.AppendNavigationEvent(LinkEvent);
	const FNavigationPathfindingItemDetails LinkDetails = View.ReadItemDetails({View.MakeKey(2), EKind::Query});
	const FNavigationPathfindingDetailRow* const LinkAreas = LinkDetails.Rows.FindByPredicate([](const FNavigationPathfindingDetailRow& Row)
	{
		return Row.Label.ToString() == TEXT("Route areas");
	});
	if (TestNotNull(TEXT("The route with a link has an area summary"), LinkAreas))
	{
		TestEqual(TEXT("Link traversal is not ground area, and an area without a class keeps its id"),
			LinkAreas->Value.ToString(), FString(TEXT("Area 6 1.00 m, Default 0.50 m, Nav link 10.00 m")));
	}

	const FNavigationPathfindingDetailRow* const Nodes = FindRow(TEXT("Nodes used"));
	TestTrue(TEXT("Node usage and budget have one actionable row"),
		Nodes && Nodes->Section == ESection::Path && Nodes->Value.ToString() == TEXT("12 of 64"));
	TestNull(TEXT("The default filter is hidden"), FindRow(TEXT("Filter")));
	TestNull(TEXT("The node budget has no duplicate row"), FindRow(TEXT("Node budget")));
	const FNavigationPathfindingDetailRow* const Detour = FindRow(TEXT("Detour"));
	TestTrue(TEXT("Detour compares the returned length with the requested endpoints"),
		Detour && Detour->Value.ToString().Contains(TEXT("3.00 m path for 3.00 m straight line (1x)")));
	const FNavigationPathfindingDetailRow* const Radius = FindRow(TEXT("Agent radius"));
	TestTrue(TEXT("Agent radius remains available under Engine details"), Radius && Radius->Section == ESection::EngineRequest);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingInteriorMarkerTest,
	"System.Navigation.Insights.Pathfinding.Information.InteriorMarkersAndPicking",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingInteriorMarkerTest::RunTest(const FString& Parameters)
{
	using EKind = ENavigationPathfindingTargetKind;
	FNavigationPathfindingDrawData Data;
	Data.PathPointCount = 3;
	const FNavigationPathfindingQueryKey Key{1, 1};
	Data.Points.Add({FVector::ZeroVector, {Key, EKind::Point, 100, 1}});
	Data.Lines.Add({FVector(-100., 0., 0.), FVector(100., 0., 0.), {Key, EKind::Segment, 0, 0}});
	const FNavigationPathfindingTarget Selected = Data.Points[0].Target;
	TestFalse(TEXT("Unselected interior points are hidden"), Data.IsMarkerVisible(Data.Points[0]));
	TestTrue(TEXT("The selected interior point is visible"), Data.IsMarkerVisible(Data.Points[0], &Selected));
	const FVector Origin(0., 0., 1000.);
	const FVector Direction(0., 0., -1.);
	const FNavigationPathfindingHit RouteHit = Data.Pick(Origin, Direction, 1., 0.);
	TestTrue(TEXT("Hidden points cannot intercept route selection"), RouteHit.bHit && RouteHit.Target.Kind == EKind::Segment);
	const FNavigationPathfindingHit PointHit = Data.Pick(Origin, Direction, 1., 0., DBL_MAX, nullptr, &Selected);
	TestTrue(TEXT("Selected points retain their pick target"), PointHit.bHit && PointHit.Target == Selected);
	Data.Points[0].Target.Index = 0;
	TestTrue(TEXT("The first returned point stays visible"), Data.IsMarkerVisible(Data.Points[0]));
	Data.Points[0].Target.Index = 2;
	TestTrue(TEXT("The last returned point stays visible"), Data.IsMarkerVisible(Data.Points[0]));
	Data.Points[0].Target = {Key, EKind::RequestedEnd};
	Data.Points[0].Roles = {Selected};
	TestTrue(TEXT("Endpoint markers retain a selected coincident role"), Data.IsMarkerVisible(Data.Points[0], &Selected));
	Data.Points[0].bMerged = true;
	TestFalse(TEXT("Merged endpoint copies do not draw twice"), Data.IsMarkerVisible(Data.Points[0], &Selected));

	return !HasAnyErrors();
}

#endif
