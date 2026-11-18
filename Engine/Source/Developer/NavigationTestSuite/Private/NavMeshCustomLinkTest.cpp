// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavMeshTestWorld.h"
#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "AI/Navigation/NavigationElement.h"
#include "AI/Navigation/NavigationRelevantData.h"
#include "AI/NavigationModifier.h"
#include "Components/BoxComponent.h"
#include "Detour/DetourCommon.h"
#include "Detour/DetourNavMesh.h"
#include "Detour/DetourNavMeshQuery.h"
#include "Engine/CollisionProfile.h"
#include "Engine/World.h"
#include "Misc/OutputDeviceRedirector.h"
#include "NavAreas/NavArea_Default.h"
#include "NavigationSystem.h"
#include "NavLinkCustomComponent.h"
#include "NavMesh/NavMeshPath.h"

#include <atomic>

namespace UE::Navigation::NavMeshCustomLinkTest
{

// A wall splits the test floor along X, the custom link is the only way to cross it.
constexpr double WallX = 1600.;
constexpr double WallHalfThickness = 20.;
constexpr double WallHalfHeight = 150.;

// Link points, relative to the link owner spawned at the origin. Away from the default test obstacles.
constexpr double LinkLeftX = 1450.;
constexpr double LinkRightX = 1750.;
constexpr double LinkY = -1500.;
constexpr double SegmentHalfWidth = 200.;

// Path queries go from one side of the wall to the other.
constexpr double QueryLeftX = 1300.;
constexpr double QueryRightX = 1900.;

/** Positions of the wall, of the link and of the path queries. */
struct FLinkLayout
{
	double WallX = UE::Navigation::NavMeshCustomLinkTest::WallX;
	double LinkLeftX = UE::Navigation::NavMeshCustomLinkTest::LinkLeftX;
	double LinkRightX = UE::Navigation::NavMeshCustomLinkTest::LinkRightX;
	double LinkY = UE::Navigation::NavMeshCustomLinkTest::LinkY;
	double SegmentHalfWidth = UE::Navigation::NavMeshCustomLinkTest::SegmentHalfWidth;
	double QueryLeftX = UE::Navigation::NavMeshCustomLinkTest::QueryLeftX;
	double QueryRightX = UE::Navigation::NavMeshCustomLinkTest::QueryRightX;
};

/** Layout centered on the world origin, which is a corner of the navmesh tile grid: the segment link spans the 4 tiles around it.
 *  No default test obstacle is close to the origin. */
inline FLinkLayout MakeTileCornerLayout()
{
	FLinkLayout Layout;
	Layout.WallX = 0.;
	Layout.LinkLeftX = -150.;
	Layout.LinkRightX = 150.;
	Layout.LinkY = 0.;
	Layout.SegmentHalfWidth = 150.;
	Layout.QueryLeftX = -300.;
	Layout.QueryRightX = 300.;
	return Layout;
}

#if WITH_NAVMESH_SEGMENT_LINKS
/** Counts the warnings about segment links spanning more than 2x2 navmesh tiles, logged while it exists (from any thread). */
class FSegmentLinkTileBlockWarningCounter : public FOutputDevice
{
public:
	FSegmentLinkTileBlockWarningCounter()
	{
		GLog->AddOutputDevice(this);
	}

	virtual ~FSegmentLinkTileBlockWarningCounter() override
	{
		GLog->RemoveOutputDevice(this);
	}

	int32 GetCount() const
	{
		// The warnings are logged by the tile generators, possibly from other threads.
		GLog->Flush();
		return Count.load();
	}

	virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		if (Verbosity == ELogVerbosity::Warning && Category == LogSegmentLink.GetCategoryName() && FCString::Strstr(Message, TEXT("spans more than 2x2 navmesh tiles")))
		{
			++Count;
		}
	}

	virtual bool CanBeUsedOnAnyThread() const override
	{
		return true;
	}

	virtual bool CanBeUsedOnMultipleThreads() const override
	{
		return true;
	}

private:
	std::atomic<int32> Count = 0;
};
#endif // WITH_NAVMESH_SEGMENT_LINKS

struct FCustomLinkTestEnvironment : UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment
{
	UNavLinkCustomComponent* Link = nullptr;
	bool bUseSegmentLink = false;

	/** Can be changed before Setup. */
	FLinkLayout Layout;

	bool Setup(FAutomationTestBase& Test, const bool bInUseSegmentLink)
	{
		bUseSegmentLink = bInUseSegmentLink;
		OnPreBuild = [this](FNavMeshTestEnvironment&, FAutomationTestBase& InTest)
		{
			return SpawnWall(InTest) && SpawnLink(InTest);
		};

		return FNavMeshTestEnvironment::Setup(Test);
	}

	/** Same as Setup, but the link modifier is exported directly by a navigation element, without going through the link processor
	 *  (FNavigationSystem::FNavLinkProcessor), like ABuildingWall does: the direction of the link is only handled by the navmesh generator.
	 *  Link stays null. */
	bool SetupWithoutLinkProcessor(FAutomationTestBase& Test, const bool bInUseSegmentLink, const ENavLinkDirection::Type Direction)
	{
		bUseSegmentLink = bInUseSegmentLink;
		OnPreBuild = [this, Direction](FNavMeshTestEnvironment&, FAutomationTestBase& InTest)
		{
			return SpawnWall(InTest) && AddLinkElement(InTest, Direction);
		};

		return FNavMeshTestEnvironment::Setup(Test);
	}

	bool SpawnWall(FAutomationTestBase& Test)
	{
		AActor* WallActor = World->SpawnActor<AActor>();
		if (!WallActor)
		{
			Test.AddError(TEXT("Failed to spawn wall actor"));
			return false;
		}

		UBoxComponent* Wall = NewObject<UBoxComponent>(WallActor, TEXT("WallBox"));
		Wall->SetBoxExtent(FVector(WallHalfThickness, FloorHalfExtent.Y + 100., WallHalfHeight));
		Wall->SetWorldLocation(FVector(Layout.WallX, 0., FloorHalfExtent.Z + WallHalfHeight));
		Wall->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
		Wall->SetMobility(EComponentMobility::Static);
		WallActor->SetRootComponent(Wall);
		Wall->RegisterComponent();
		return true;
	}

	bool SpawnLink(FAutomationTestBase& Test)
	{
		AActor* LinkActor = World->SpawnActor<AActor>();
		if (!LinkActor)
		{
			Test.AddError(TEXT("Failed to spawn link actor"));
			return false;
		}

		Link = NewObject<UNavLinkCustomComponent>(LinkActor, TEXT("CustomLink"));
		if (bUseSegmentLink)
		{
			SetSegmentLinkData(ENavLinkDirection::BothWays);
		}
		else
		{
			const double LinkZ = FloorHalfExtent.Z + 10.;
			Link->SetLinkData(FVector(Layout.LinkLeftX, Layout.LinkY, LinkZ), FVector(Layout.LinkRightX, Layout.LinkY, LinkZ), ENavLinkDirection::BothWays);
		}
		Link->RegisterComponent();

		return true;
	}

	/** Adds a navigation element exporting the link of the layout with the given direction. */
	bool AddLinkElement(FAutomationTestBase& Test, const ENavLinkDirection::Type Direction)
	{
		AActor* LinkOwner = World->SpawnActor<AActor>();
		if (!LinkOwner)
		{
			Test.AddError(TEXT("Failed to spawn link owner actor"));
			return false;
		}

		const double LinkZ = FloorHalfExtent.Z + 10.;
		const double MinY = Layout.LinkY - Layout.SegmentHalfWidth;
		const double MaxY = Layout.LinkY + Layout.SegmentHalfWidth;
		TArray<FNavigationLink> PointLinks;
		TArray<FNavigationSegmentLink> SegmentLinks;
		if (bUseSegmentLink)
		{
			FNavigationSegmentLink& SegmentLink = SegmentLinks.Emplace_GetRef(
				FVector(Layout.LinkLeftX, MinY, LinkZ), FVector(Layout.LinkLeftX, MaxY, LinkZ),
				FVector(Layout.LinkRightX, MinY, LinkZ), FVector(Layout.LinkRightX, MaxY, LinkZ));
			SegmentLink.Direction = Direction;
			SegmentLink.SetAreaClass(UNavArea_Default::StaticClass());
		}
		else
		{
			FNavigationLink& PointLink = PointLinks.Emplace_GetRef(FVector(Layout.LinkLeftX, Layout.LinkY, LinkZ), FVector(Layout.LinkRightX, Layout.LinkY, LinkZ));
			PointLink.Direction = Direction;
			PointLink.SetAreaClass(UNavArea_Default::StaticClass());
		}

		FNavigationElement Element(*LinkOwner);
		Element.SetBounds(FBox(FVector(Layout.LinkLeftX, MinY, 0.), FVector(Layout.LinkRightX, MaxY, LinkZ)).ExpandBy(100.));
		Element.SetGeometryExportType(EHasCustomNavigableGeometry::DontExport);
		Element.NavigationDataExportDelegate.BindLambda([PointLinks, SegmentLinks](const FNavigationElement&, FNavigationRelevantData& Data)
			{
				if (!PointLinks.IsEmpty())
				{
					Data.Modifiers.Add(FSimpleLinkNavModifier(PointLinks, FTransform::Identity));
				}
				if (!SegmentLinks.IsEmpty())
				{
					Data.Modifiers.Add(FSimpleLinkNavModifier(SegmentLinks, FTransform::Identity));
				}
			});
		UNavigationSystemV1::AddNavigationElement(World, MoveTemp(Element));
		return true;
	}

	/** Sets the segment link geometry of the layout: the left segment at LinkLeftX goes to the right segment at LinkRightX. */
	void SetSegmentLinkData(const ENavLinkDirection::Type Direction)
	{
		const double LinkZ = FloorHalfExtent.Z + 10.;
		const double MinY = Layout.LinkY - Layout.SegmentHalfWidth;
		const double MaxY = Layout.LinkY + Layout.SegmentHalfWidth;
		Link->SetSegmentLinkData(
			FVector(Layout.LinkLeftX, MinY, LinkZ), FVector(Layout.LinkLeftX, MaxY, LinkZ),
			FVector(Layout.LinkRightX, MinY, LinkZ), FVector(Layout.LinkRightX, MaxY, LinkZ),
			Direction);
	}

	/** Returns the navmesh tiles under the 4 points of the segment link. */
	TSet<FIntPoint> GetSegmentLinkTiles() const
	{
		const FVector LinkPoints[] =
		{
			Link->GetStartPoint(),
			Link->GetStartSegmentEndPoint(),
			Link->GetEndPoint(),
			Link->GetEndSegmentEndPoint(),
		};

		TSet<FIntPoint> LinkTiles;
		for (const FVector& LinkPoint : LinkPoints)
		{
			int32 TileX = 0, TileY = 0;
			if (NavMesh->GetNavMeshTileXY(LinkPoint, TileX, TileY))
			{
				LinkTiles.Add(FIntPoint(TileX, TileY));
			}
		}
		return LinkTiles;
	}

	/** Changes the direction of the segment link and rebuilds the navmesh. */
	void SetSegmentLinkDirectionAndRebuild(const ENavLinkDirection::Type Direction)
	{
		SetSegmentLinkData(Direction);

		// The tick applies the pending navigation octree update before rebuilding the navmesh.
		TickNavigationSystem();
		NavSys->Build();
	}

	/** Finds a path from the left side of the wall to the right side, or from the right side to the left side when bRightToLeft is set. */
	FPathFindingResult FindPathAcrossWall(const double Y, const bool bRightToLeft = false) const
	{
		const FVector Left(Layout.QueryLeftX, Y, NavMeshOrigin.Z);
		const FVector Right(Layout.QueryRightX, Y, NavMeshOrigin.Z);
		FPathFindingQuery Query(nullptr, *NavMesh, bRightToLeft ? Right : Left, bRightToLeft ? Left : Right);
		return NavSys->FindPathSync(Query);
	}

	bool IsCompletePath(const FPathFindingResult& Result) const
	{
		return Result.IsSuccessful() && Result.Path.IsValid() && !Result.Path->IsPartial();
	}

	bool HasPathPointOnLink(const FNavigationPath& Path) const
	{
		return Path.GetPathPoints().ContainsByPredicate([this](const FNavPathPoint& PathPoint)
			{
				return PathPoint.CustomNavLinkId == Link->GetId();
			});
	}

#if WITH_NAVMESH_CLUSTER_LINKS
	/** Tests whether the cluster graph (hierarchical pathfinding) finds a path across the wall at LinkY, from left to right or from right to left.
	 *  Queries Detour directly, since ARecastNavMesh::TestHierarchicalPath falls back to the regular search when the navmesh has no clusters. */
	void TestClusterPathAcrossWall(FAutomationTestBase& Test, const TCHAR* LinkName, const bool bRightToLeft, const bool bExpectedPath) const
	{
		const TCHAR* DirectionName = bRightToLeft ? TEXT("right to left") : TEXT("left to right");
		const FVector Left(Layout.QueryLeftX, Layout.LinkY, NavMeshOrigin.Z);
		const FVector Right(Layout.QueryRightX, Layout.LinkY, NavMeshOrigin.Z);
		const NavNodeRef StartRef = NavMesh->FindNearestPoly(bRightToLeft ? Right : Left, NavMesh->GetDefaultQueryExtent());
		const NavNodeRef EndRef = NavMesh->FindNearestPoly(bRightToLeft ? Left : Right, NavMesh->GetDefaultQueryExtent());
		if (!Test.TestTrue(*FString::Printf(TEXT("%s, %s: the cluster path query locations should be on the navmesh"), LinkName, DirectionName),
			StartRef != INVALID_NAVNODEREF && EndRef != INVALID_NAVNODEREF))
		{
			return;
		}

		constexpr int ClusterQueryMaxNodes = 2048;
		dtNavMeshQuery ClusterQuery;
		ClusterQuery.init(NavMesh->GetRecastMesh(), ClusterQueryMaxNodes);
		const dtStatus Status = ClusterQuery.testClusterPath(StartRef, EndRef);
		if (!Test.TestFalse(*FString::Printf(TEXT("%s, %s: the navmesh should have clusters"), LinkName, DirectionName), dtStatusDetail(Status, DT_INVALID_PARAM)))
		{
			return;
		}

		// A search running out of nodes would fail even if a path exists.
		if (!Test.TestFalse(*FString::Printf(TEXT("%s, %s: the cluster path query should not run out of nodes"), LinkName, DirectionName),
			dtStatusDetail(Status, DT_OUT_OF_NODES)))
		{
			return;
		}

		Test.TestEqual(*FString::Printf(TEXT("%s, %s: the cluster graph should find a path only if the link allows it"), LinkName, DirectionName),
			dtStatusSucceed(Status), bExpectedPath);
	}
#endif // WITH_NAVMESH_CLUSTER_LINKS

#if WITH_NAVMESH_SEGMENT_LINKS
	/** Connected part of the segment link, defined by its ranges on the left and right segments, relative to the segment lengths. */
	struct FSegmentLinkPart
	{
		int32 TileIndex = INDEX_NONE;
		double StartT = 0.;
		double EndT = 0.;
		double StartTB = 0.;
		double EndTB = 0.;
	};

	/** Gathers the connected parts of the segment link from all the navmesh tiles. */
	TArray<FSegmentLinkPart> GatherSegmentLinkParts() const
	{
		TArray<FSegmentLinkPart> Parts;
		const dtNavMesh* DetourMesh = NavMesh->GetRecastMesh();
		if (!DetourMesh)
		{
			return Parts;
		}

		for (int32 TileIndex = 0; TileIndex < DetourMesh->getMaxTiles(); ++TileIndex)
		{
			const dtMeshTile* Tile = DetourMesh->getTile(TileIndex);
			if (!Tile || !Tile->header)
			{
				continue;
			}

			for (int32 SegIndex = 0; SegIndex < Tile->header->offMeshSegConCount; ++SegIndex)
			{
				const dtOffMeshSegmentConnection& Con = Tile->offMeshSeg[SegIndex];
				if (Con.userId != Link->GetId().GetId())
				{
					continue;
				}

				const dtReal* SegmentStarts[2] = { Con.startA, Con.startB };
				dtReal SegmentDirs[2][3];
				dtReal SegmentLengthSqs[2];
				dtVsub(SegmentDirs[0], Con.endA, Con.startA);
				dtVsub(SegmentDirs[1], Con.endB, Con.startB);
				for (int32 Side = 0; Side < 2; ++Side)
				{
					SegmentLengthSqs[Side] = dtVdot(SegmentDirs[Side], SegmentDirs[Side]);
				}

				for (int32 PartIndex = 0; PartIndex < DT_MAX_OFFMESH_SEGMENT_PARTS; ++PartIndex)
				{
					const dtPoly& Poly = Tile->polys[Tile->header->offMeshSegPolyBase + SegIndex * DT_MAX_OFFMESH_SEGMENT_PARTS + PartIndex];
					if (Poly.vertCount == 0 || Poly.firstLink == DT_NULL_LINK)
					{
						continue;
					}

					// The vertices of a part are its start and end on the left segment, then its start and end on the right segment.
					double PartT[4];
					for (int32 PointIndex = 0; PointIndex < 4; ++PointIndex)
					{
						const int32 Side = PointIndex / 2;
						dtReal PartPoint[3];
						Tile->verts[Poly.verts[PointIndex]].toWorld(Tile->header->bmin, PartPoint);
						dtReal ToPoint[3];
						dtVsub(ToPoint, PartPoint, SegmentStarts[Side]);
						PartT[PointIndex] = SegmentLengthSqs[Side] > 0. ? dtVdot(ToPoint, SegmentDirs[Side]) / SegmentLengthSqs[Side] : 0.;
					}

					Parts.Add({ TileIndex, FMath::Min(PartT[0], PartT[1]), FMath::Max(PartT[0], PartT[1]), FMath::Min(PartT[2], PartT[3]), FMath::Max(PartT[2], PartT[3]) });
				}
			}
		}

		return Parts;
	}

	/** Tests that the segment link has connected parts and that no part is duplicated or overlaps another one.
	 *  Parts can share a range on one segment (e.g. one ground poly on the left side facing several ground polys on the right side),
	 *  so two parts only overlap if their ranges overlap on both segments. */
	void TestSegmentLinkParts(FAutomationTestBase& Test, const TArray<FSegmentLinkPart>& Parts) const
	{
		Test.TestTrue(TEXT("Segment link should have connected parts"), Parts.Num() > 0);

		auto RangesOverlap = [](double StartA, double EndA, double StartB, double EndB)
			{
				return StartA < EndB - UE_KINDA_SMALL_NUMBER && StartB < EndA - UE_KINDA_SMALL_NUMBER;
			};

		for (int32 Index = 0; Index < Parts.Num(); ++Index)
		{
			for (int32 OtherIndex = Index + 1; OtherIndex < Parts.Num(); ++OtherIndex)
			{
				const FSegmentLinkPart& Part = Parts[Index];
				const FSegmentLinkPart& Other = Parts[OtherIndex];
				Test.TestFalse(*FString::Printf(TEXT("Segment link part [%.3f, %.3f]-[%.3f, %.3f] (tile %d) should not overlap part [%.3f, %.3f]-[%.3f, %.3f] (tile %d)"),
					Part.StartT, Part.EndT, Part.StartTB, Part.EndTB, Part.TileIndex, Other.StartT, Other.EndT, Other.StartTB, Other.EndTB, Other.TileIndex),
					RangesOverlap(Part.StartT, Part.EndT, Other.StartT, Other.EndT) && RangesOverlap(Part.StartTB, Part.EndTB, Other.StartTB, Other.EndTB));
			}
		}
	}

	/** Moves the segment link so that its segments are centered on the navmesh tile border at Y = -TileSize, then rebuilds the navmesh.
	 *  The segments are shorter than a tile so that the segment link spans 2 tiles. */
	bool MoveSegmentLinkAcrossTileBorder(FAutomationTestBase& Test, double& OutMinY, double& OutMaxY)
	{
		const double TileSize = NavMesh->GetTileSizeUU();

		// The segments must stay on the test floor and away from the test obstacles (Y < 0 around the wall).
		const double MaxTileSize = (FloorHalfExtent.Y - 100.) / 1.45;
		if (!Test.TestTrue(*FString::Printf(TEXT("Navmesh tile size (%.0f) should be at most %.0f for the segment link to cross a tile border on the test floor"), TileSize, MaxTileSize),
			TileSize <= MaxTileSize))
		{
			return false;
		}

		const double LinkZ = FloorHalfExtent.Z + 10.;
		const double BorderY = -TileSize;
		OutMinY = BorderY - TileSize * 0.45;
		OutMaxY = BorderY + TileSize * 0.45;

		int32 MinTileX = 0, MinTileY = 0, MaxTileX = 0, MaxTileY = 0;
		NavMesh->GetNavMeshTileXY(FVector(Layout.LinkLeftX, OutMinY, LinkZ), MinTileX, MinTileY);
		NavMesh->GetNavMeshTileXY(FVector(Layout.LinkLeftX, OutMaxY, LinkZ), MaxTileX, MaxTileY);
		if (!Test.TestNotEqual(TEXT("Segment link should cross a navmesh tile border"), MinTileY, MaxTileY))
		{
			return false;
		}

		Link->SetSegmentLinkData(
			FVector(Layout.LinkLeftX, OutMinY, LinkZ), FVector(Layout.LinkLeftX, OutMaxY, LinkZ),
			FVector(Layout.LinkRightX, OutMinY, LinkZ), FVector(Layout.LinkRightX, OutMaxY, LinkZ),
			ENavLinkDirection::BothWays);

		// The tick applies the pending navigation octree update before rebuilding the navmesh.
		TickNavigationSystem();
		NavSys->Build();
		return true;
	}
#endif // WITH_NAVMESH_SEGMENT_LINKS
};

/** Tests the paths across the wall for a link of each direction, exported without the link processor. */
bool TestLinkDirectionsWithoutLinkProcessor(FAutomationTestBase& Test, const bool bUseSegmentLink)
{
	struct FDirectionCase
	{
		ENavLinkDirection::Type Direction;
		const TCHAR* Name;
		bool bLeftToRightAllowed;
		bool bRightToLeftAllowed;
	};
	const FDirectionCase DirectionCases[] =
	{
		{ ENavLinkDirection::BothWays, TEXT("BothWays"), true, true },
		{ ENavLinkDirection::LeftToRight, TEXT("LeftToRight"), true, false },
		{ ENavLinkDirection::RightToLeft, TEXT("RightToLeft"), false, true },
	};

	const TCHAR* LinkType = bUseSegmentLink ? TEXT("segment link") : TEXT("point link");
	for (const FDirectionCase& DirectionCase : DirectionCases)
	{
		FCustomLinkTestEnvironment Environment;
		if (!Environment.SetupWithoutLinkProcessor(Test, bUseSegmentLink, DirectionCase.Direction))
		{
			return false;
		}

		Test.TestEqual(*FString::Printf(TEXT("%s %s: path from left to right should be complete only if the direction allows it"), DirectionCase.Name, LinkType),
			Environment.IsCompletePath(Environment.FindPathAcrossWall(LinkY, /*bRightToLeft*/ false)), DirectionCase.bLeftToRightAllowed);
		Test.TestEqual(*FString::Printf(TEXT("%s %s: path from right to left should be complete only if the direction allows it"), DirectionCase.Name, LinkType),
			Environment.IsCompletePath(Environment.FindPathAcrossWall(LinkY, /*bRightToLeft*/ true)), DirectionCase.bRightToLeftAllowed);
	}

	return !Test.HasAnyErrors();
}

} // namespace UE::Navigation::NavMeshCustomLinkTest

//----------------------------------------------------------------------//
// Point link
//----------------------------------------------------------------------//

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCustomLink_PointPathUsesLink,
	"System.Navigation.NavMesh.CustomLink.Point.PathUsesLink",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCustomLink_PointPathUsesLink::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshCustomLinkTest;

	FCustomLinkTestEnvironment Environment;
	if (!Environment.Setup(*this, /*bUseSegmentLink*/ false))
	{
		return false;
	}

	const FPathFindingResult Result = Environment.FindPathAcrossWall(LinkY);
	TestTrue(TEXT("Path across the wall should be complete"), Environment.IsCompletePath(Result));
	if (Result.Path.IsValid())
	{
		TestTrue(TEXT("Path should contain the custom link id"), Result.Path->ContainsCustomLink(Environment.Link->GetId()));
		TestTrue(TEXT("A path point should start the custom link"), Environment.HasPathPointOnLink(*Result.Path));
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCustomLink_PointDisabled,
	"System.Navigation.NavMesh.CustomLink.Point.Disabled",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCustomLink_PointDisabled::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshCustomLinkTest;

	FCustomLinkTestEnvironment Environment;
	if (!Environment.Setup(*this, /*bUseSegmentLink*/ false))
	{
		return false;
	}

	// Disabling the link switches it to the disabled area (null by default) without rebuilding the navmesh.
	Environment.Link->SetEnabled(false);
	TestFalse(TEXT("Path across the wall should not be complete when the link is disabled"),
		Environment.IsCompletePath(Environment.FindPathAcrossWall(LinkY)));

	Environment.Link->SetEnabled(true);
	TestTrue(TEXT("Path across the wall should be complete when the link is enabled again"),
		Environment.IsCompletePath(Environment.FindPathAcrossWall(LinkY)));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCustomLink_PointDirectionWithoutLinkProcessor,
	"System.Navigation.NavMesh.CustomLink.Point.DirectionWithoutLinkProcessor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCustomLink_PointDirectionWithoutLinkProcessor::RunTest(const FString& Parameters)
{
	return UE::Navigation::NavMeshCustomLinkTest::TestLinkDirectionsWithoutLinkProcessor(*this, /*bUseSegmentLink*/ false);
}

#if WITH_NAVMESH_CLUSTER_LINKS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCustomLink_PointHierarchicalPath,
	"System.Navigation.NavMesh.CustomLink.Point.HierarchicalPath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCustomLink_PointHierarchicalPath::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshCustomLinkTest;

	FCustomLinkTestEnvironment Environment;
	if (!Environment.Setup(*this, /*bUseSegmentLink*/ false))
	{
		return false;
	}

	Environment.TestClusterPathAcrossWall(*this, TEXT("BothWays point link"), /*bRightToLeft*/ false, /*bExpectedPath*/ true);
	Environment.TestClusterPathAcrossWall(*this, TEXT("BothWays point link"), /*bRightToLeft*/ true, /*bExpectedPath*/ true);

	return !HasAnyErrors();
}
#endif // WITH_NAVMESH_CLUSTER_LINKS

#if WITH_NAVMESH_SEGMENT_LINKS

//----------------------------------------------------------------------//
// Segment link
//----------------------------------------------------------------------//

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCustomLink_SegmentPathUsesLink,
	"System.Navigation.NavMesh.CustomLink.Segment.PathUsesLink",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCustomLink_SegmentPathUsesLink::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshCustomLinkTest;

	FCustomLinkTestEnvironment Environment;
	if (!Environment.Setup(*this, /*bUseSegmentLink*/ true))
	{
		return false;
	}

	// Paths crossing near both ends of the segments should go straight through the link, a point link at LinkY would add a detour.
	const double QueryYs[] = { LinkY - SegmentHalfWidth + 50., LinkY + SegmentHalfWidth - 50. };
	const double MaxPathLength = (QueryRightX - QueryLeftX) * 1.1;
	for (const double QueryY : QueryYs)
	{
		const FPathFindingResult Result = Environment.FindPathAcrossWall(QueryY);
		TestTrue(*FString::Printf(TEXT("Path across the wall at Y=%.0f should be complete"), QueryY), Environment.IsCompletePath(Result));
		if (Result.Path.IsValid())
		{
			const double PathLength = Result.Path->GetLength();
			TestTrue(*FString::Printf(TEXT("Path across the wall at Y=%.0f should not detour (length %.0f, max %.0f)"), QueryY, PathLength, MaxPathLength),
				PathLength <= MaxPathLength);
			TestTrue(*FString::Printf(TEXT("Path across the wall at Y=%.0f should contain the custom link id"), QueryY),
				Result.Path->ContainsCustomLink(Environment.Link->GetId()));
			TestTrue(*FString::Printf(TEXT("A path point should start the custom link at Y=%.0f"), QueryY),
				Environment.HasPathPointOnLink(*Result.Path));
		}
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCustomLink_SegmentIsCustomLink,
	"System.Navigation.NavMesh.CustomLink.Segment.IsCustomLink",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCustomLink_SegmentIsCustomLink::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshCustomLinkTest;

	FCustomLinkTestEnvironment Environment;
	if (!Environment.Setup(*this, /*bUseSegmentLink*/ true))
	{
		return false;
	}

	const FPathFindingResult Result = Environment.FindPathAcrossWall(LinkY);
	const FNavMeshPath* NavMeshPath = Result.Path.IsValid() ? Result.Path->CastPath<FNavMeshPath>() : nullptr;
	if (!TestNotNull(TEXT("Path across the wall should be a navmesh path"), NavMeshPath))
	{
		return false;
	}

	const bool bFoundLinkPoly = NavMeshPath->PathCorridor.ContainsByPredicate([&Environment](const NavNodeRef PolyRef)
		{
			return Environment.NavMesh->IsCustomLink(PolyRef) && Environment.NavMesh->GetNavLinkUserId(PolyRef) == Environment.Link->GetId();
		});
	TestTrue(TEXT("Path corridor should contain a segment link poly reporting the custom link id"), bFoundLinkPoly);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCustomLink_SegmentDisabled,
	"System.Navigation.NavMesh.CustomLink.Segment.Disabled",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCustomLink_SegmentDisabled::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshCustomLinkTest;

	FCustomLinkTestEnvironment Environment;
	if (!Environment.Setup(*this, /*bUseSegmentLink*/ true))
	{
		return false;
	}

	// Disabling the link switches it to the disabled area (null by default) without rebuilding the navmesh.
	Environment.Link->SetEnabled(false);
	TestFalse(TEXT("Path across the wall should not be complete when the link is disabled"),
		Environment.IsCompletePath(Environment.FindPathAcrossWall(LinkY)));

	Environment.Link->SetEnabled(true);
	TestTrue(TEXT("Path across the wall should be complete when the link is enabled again"),
		Environment.IsCompletePath(Environment.FindPathAcrossWall(LinkY)));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCustomLink_SegmentBounds,
	"System.Navigation.NavMesh.CustomLink.Segment.Bounds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCustomLink_SegmentBounds::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshCustomLinkTest;

	FCustomLinkTestEnvironment Environment;
	if (!Environment.Setup(*this, /*bUseSegmentLink*/ true))
	{
		return false;
	}

	const FBox LinkBounds = UNavigationSystemV1::ComputeCustomLinkBounds(*Environment.Link);
	TestTrue(TEXT("Custom link bounds should be valid"), LinkBounds.IsValid != 0);

	const FVector SegmentPoints[] =
	{
		Environment.Link->GetStartPoint(),
		Environment.Link->GetStartSegmentEndPoint(),
		Environment.Link->GetEndPoint(),
		Environment.Link->GetEndSegmentEndPoint(),
	};
	for (const FVector& SegmentPoint : SegmentPoints)
	{
		TestTrue(*FString::Printf(TEXT("Custom link bounds should contain %s"), *SegmentPoint.ToString()), LinkBounds.IsInsideOrOn(SegmentPoint));
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCustomLink_SegmentOneWay,
	"System.Navigation.NavMesh.CustomLink.Segment.OneWay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCustomLink_SegmentOneWay::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshCustomLinkTest;

	FCustomLinkTestEnvironment Environment;
	if (!Environment.Setup(*this, /*bUseSegmentLink*/ true))
	{
		return false;
	}

	struct FDirectionCase
	{
		ENavLinkDirection::Type Direction;
		const TCHAR* Name;
		bool bLeftToRightAllowed;
	};
	const FDirectionCase DirectionCases[] =
	{
		{ ENavLinkDirection::LeftToRight, TEXT("LeftToRight"), true },
		{ ENavLinkDirection::RightToLeft, TEXT("RightToLeft"), false },
	};

	for (const FDirectionCase& DirectionCase : DirectionCases)
	{
		Environment.SetSegmentLinkDirectionAndRebuild(DirectionCase.Direction);

		const FPathFindingResult LeftToRightResult = Environment.FindPathAcrossWall(LinkY, /*bRightToLeft*/ false);
		const FPathFindingResult RightToLeftResult = Environment.FindPathAcrossWall(LinkY, /*bRightToLeft*/ true);
		const FPathFindingResult& AllowedResult = DirectionCase.bLeftToRightAllowed ? LeftToRightResult : RightToLeftResult;
		const FPathFindingResult& ForbiddenResult = DirectionCase.bLeftToRightAllowed ? RightToLeftResult : LeftToRightResult;

		TestTrue(*FString::Printf(TEXT("%s segment link: path in the link direction should be complete"), DirectionCase.Name),
			Environment.IsCompletePath(AllowedResult));
		if (AllowedResult.Path.IsValid())
		{
			TestTrue(*FString::Printf(TEXT("%s segment link: path in the link direction should contain the custom link id"), DirectionCase.Name),
				AllowedResult.Path->ContainsCustomLink(Environment.Link->GetId()));
		}

		TestFalse(*FString::Printf(TEXT("%s segment link: path against the link direction should not be complete"), DirectionCase.Name),
			Environment.IsCompletePath(ForbiddenResult));
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCustomLink_SegmentDirectionWithoutLinkProcessor,
	"System.Navigation.NavMesh.CustomLink.Segment.DirectionWithoutLinkProcessor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCustomLink_SegmentDirectionWithoutLinkProcessor::RunTest(const FString& Parameters)
{
	return UE::Navigation::NavMeshCustomLinkTest::TestLinkDirectionsWithoutLinkProcessor(*this, /*bUseSegmentLink*/ true);
}

#if WITH_NAVMESH_CLUSTER_LINKS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCustomLink_SegmentHierarchicalPath,
	"System.Navigation.NavMesh.CustomLink.Segment.HierarchicalPath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCustomLink_SegmentHierarchicalPath::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshCustomLinkTest;

	FCustomLinkTestEnvironment Environment;
	if (!Environment.Setup(*this, /*bUseSegmentLink*/ true))
	{
		return false;
	}

	Environment.TestClusterPathAcrossWall(*this, TEXT("BothWays segment link"), /*bRightToLeft*/ false, /*bExpectedPath*/ true);
	Environment.TestClusterPathAcrossWall(*this, TEXT("BothWays segment link"), /*bRightToLeft*/ true, /*bExpectedPath*/ true);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCustomLink_SegmentHierarchicalPathOneWay,
	"System.Navigation.NavMesh.CustomLink.Segment.HierarchicalPathOneWay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCustomLink_SegmentHierarchicalPathOneWay::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshCustomLinkTest;

	// Without the link processor, a RightToLeft segment link stays reversed (DT_OFFMESH_CON_REVERSED) instead of having its segments swapped.
	struct FDirectionCase
	{
		ENavLinkDirection::Type Direction;
		const TCHAR* Name;
		bool bLeftToRightAllowed;
	};
	const FDirectionCase DirectionCases[] =
	{
		{ ENavLinkDirection::LeftToRight, TEXT("LeftToRight segment link"), true },
		{ ENavLinkDirection::RightToLeft, TEXT("RightToLeft segment link"), false },
	};

	for (const FDirectionCase& DirectionCase : DirectionCases)
	{
		FCustomLinkTestEnvironment Environment;
		if (!Environment.SetupWithoutLinkProcessor(*this, /*bUseSegmentLink*/ true, DirectionCase.Direction))
		{
			return false;
		}

		Environment.TestClusterPathAcrossWall(*this, DirectionCase.Name, /*bRightToLeft*/ false, /*bExpectedPath*/ DirectionCase.bLeftToRightAllowed);
		Environment.TestClusterPathAcrossWall(*this, DirectionCase.Name, /*bRightToLeft*/ true, /*bExpectedPath*/ !DirectionCase.bLeftToRightAllowed);
	}

	return !HasAnyErrors();
}
#endif // WITH_NAVMESH_CLUSTER_LINKS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCustomLink_SegmentConnectedOnTileAdd,
	"System.Navigation.NavMesh.CustomLink.Segment.ConnectedOnTileAdd",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCustomLink_SegmentConnectedOnTileAdd::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshCustomLinkTest;

	FCustomLinkTestEnvironment Environment;
	if (!Environment.Setup(*this, /*bUseSegmentLink*/ true))
	{
		return false;
	}

	const int32 NumPartsBefore = Environment.GatherSegmentLinkParts().Num();

	// Remove the tiles under the segment link and add them back directly in Detour, without the navmesh generator.
	dtNavMesh* DetourMesh = Environment.NavMesh->GetRecastMesh();
	if (!TestNotNull(TEXT("Detour navmesh should exist"), DetourMesh))
	{
		return false;
	}

	for (const FIntPoint& LinkTile : Environment.GetSegmentLinkTiles())
	{
		const dtMeshTile* Tile = DetourMesh->getTileAt(LinkTile.X, LinkTile.Y, 0);
		if (!TestNotNull(*FString::Printf(TEXT("Navmesh tile (%d, %d) should exist"), LinkTile.X, LinkTile.Y), Tile))
		{
			return false;
		}

		const dtTileRef TileRef = DetourMesh->getTileRef(Tile);
		const int TileFlags = Tile->flags;
		unsigned char* TileData = nullptr;
		int TileDataSize = 0;
		TestTrue(*FString::Printf(TEXT("Navmesh tile (%d, %d) should be removed"), LinkTile.X, LinkTile.Y),
			dtStatusSucceed(DetourMesh->removeTile(TileRef, &TileData, &TileDataSize)));
		TestTrue(*FString::Printf(TEXT("Navmesh tile (%d, %d) should be added back"), LinkTile.X, LinkTile.Y),
			dtStatusSucceed(DetourMesh->addTile(TileData, TileDataSize, TileFlags, TileRef, nullptr)));
	}

	const TArray<FCustomLinkTestEnvironment::FSegmentLinkPart> Parts = Environment.GatherSegmentLinkParts();
	Environment.TestSegmentLinkParts(*this, Parts);
	TestEqual(TEXT("Segment link should have the same number of parts after adding the tiles back"), Parts.Num(), NumPartsBefore);

	const FPathFindingResult Result = Environment.FindPathAcrossWall(LinkY);
	TestTrue(TEXT("Path across the wall should be complete after adding the tiles back"), Environment.IsCompletePath(Result));
	if (Result.Path.IsValid())
	{
		TestTrue(TEXT("Path should contain the custom link id"), Result.Path->ContainsCustomLink(Environment.Link->GetId()));
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCustomLink_SegmentInsideTile,
	"System.Navigation.NavMesh.CustomLink.Segment.InsideTile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCustomLink_SegmentInsideTile::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshCustomLinkTest;

	FCustomLinkTestEnvironment Environment;
	if (!Environment.Setup(*this, /*bUseSegmentLink*/ true))
	{
		return false;
	}

	// The default layout is expected to fit in a single tile, the other segment link tests rely on it to cover this case.
	if (!TestEqual(TEXT("Segment link of the default layout should be inside a single navmesh tile"), Environment.GetSegmentLinkTiles().Num(), 1))
	{
		return false;
	}

	Environment.TestSegmentLinkParts(*this, Environment.GatherSegmentLinkParts());

	const FPathFindingResult Result = Environment.FindPathAcrossWall(LinkY);
	TestTrue(TEXT("Path across the wall should be complete"), Environment.IsCompletePath(Result));
	if (Result.Path.IsValid())
	{
		TestTrue(TEXT("Path should contain the custom link id"), Result.Path->ContainsCustomLink(Environment.Link->GetId()));
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCustomLink_SegmentSpansTileCorner,
	"System.Navigation.NavMesh.CustomLink.Segment.SpansTileCorner",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCustomLink_SegmentSpansTileCorner::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshCustomLinkTest;

	const FSegmentLinkTileBlockWarningCounter WarningCounter;
	FCustomLinkTestEnvironment Environment;
	Environment.Layout = MakeTileCornerLayout();
	if (!Environment.Setup(*this, /*bUseSegmentLink*/ true))
	{
		return false;
	}

	// Each segment crosses the tile border along X and the segments are on both sides of the border along Y.
	if (!TestEqual(TEXT("Segment link centered on the origin should span the 4 navmesh tiles of a 2x2 block"), Environment.GetSegmentLinkTiles().Num(), 4))
	{
		return false;
	}

	TestEqual(TEXT("No warning should be logged for a segment link inside a 2x2 tiles block"), WarningCounter.GetCount(), 0);

	// Each part must be created by a single tile, even if the 4 tiles store the segment link.
	Environment.TestSegmentLinkParts(*this, Environment.GatherSegmentLinkParts());

	// Paths crossing near both ends of the segments cross the link in each tile.
	const FLinkLayout& Layout = Environment.Layout;
	const double QueryYs[] = { Layout.LinkY - Layout.SegmentHalfWidth + 50., Layout.LinkY + Layout.SegmentHalfWidth - 50. };
	for (const double QueryY : QueryYs)
	{
		const FPathFindingResult Result = Environment.FindPathAcrossWall(QueryY);
		TestTrue(*FString::Printf(TEXT("Path across the wall at Y=%.0f should be complete"), QueryY), Environment.IsCompletePath(Result));
		if (Result.Path.IsValid())
		{
			TestTrue(*FString::Printf(TEXT("Path across the wall at Y=%.0f should contain the custom link id"), QueryY),
				Result.Path->ContainsCustomLink(Environment.Link->GetId()));
		}
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCustomLink_SegmentSpansTiles,
	"System.Navigation.NavMesh.CustomLink.Segment.SpansTiles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCustomLink_SegmentSpansTiles::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshCustomLinkTest;

	FCustomLinkTestEnvironment Environment;
	if (!Environment.Setup(*this, /*bUseSegmentLink*/ true))
	{
		return false;
	}

	const FSegmentLinkTileBlockWarningCounter WarningCounter;
	double MinY = 0., MaxY = 0.;
	if (!Environment.MoveSegmentLinkAcrossTileBorder(*this, MinY, MaxY))
	{
		return false;
	}

	TestEqual(TEXT("No warning should be logged for a segment link spanning 2 tiles"), WarningCounter.GetCount(), 0);

	// Each part must be created by a single tile, even if both tiles store the segment link.
	Environment.TestSegmentLinkParts(*this, Environment.GatherSegmentLinkParts());

	// Paths crossing near both ends of the segments cross the link in each tile.
	const double QueryYs[] = { MinY + 50., MaxY - 50. };
	for (const double QueryY : QueryYs)
	{
		const FPathFindingResult Result = Environment.FindPathAcrossWall(QueryY);
		TestTrue(*FString::Printf(TEXT("Path across the wall at Y=%.0f should be complete"), QueryY), Environment.IsCompletePath(Result));
		if (Result.Path.IsValid())
		{
			TestTrue(*FString::Printf(TEXT("Path across the wall at Y=%.0f should contain the custom link id"), QueryY),
				Result.Path->ContainsCustomLink(Environment.Link->GetId()));
		}
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCustomLink_SegmentSpansMoreThanTileBlock,
	"System.Navigation.NavMesh.CustomLink.Segment.SpansMoreThanTileBlock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCustomLink_SegmentSpansMoreThanTileBlock::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshCustomLinkTest;

	FCustomLinkTestEnvironment Environment;
	if (!Environment.Setup(*this, /*bUseSegmentLink*/ true))
	{
		return false;
	}

	// The segments cross the tile borders at Y = -TileSize and Y = 0, so the segment link spans 3 tiles along Y.
	const double TileSize = Environment.NavMesh->GetTileSizeUU();
	const double MinY = -1.45 * TileSize;
	const double MaxY = 0.45 * TileSize;
	if (!TestTrue(*FString::Printf(TEXT("Navmesh tile size (%.0f) should allow the segment link to span 3 tiles on the test floor"), TileSize),
		-MinY <= Environment.FloorHalfExtent.Y - 100.))
	{
		return false;
	}

	// The warning is expected, the counter checks how many times it is logged.
	AddExpectedMessagePlain(TEXT("spans more than 2x2 navmesh tiles"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);
	const FSegmentLinkTileBlockWarningCounter WarningCounter;

	const double LinkZ = Environment.FloorHalfExtent.Z + 10.;
	Environment.Link->SetSegmentLinkData(
		FVector(LinkLeftX, MinY, LinkZ), FVector(LinkLeftX, MaxY, LinkZ),
		FVector(LinkRightX, MinY, LinkZ), FVector(LinkRightX, MaxY, LinkZ),
		ENavLinkDirection::BothWays);

	// The tick applies the pending navigation octree update before rebuilding the navmesh.
	Environment.TickNavigationSystem();
	Environment.NavSys->Build();

	// The ends of the segments are 2 tiles apart, so the segments also cross the tile between them.
	int32 MinTileX = 0, MinTileY = 0, MaxTileX = 0, MaxTileY = 0;
	Environment.NavMesh->GetNavMeshTileXY(FVector(LinkLeftX, MinY, LinkZ), MinTileX, MinTileY);
	Environment.NavMesh->GetNavMeshTileXY(FVector(LinkLeftX, MaxY, LinkZ), MaxTileX, MaxTileY);
	if (!TestEqual(TEXT("Segment link should span 3 navmesh tiles along Y"), FMath::Abs(MaxTileY - MinTileY), 2))
	{
		return false;
	}

	// Logged at generation only by the tile storing the start of the left segment, not by each tile storing the segment link.
	TestEqual(TEXT("The segment link spanning more than 2x2 tiles should be reported once"), WarningCounter.GetCount(), 1);

	// The segment link is still connected in the 2x2 tiles block of its min corner.
	const double QueryY = MinY + 50.;
	const FPathFindingResult Result = Environment.FindPathAcrossWall(QueryY);
	TestTrue(*FString::Printf(TEXT("Path across the wall at Y=%.0f should be complete"), QueryY), Environment.IsCompletePath(Result));
	if (Result.Path.IsValid())
	{
		TestTrue(*FString::Printf(TEXT("Path across the wall at Y=%.0f should contain the custom link id"), QueryY),
			Result.Path->ContainsCustomLink(Environment.Link->GetId()));
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCustomLink_SegmentNeighborTileRebuilt,
	"System.Navigation.NavMesh.CustomLink.Segment.NeighborTileRebuilt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCustomLink_SegmentNeighborTileRebuilt::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshCustomLinkTest;

	FCustomLinkTestEnvironment Environment;
	if (!Environment.Setup(*this, /*bUseSegmentLink*/ true))
	{
		return false;
	}

	double MinY = 0., MaxY = 0.;
	if (!Environment.MoveSegmentLinkAcrossTileBorder(*this, MinY, MaxY))
	{
		return false;
	}

	const int32 NumPartsBefore = Environment.GatherSegmentLinkParts().Num();

	// Rebuild only the tile under one end of the segments, the other tile keeps its parts and must reconnect the ones linked to the rebuilt tile.
	int32 TileX = 0, TileY = 0;
	Environment.NavMesh->GetNavMeshTileXY(FVector(LinkRightX, MaxY, Environment.NavMeshOrigin.Z), TileX, TileY);
	Environment.NavMesh->RebuildTile({ FNavMeshDirtyTileElement{ FIntPoint(TileX, TileY), TNumericLimits<FVector::FReal>::Max(), ENavigationInvokerPriority::Default } });
	Environment.NavMesh->EnsureBuildCompletion();

	const TArray<FCustomLinkTestEnvironment::FSegmentLinkPart> Parts = Environment.GatherSegmentLinkParts();
	Environment.TestSegmentLinkParts(*this, Parts);
	TestEqual(TEXT("Segment link should have the same number of parts after rebuilding a tile"), Parts.Num(), NumPartsBefore);

	const double QueryYs[] = { MinY + 50., MaxY - 50. };
	for (const double QueryY : QueryYs)
	{
		const FPathFindingResult Result = Environment.FindPathAcrossWall(QueryY);
		TestTrue(*FString::Printf(TEXT("Path across the wall at Y=%.0f should be complete after rebuilding a tile"), QueryY), Environment.IsCompletePath(Result));
		if (Result.Path.IsValid())
		{
			TestTrue(*FString::Printf(TEXT("Path across the wall at Y=%.0f should contain the custom link id after rebuilding a tile"), QueryY),
				Result.Path->ContainsCustomLink(Environment.Link->GetId()));
		}
	}

	return !HasAnyErrors();
}

#endif // WITH_NAVMESH_SEGMENT_LINKS

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
