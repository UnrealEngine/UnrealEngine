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
#include "NavAreas/NavArea_Null.h"
#include "NavAreas/NavArea_Obstacle.h"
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

/** Area box under one segment of the link, splitting the ground polys crossed by the segment.
 *  The range is relative to the segment length, like the t values of the segment link parts. */
struct FSegmentAreaPatch
{
	bool bUnderSegmentB = false;
	double StartT = 0.;
	double EndT = 0.;
	TSubclassOf<UNavArea> AreaClass;
};

struct FCustomLinkTestEnvironment : UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment
{
	UNavLinkCustomComponent* Link = nullptr;
	bool bUseSegmentLink = false;

	/** Can be changed before Setup. */
	FLinkLayout Layout;

	/** Can be changed before Setup. */
	TArray<FSegmentAreaPatch> AreaPatches;

	/** Can be changed before Setup: the right segment of the segment link goes from MaxY to MinY instead of from MinY to MaxY. */
	bool bReverseSegmentB = false;

	bool Setup(FAutomationTestBase& Test, const bool bInUseSegmentLink)
	{
		bUseSegmentLink = bInUseSegmentLink;
		OnPreBuild = [this](FNavMeshTestEnvironment&, FAutomationTestBase& InTest)
		{
			return SpawnWall(InTest) && SpawnAreaPatches(InTest) && SpawnLink(InTest);
		};

		return FNavMeshTestEnvironment::Setup(Test);
	}

	/** Returns the Y coordinate of the segments of the layout at the given t. */
	double GetSegmentY(const double T) const
	{
		return Layout.LinkY - Layout.SegmentHalfWidth + T * 2. * Layout.SegmentHalfWidth;
	}

	bool SpawnAreaPatches(FAutomationTestBase& Test)
	{
		constexpr double PatchHalfSizeX = 50.;
		constexpr double PatchHalfHeight = 40.;
		for (int32 PatchIndex = 0; PatchIndex < AreaPatches.Num(); ++PatchIndex)
		{
			const FSegmentAreaPatch& Patch = AreaPatches[PatchIndex];
			AActor* PatchActor = World->SpawnActor<AActor>();
			if (!PatchActor)
			{
				Test.AddError(TEXT("Failed to spawn area patch actor"));
				return false;
			}

			const double MinY = GetSegmentY(Patch.StartT);
			const double MaxY = GetSegmentY(Patch.EndT);
			const double PatchX = Patch.bUnderSegmentB ? Layout.LinkRightX : Layout.LinkLeftX;
			UBoxComponent* PatchBox = NewObject<UBoxComponent>(PatchActor, *FString::Printf(TEXT("AreaPatch%d"), PatchIndex));
			PatchBox->SetBoxExtent(FVector(PatchHalfSizeX, (MaxY - MinY) * 0.5, PatchHalfHeight));
			PatchBox->SetWorldLocation(FVector(PatchX, (MinY + MaxY) * 0.5, FloorHalfExtent.Z));
			PatchBox->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
			PatchBox->bDynamicObstacle = true;
			PatchBox->SetAreaClassOverride(Patch.AreaClass);
			PatchBox->SetMobility(EComponentMobility::Static);
			PatchActor->SetRootComponent(PatchBox);
			PatchBox->RegisterComponent();
		}
		return true;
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
		const double RightStartY = bReverseSegmentB ? MaxY : MinY;
		const double RightEndY = bReverseSegmentB ? MinY : MaxY;
		Link->SetSegmentLinkData(
			FVector(Layout.LinkLeftX, MinY, LinkZ), FVector(Layout.LinkLeftX, MaxY, LinkZ),
			FVector(Layout.LinkRightX, RightStartY, LinkZ), FVector(Layout.LinkRightX, RightEndY, LinkZ),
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
	/** Connected part of the segment link, defined by its ranges on the left and right segments, relative to the segment lengths.
	 *  StartTB faces StartT: it is greater than EndTB when the right segment runs the other way. */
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

					// The vertices of a part are in contour order: start and end on the left segment, then end and start on the right segment.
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

					Parts.Add({ TileIndex, PartT[0], PartT[1], PartT[3], PartT[2] });
				}
			}
		}

		return Parts;
	}

	/** Ground polys crossed by the segments of the layout, sampled along the segments. */
	struct FSegmentPolyRuns
	{
		struct FRange
		{
			double StartT = 0.;
			double EndT = 0.;
		};

		/** Number of ranges of a single ground poly along segment A and along segment B. */
		int32 NumA = 0;
		int32 NumB = 0;
		/** First and last points of segment A and of segment B on the navmesh. */
		FRange ExtentA;
		FRange ExtentB;
		/** Ranges of a single ground poly on each segment, along both segments at the same t. */
		TArray<FRange> BothRanges;
		/** Part of the segments where both segments are on the navmesh at the same t. */
		double BothCoverage = 0.;
	};

	/** Returns the ground poly under the given point, or INVALID_NAVNODEREF. */
	NavNodeRef FindGroundPoly(const FVector& Point) const
	{
		const NavNodeRef PolyRef = NavMesh->FindNearestPoly(Point, FVector(1., 1., 100.));
		const dtNavMesh* DetourMesh = NavMesh->GetRecastMesh();
		const dtMeshTile* Tile = nullptr;
		const dtPoly* Poly = nullptr;
		if (PolyRef == INVALID_NAVNODEREF || !DetourMesh || dtStatusFailed(DetourMesh->getTileAndPolyByRef(PolyRef, &Tile, &Poly)))
		{
			return INVALID_NAVNODEREF;
		}
		return Poly->getType() == DT_POLYTYPE_GROUND ? PolyRef : INVALID_NAVNODEREF;
	}

	FSegmentPolyRuns SampleSegmentPolyRuns() const
	{
		constexpr int32 NumSamples = 400;
		const double LinkZ = FloorHalfExtent.Z + 10.;
		FSegmentPolyRuns Runs;
		NavNodeRef PrevA = INVALID_NAVNODEREF;
		NavNodeRef PrevB = INVALID_NAVNODEREF;
		bool bPrevBoth = false;
		int32 NumBothSamples = 0;
		for (int32 SampleIndex = 0; SampleIndex <= NumSamples; ++SampleIndex)
		{
			const double T = (double)SampleIndex / NumSamples;
			const double Y = GetSegmentY(T);
			const NavNodeRef PolyA = FindGroundPoly(FVector(Layout.LinkLeftX, Y, LinkZ));
			const NavNodeRef PolyB = FindGroundPoly(FVector(Layout.LinkRightX, Y, LinkZ));
			const bool bBoth = PolyA != INVALID_NAVNODEREF && PolyB != INVALID_NAVNODEREF;
			if (PolyA != INVALID_NAVNODEREF)
			{
				Runs.ExtentA.StartT = Runs.NumA == 0 ? T : Runs.ExtentA.StartT;
				Runs.ExtentA.EndT = T;
				Runs.NumA += PolyA != PrevA ? 1 : 0;
			}
			if (PolyB != INVALID_NAVNODEREF)
			{
				Runs.ExtentB.StartT = Runs.NumB == 0 ? T : Runs.ExtentB.StartT;
				Runs.ExtentB.EndT = T;
				Runs.NumB += PolyB != PrevB ? 1 : 0;
			}
			if (bBoth)
			{
				if (!bPrevBoth || PolyA != PrevA || PolyB != PrevB)
				{
					Runs.BothRanges.Add({ T, T });
				}
				Runs.BothRanges.Last().EndT = T;
				NumBothSamples++;
			}
			PrevA = PolyA;
			PrevB = PolyB;
			bPrevBoth = bBoth;
		}
		Runs.BothCoverage = (double)NumBothSamples / (NumSamples + 1);
		return Runs;
	}

	/** Tests that the segment link has connected parts and that no part overlaps another one on A or on B.
	 *  Each part has the same t range on A and B when bSameRangeOnBothSegments is set. Otherwise, all the parts map A to B with the same linear function,
	 *  which is the case when the segments are not on the navmesh over the same range or run in opposite directions. */
	void TestSegmentLinkParts(FAutomationTestBase& Test, const TArray<FSegmentLinkPart>& Parts, const bool bSameRangeOnBothSegments = true) const
	{
		constexpr double TTolerance = 0.01;
		Test.TestTrue(TEXT("Segment link should have connected parts"), Parts.Num() > 0);

		auto RangesOverlap = [](double StartA, double EndA, double StartB, double EndB)
			{
				return FMath::Min(StartA, EndA) < FMath::Max(StartB, EndB) - TTolerance && FMath::Min(StartB, EndB) < FMath::Max(StartA, EndA) - TTolerance;
			};

		// Linear function mapping A to B, from the longest part.
		double Slope = 1.;
		double Offset = 0.;
		if (!bSameRangeOnBothSegments && Parts.Num() > 0)
		{
			const FSegmentLinkPart* Longest = &Parts[0];
			for (const FSegmentLinkPart& Part : Parts)
			{
				Longest = (Part.EndT - Part.StartT > Longest->EndT - Longest->StartT) ? &Part : Longest;
			}
			const double LongestLength = Longest->EndT - Longest->StartT;
			Slope = LongestLength > UE_KINDA_SMALL_NUMBER ? (Longest->EndTB - Longest->StartTB) / LongestLength : 1.;
			Offset = Longest->StartTB - Slope * Longest->StartT;
		}

		for (int32 Index = 0; Index < Parts.Num(); ++Index)
		{
			const FSegmentLinkPart& Part = Parts[Index];
			Test.TestTrue(*FString::Printf(TEXT("Segment link part [%.3f, %.3f]-[%.3f, %.3f] (tile %d) should map A to B like the other parts (tB = %.3f + %.3f * tA)"),
				Part.StartT, Part.EndT, Part.StartTB, Part.EndTB, Part.TileIndex, Offset, Slope),
				FMath::Abs(Offset + Slope * Part.StartT - Part.StartTB) <= TTolerance && FMath::Abs(Offset + Slope * Part.EndT - Part.EndTB) <= TTolerance);

			for (int32 OtherIndex = Index + 1; OtherIndex < Parts.Num(); ++OtherIndex)
			{
				const FSegmentLinkPart& Other = Parts[OtherIndex];
				Test.TestFalse(*FString::Printf(TEXT("Segment link part [%.3f, %.3f]-[%.3f, %.3f] (tile %d) should not overlap part [%.3f, %.3f]-[%.3f, %.3f] (tile %d) on segment A"),
					Part.StartT, Part.EndT, Part.StartTB, Part.EndTB, Part.TileIndex, Other.StartT, Other.EndT, Other.StartTB, Other.EndTB, Other.TileIndex),
					RangesOverlap(Part.StartT, Part.EndT, Other.StartT, Other.EndT));
				Test.TestFalse(*FString::Printf(TEXT("Segment link part [%.3f, %.3f]-[%.3f, %.3f] (tile %d) should not overlap part [%.3f, %.3f]-[%.3f, %.3f] (tile %d) on segment B"),
					Part.StartT, Part.EndT, Part.StartTB, Part.EndTB, Part.TileIndex, Other.StartT, Other.EndT, Other.StartTB, Other.EndTB, Other.TileIndex),
					RangesOverlap(Part.StartTB, Part.EndTB, Other.StartTB, Other.EndTB));
			}
		}
	}

	/** Tests that each part starts and ends like a range of ground polys facing each other. Ranges are sampled, hence the tolerance. */
	static void TestSegmentLinkPartsMatchRanges(FAutomationTestBase& Test, const FSegmentPolyRuns& Runs, const TArray<FSegmentLinkPart>& Parts)
	{
		constexpr double TTolerance = 0.01;
		for (const FSegmentLinkPart& Part : Parts)
		{
			const bool bMatchesRange = Runs.BothRanges.ContainsByPredicate([&Part](const FSegmentPolyRuns::FRange& Range)
				{
					return FMath::Abs(Part.StartT - Range.StartT) <= TTolerance && FMath::Abs(Part.EndT - Range.EndT) <= TTolerance;
				});
			Test.TestTrue(*FString::Printf(TEXT("Segment link part [%.3f, %.3f] should match a range of ground polys facing each other"), Part.StartT, Part.EndT), bMatchesRange);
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

namespace UE::Navigation::NavMeshCustomLinkTest
{

using FSegmentPartsChecks = TFunctionRef<void(const FCustomLinkTestEnvironment&, const FCustomLinkTestEnvironment::FSegmentPolyRuns&,
	const TArray<FCustomLinkTestEnvironment::FSegmentLinkPart>&)>;

/** Builds the default segment link layout with the given area patches, then tests the parts of the segment link with the common checks and the given ones. */
bool TestSegmentLinkPartsWithPatches(FAutomationTestBase& Test, const TArray<FSegmentAreaPatch>& Patches, FSegmentPartsChecks Checks, const bool bReverseSegmentB = false)
{
	FCustomLinkTestEnvironment Environment;
	Environment.AreaPatches = Patches;
	Environment.bReverseSegmentB = bReverseSegmentB;
	if (!Environment.Setup(Test, /*bUseSegmentLink*/ true))
	{
		return false;
	}

	if (!Test.TestEqual(TEXT("Segment link of the default layout should be inside a single navmesh tile"), Environment.GetSegmentLinkTiles().Num(), 1))
	{
		return false;
	}

	const FCustomLinkTestEnvironment::FSegmentPolyRuns Runs = Environment.SampleSegmentPolyRuns();
	const TArray<FCustomLinkTestEnvironment::FSegmentLinkPart> Parts = Environment.GatherSegmentLinkParts();
	Test.AddInfo(FString::Printf(TEXT("Ground poly ranges: %d on A, %d on B, %d on both. %d parts."), Runs.NumA, Runs.NumB, Runs.BothRanges.Num(), Parts.Num()));

	// Parts have the same range on both segments when the segments run the same way and are on the navmesh over the same range.
	constexpr double ExtentTolerance = 0.01;
	const bool bSameRangeOnBothSegments = !bReverseSegmentB
		&& FMath::Abs(Runs.ExtentA.StartT - Runs.ExtentB.StartT) <= ExtentTolerance && FMath::Abs(Runs.ExtentA.EndT - Runs.ExtentB.EndT) <= ExtentTolerance;
	Environment.TestSegmentLinkParts(Test, Parts, bSameRangeOnBothSegments);
	Checks(Environment, Runs, Parts);
	return !Test.HasAnyErrors();
}

/** Tests that the parts match the ground polys facing each other on both segments, when they fit in the parts of a segment link. */
void TestSegmentLinkPartsMatchPolys(FAutomationTestBase& Test, const FCustomLinkTestEnvironment::FSegmentPolyRuns& Runs,
	const TArray<FCustomLinkTestEnvironment::FSegmentLinkPart>& Parts)
{
	const int32 NumBoth = Runs.BothRanges.Num();
	if (!Test.TestTrue(*FString::Printf(TEXT("Ground poly ranges facing each other (%d) should fit in the parts of a segment link (%d)"), NumBoth, DT_MAX_OFFMESH_SEGMENT_PARTS),
		NumBoth <= DT_MAX_OFFMESH_SEGMENT_PARTS))
	{
		return;
	}

	// Parts don't overlap, so matching parts and ranges one to one means that each range has its part.
	Test.TestEqual(TEXT("Segment link should have one part per range of ground polys facing each other"), Parts.Num(), NumBoth);
	FCustomLinkTestEnvironment::TestSegmentLinkPartsMatchRanges(Test, Runs, Parts);
}

/** Tests that a path across the wall at the given Y is complete and goes through the segment link. */
void TestPathAcrossWallUsesLink(FAutomationTestBase& Test, const FCustomLinkTestEnvironment& Environment, const double QueryY)
{
	const FPathFindingResult Result = Environment.FindPathAcrossWall(QueryY);
	Test.TestTrue(*FString::Printf(TEXT("Path across the wall at Y=%.0f should be complete"), QueryY), Environment.IsCompletePath(Result));
	if (Result.Path.IsValid())
	{
		Test.TestTrue(*FString::Printf(TEXT("Path across the wall at Y=%.0f should contain the custom link id"), QueryY), Result.Path->ContainsCustomLink(Environment.Link->GetId()));
	}
}

} // namespace UE::Navigation::NavMeshCustomLinkTest

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCustomLink_SegmentPartsSplitSegmentB,
	"System.Navigation.NavMesh.CustomLink.Segment.PartsSplitSegmentB",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCustomLink_SegmentPartsSplitSegmentB::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshCustomLinkTest;

	// Segment B crosses more ground polys than segment A: each part must only cover the range of A facing its poly on B.
	const TArray<FSegmentAreaPatch> Patches = { { /*bUnderSegmentB*/ true, 0.5, 1.2, UNavArea_Obstacle::StaticClass() } };
	return TestSegmentLinkPartsWithPatches(*this, Patches, [this](const FCustomLinkTestEnvironment&, const FCustomLinkTestEnvironment::FSegmentPolyRuns& Runs,
		const TArray<FCustomLinkTestEnvironment::FSegmentLinkPart>& Parts)
		{
			TestTrue(*FString::Printf(TEXT("Segment B should cross more ground polys (%d) than segment A (%d)"), Runs.NumB, Runs.NumA), Runs.NumB > Runs.NumA);
			TestSegmentLinkPartsMatchPolys(*this, Runs, Parts);
		});
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCustomLink_SegmentPartsShiftedSplits,
	"System.Navigation.NavMesh.CustomLink.Segment.PartsShiftedSplits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCustomLink_SegmentPartsShiftedSplits::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshCustomLinkTest;

	// Segments A and B are split at different t: parts must be cut at the splits of both segments.
	const TArray<FSegmentAreaPatch> Patches =
	{
		{ /*bUnderSegmentB*/ false, -0.2, 0.35, UNavArea_Obstacle::StaticClass() },
		{ /*bUnderSegmentB*/ true, 0.65, 1.2, UNavArea_Obstacle::StaticClass() },
	};
	return TestSegmentLinkPartsWithPatches(*this, Patches, [this](const FCustomLinkTestEnvironment&, const FCustomLinkTestEnvironment::FSegmentPolyRuns& Runs,
		const TArray<FCustomLinkTestEnvironment::FSegmentLinkPart>& Parts)
		{
			TestTrue(*FString::Printf(TEXT("Segments should be split at different t (ranges: %d on A, %d on B, %d on both)"), Runs.NumA, Runs.NumB, Runs.BothRanges.Num()),
				Runs.NumA >= 2 && Runs.NumB >= 2 && Runs.BothRanges.Num() > FMath::Max(Runs.NumA, Runs.NumB));
			TestSegmentLinkPartsMatchPolys(*this, Runs, Parts);
		});
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCustomLink_SegmentPartsAboveMax,
	"System.Navigation.NavMesh.CustomLink.Segment.PartsAboveMax",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCustomLink_SegmentPartsAboveMax::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshCustomLinkTest;

	// More ground polys face each other than the parts of a segment link: only the longest parts are kept.
	// Area patches grow by the agent radius: small patches alternate under A and B so that their splits don't merge.
	const TArray<FSegmentAreaPatch> Patches =
	{
		{ /*bUnderSegmentB*/ false, 0.09, 0.11, UNavArea_Obstacle::StaticClass() },
		{ /*bUnderSegmentB*/ true, 0.26, 0.28, UNavArea_Obstacle::StaticClass() },
		{ /*bUnderSegmentB*/ false, 0.42, 0.44, UNavArea_Obstacle::StaticClass() },
		{ /*bUnderSegmentB*/ true, 0.59, 0.61, UNavArea_Obstacle::StaticClass() },
		{ /*bUnderSegmentB*/ false, 0.76, 0.78, UNavArea_Obstacle::StaticClass() },
		{ /*bUnderSegmentB*/ true, 0.92, 0.94, UNavArea_Obstacle::StaticClass() },
	};
	return TestSegmentLinkPartsWithPatches(*this, Patches, [this](const FCustomLinkTestEnvironment&, const FCustomLinkTestEnvironment::FSegmentPolyRuns& Runs,
		const TArray<FCustomLinkTestEnvironment::FSegmentLinkPart>& Parts)
		{
			if (!TestTrue(*FString::Printf(TEXT("Ground poly ranges facing each other (%d) should be more than the parts of a segment link (%d)"), Runs.BothRanges.Num(), DT_MAX_OFFMESH_SEGMENT_PARTS),
				Runs.BothRanges.Num() > DT_MAX_OFFMESH_SEGMENT_PARTS))
			{
				return;
			}
			TestEqual(TEXT("Segment link should keep the max number of parts"), Parts.Num(), DT_MAX_OFFMESH_SEGMENT_PARTS);
			FCustomLinkTestEnvironment::TestSegmentLinkPartsMatchRanges(*this, Runs, Parts);

			// Kept parts are at least as long as the shortest of the longest ranges.
			TArray<double> RangeLengths;
			for (const FCustomLinkTestEnvironment::FSegmentPolyRuns::FRange& Range : Runs.BothRanges)
			{
				RangeLengths.Add(Range.EndT - Range.StartT);
			}
			RangeLengths.Sort([](double A, double B)
				{
					return A > B;
				});
			const double MinKeptLength = RangeLengths[DT_MAX_OFFMESH_SEGMENT_PARTS - 1];
			for (const FCustomLinkTestEnvironment::FSegmentLinkPart& Part : Parts)
			{
				TestTrue(*FString::Printf(TEXT("Segment link part [%.3f, %.3f] should be one of the longest ranges (at least %.3f long)"), Part.StartT, Part.EndT, MinKeptLength),
					Part.EndT - Part.StartT >= MinKeptLength - 0.01);
			}
		});
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCustomLink_SegmentPartsHoleUnderSegmentB,
	"System.Navigation.NavMesh.CustomLink.Segment.PartsHoleUnderSegmentB",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCustomLink_SegmentPartsHoleUnderSegmentB::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshCustomLinkTest;

	// A hole under segment B faces ground on segment A: no part may cover the hole.
	const double HoleStartT = 0.4;
	const double HoleEndT = 0.6;
	const TArray<FSegmentAreaPatch> Patches = { { /*bUnderSegmentB*/ true, HoleStartT, HoleEndT, UNavArea_Null::StaticClass() } };
	return TestSegmentLinkPartsWithPatches(*this, Patches, [this, HoleStartT, HoleEndT](const FCustomLinkTestEnvironment&, const FCustomLinkTestEnvironment::FSegmentPolyRuns& Runs,
		const TArray<FCustomLinkTestEnvironment::FSegmentLinkPart>& Parts)
		{
			TestTrue(*FString::Printf(TEXT("Segment B should have a hole (both segments on the navmesh on %.3f of their length)"), Runs.BothCoverage), Runs.BothCoverage < 0.9);
			TestSegmentLinkPartsMatchPolys(*this, Runs, Parts);

			// The hole can grow with the navmesh generation, its middle is always a hole.
			const double InnerStartT = HoleStartT + 0.05;
			const double InnerEndT = HoleEndT - 0.05;
			for (const FCustomLinkTestEnvironment::FSegmentLinkPart& Part : Parts)
			{
				TestFalse(*FString::Printf(TEXT("Segment link part [%.3f, %.3f]-[%.3f, %.3f] should not cover the hole [%.3f, %.3f] on segment A"),
					Part.StartT, Part.EndT, Part.StartTB, Part.EndTB, InnerStartT, InnerEndT), Part.StartT < InnerEndT && InnerStartT < Part.EndT);
				TestFalse(*FString::Printf(TEXT("Segment link part [%.3f, %.3f]-[%.3f, %.3f] should not cover the hole [%.3f, %.3f] on segment B"),
					Part.StartT, Part.EndT, Part.StartTB, Part.EndTB, InnerStartT, InnerEndT), Part.StartTB < InnerEndT && InnerStartT < Part.EndTB);
			}
		});
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCustomLink_SegmentPartsStaggeredLedges,
	"System.Navigation.NavMesh.CustomLink.Segment.PartsStaggeredLedges",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCustomLink_SegmentPartsStaggeredLedges::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshCustomLinkTest;

	// Segment A is on the navmesh only at its start and segment B only at its end: the parts map the navmesh range of A onto the navmesh range of B.
	const TArray<FSegmentAreaPatch> Patches =
	{
		{ /*bUnderSegmentB*/ false, 0.5, 1.2, UNavArea_Null::StaticClass() },
		{ /*bUnderSegmentB*/ true, -0.2, 0.5, UNavArea_Null::StaticClass() },
	};
	return TestSegmentLinkPartsWithPatches(*this, Patches, [this](const FCustomLinkTestEnvironment& Environment, const FCustomLinkTestEnvironment::FSegmentPolyRuns& Runs,
		const TArray<FCustomLinkTestEnvironment::FSegmentLinkPart>& Parts)
		{
			if (!TestTrue(*FString::Printf(TEXT("Segments should not be on the navmesh at the same t (A on [%.3f, %.3f], B on [%.3f, %.3f])"),
				Runs.ExtentA.StartT, Runs.ExtentA.EndT, Runs.ExtentB.StartT, Runs.ExtentB.EndT), Runs.BothRanges.IsEmpty() && Runs.ExtentA.EndT < Runs.ExtentB.StartT))
			{
				return;
			}

			// Parts cover the navmesh range of both segments. Extents are sampled, hence the tolerance.
			constexpr double TTolerance = 0.01;
			double MinTA = 1., MaxTA = 0., MinTB = 1., MaxTB = 0.;
			for (const FCustomLinkTestEnvironment::FSegmentLinkPart& Part : Parts)
			{
				MinTA = FMath::Min(MinTA, Part.StartT);
				MaxTA = FMath::Max(MaxTA, Part.EndT);
				MinTB = FMath::Min(MinTB, FMath::Min(Part.StartTB, Part.EndTB));
				MaxTB = FMath::Max(MaxTB, FMath::Max(Part.StartTB, Part.EndTB));
			}
			TestTrue(*FString::Printf(TEXT("Parts should cover segment A where it is on the navmesh (parts [%.3f, %.3f], navmesh [%.3f, %.3f])"), MinTA, MaxTA, Runs.ExtentA.StartT, Runs.ExtentA.EndT),
				FMath::Abs(MinTA - Runs.ExtentA.StartT) <= TTolerance && FMath::Abs(MaxTA - Runs.ExtentA.EndT) <= TTolerance);
			TestTrue(*FString::Printf(TEXT("Parts should cover segment B where it is on the navmesh (parts [%.3f, %.3f], navmesh [%.3f, %.3f])"), MinTB, MaxTB, Runs.ExtentB.StartT, Runs.ExtentB.EndT),
				FMath::Abs(MinTB - Runs.ExtentB.StartT) <= TTolerance && FMath::Abs(MaxTB - Runs.ExtentB.EndT) <= TTolerance);

			TestPathAcrossWallUsesLink(*this, Environment, Environment.Layout.LinkY);
		});
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCustomLink_SegmentPartsReversedSegmentB,
	"System.Navigation.NavMesh.CustomLink.Segment.PartsReversedSegmentB",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCustomLink_SegmentPartsReversedSegmentB::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshCustomLinkTest;

	// Segment B runs the other way: the start of A faces the end of B, so parts link the polys facing each other without crossing.
	const TArray<FSegmentAreaPatch> Patches = { { /*bUnderSegmentB*/ true, 0.5, 1.2, UNavArea_Obstacle::StaticClass() } };
	return TestSegmentLinkPartsWithPatches(*this, Patches, [this](const FCustomLinkTestEnvironment& Environment, const FCustomLinkTestEnvironment::FSegmentPolyRuns& Runs,
		const TArray<FCustomLinkTestEnvironment::FSegmentLinkPart>& Parts)
		{
			TestSegmentLinkPartsMatchPolys(*this, Runs, Parts);

			// t on segment B goes from the end of the layout to its start.
			constexpr double TTolerance = 0.01;
			for (const FCustomLinkTestEnvironment::FSegmentLinkPart& Part : Parts)
			{
				TestTrue(*FString::Printf(TEXT("Segment link part [%.3f, %.3f]-[%.3f, %.3f] should link the points of A and B facing each other"), Part.StartT, Part.EndT, Part.StartTB, Part.EndTB),
					FMath::Abs(Part.StartTB - (1. - Part.StartT)) <= TTolerance && FMath::Abs(Part.EndTB - (1. - Part.EndT)) <= TTolerance);
			}

			const double QueryYs[] = { Environment.GetSegmentY(0.25), Environment.GetSegmentY(0.75) };
			for (const double QueryY : QueryYs)
			{
				TestPathAcrossWallUsesLink(*this, Environment, QueryY);
			}
		}, /*bReverseSegmentB*/ true);
}

#endif // WITH_NAVMESH_SEGMENT_LINKS

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
