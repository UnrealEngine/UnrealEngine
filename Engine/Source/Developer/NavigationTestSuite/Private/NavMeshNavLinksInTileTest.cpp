// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavMeshTestWorld.h"
#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "ActorFactories/ActorFactory.h"
#include "Builders/CubeBuilder.h"
#include "Components/BoxComponent.h"
#include "Detour/DetourNavMesh.h"
#include "Engine/CollisionProfile.h"
#include "Engine/World.h"
#include "NavLinkCustomComponent.h"
#include "NavMesh/NavMeshBoundsVolume.h"

namespace UE::Navigation::NavMeshNavLinksInTileTest
{

// Row of the test floor away from the default test obstacles for any X, links are placed along it.
constexpr double LinkRowY = -1750.;
constexpr double SegmentHalfWidth = 100.;

// The tests expect the navmesh tile grid to start at the world origin with tiles of about 1000 units (1024 in Fortnite),
// the positions below are then in 3 consecutive tiles of the link row, named after the world X range they cover.
// The tile X coordinates decrease when the world X increases (Recast X axis is flipped). Each test checks the tiles it relies on.
constexpr double TileMinus1X = -300.;
constexpr double Tile0X = 300.;
constexpr double Tile0NearBorderX = 700.;
constexpr double Tile1NearBorderX = 1300.;
constexpr double Tile1X = 1500.;
constexpr double Tile1FarX = 1700.;

struct FNavLinksInTileTestEnvironment : UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment
{
	bool Setup(FAutomationTestBase& Test, TFunction<bool(FNavLinksInTileTestEnvironment&, FAutomationTestBase&)> SpawnTestActors)
	{
		OnPreBuild = [this, SpawnTestActors](FNavMeshTestEnvironment&, FAutomationTestBase& InTest)
		{
			return SpawnTestActors(*this, InTest);
		};

		return FNavMeshTestEnvironment::Setup(Test);
	}

	double GetFloorLinkZ() const
	{
		return FloorHalfExtent.Z + 10.;
	}

	UNavLinkCustomComponent* SpawnPointLink(FAutomationTestBase& Test, const FVector& Start, const FVector& End, const ENavLinkDirection::Type Direction = ENavLinkDirection::BothWays) const
	{
		AActor* LinkActor = World->SpawnActor<AActor>();
		if (!LinkActor)
		{
			Test.AddError(TEXT("Failed to spawn link actor"));
			return nullptr;
		}

		UNavLinkCustomComponent* Link = NewObject<UNavLinkCustomComponent>(LinkActor);
		Link->SetLinkData(Start, End, Direction);
		Link->RegisterComponent();
		return Link;
	}

#if WITH_NAVMESH_SEGMENT_LINKS
	/** Spawns a segment link from a left segment at LeftX to a right segment at RightX, both along Y around LinkRowY. */
	UNavLinkCustomComponent* SpawnSegmentLink(FAutomationTestBase& Test, const double LeftX, const double RightX) const
	{
		AActor* LinkActor = World->SpawnActor<AActor>();
		if (!LinkActor)
		{
			Test.AddError(TEXT("Failed to spawn link actor"));
			return nullptr;
		}

		const double LinkZ = GetFloorLinkZ();
		UNavLinkCustomComponent* Link = NewObject<UNavLinkCustomComponent>(LinkActor);
		Link->SetSegmentLinkData(
			FVector(LeftX, LinkRowY - SegmentHalfWidth, LinkZ), FVector(LeftX, LinkRowY + SegmentHalfWidth, LinkZ),
			FVector(RightX, LinkRowY - SegmentHalfWidth, LinkZ), FVector(RightX, LinkRowY + SegmentHalfWidth, LinkZ),
			ENavLinkDirection::BothWays);
		Link->RegisterComponent();
		return Link;
	}
#endif // WITH_NAVMESH_SEGMENT_LINKS

	bool SpawnBox(FAutomationTestBase& Test, const FVector& Center, const FVector& HalfExtent) const
	{
		AActor* BoxActor = World->SpawnActor<AActor>();
		if (!BoxActor)
		{
			Test.AddError(TEXT("Failed to spawn box actor"));
			return false;
		}

		UBoxComponent* Box = NewObject<UBoxComponent>(BoxActor);
		Box->SetBoxExtent(HalfExtent);
		Box->SetWorldLocation(Center);
		Box->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
		Box->SetMobility(EComponentMobility::Static);
		BoxActor->SetRootComponent(Box);
		Box->RegisterComponent();
		return true;
	}

	/** Spawns an additional navmesh bounds volume, the default one is only 400 units high. */
	bool SpawnExtraNavMeshBounds(FAutomationTestBase& Test, const FVector& Center, const FVector& Size) const
	{
		ANavMeshBoundsVolume* BoundsVolume = World->SpawnActor<ANavMeshBoundsVolume>(Center, FRotator::ZeroRotator);
		if (!BoundsVolume)
		{
			Test.AddError(TEXT("Failed to spawn navmesh bounds volume"));
			return false;
		}

		UCubeBuilder* CubeBuilder = NewObject<UCubeBuilder>();
		CubeBuilder->X = static_cast<float>(Size.X);
		CubeBuilder->Y = static_cast<float>(Size.Y);
		CubeBuilder->Z = static_cast<float>(Size.Z);
		UActorFactory::CreateBrushForVolumeActor(BoundsVolume, CubeBuilder);
		return true;
	}

	/** Returns the tile coordinates of the point. */
	FIntPoint GetTileCoord(const FVector& Point) const
	{
		int32 TileX = 0, TileY = 0;
		NavMesh->GetNavMeshTileXY(Point, TileX, TileY);
		return FIntPoint(TileX, TileY);
	}

	/** Returns true if both points are in the same tile row and DistanceInTiles tiles away from each other. */
	bool AreTilesAlongRow(const FVector& PointA, const FVector& PointB, const int32 DistanceInTiles) const
	{
		const FIntPoint CoordA = GetTileCoord(PointA);
		const FIntPoint CoordB = GetTileCoord(PointB);
		return CoordA.Y == CoordB.Y && FMath::Abs(CoordA.X - CoordB.X) == DistanceInTiles;
	}

	/** Returns the tile layer under the point: the tile of the navmesh poly the point projects on,
	 *  or the tile layer which height bounds are the closest to the point when it does not project on the navmesh.
	 *  Tile columns can have several layers (e.g. the top of the default test obstacles). */
	FNavTileRef GetTileRefAt(const FVector& Point) const
	{
		const dtNavMesh* DetourMesh = NavMesh->GetRecastMesh();
		if (!DetourMesh)
		{
			return FNavTileRef();
		}

		FNavLocation ProjectedPoint;
		if (NavMesh->ProjectPoint(Point, ProjectedPoint, FVector(10., 10., 50.)) && ProjectedPoint.NodeRef != INVALID_NAVNODEREF)
		{
			const dtMeshTile* Tile = nullptr;
			const dtPoly* Poly = nullptr;
			DetourMesh->getTileAndPolyByRefUnsafe(static_cast<dtPolyRef>(ProjectedPoint.NodeRef), &Tile, &Poly);
			return FNavTileRef(DetourMesh->getTileRef(Tile));
		}

		const FIntPoint TileCoord = GetTileCoord(Point);
		TArray<FNavTileRef> TileRefs;
		NavMesh->GetNavMeshTilesAt(TileCoord.X, TileCoord.Y, TileRefs);

		FNavTileRef BestTileRef;
		double BestDistance = TNumericLimits<double>::Max();
		for (const FNavTileRef TileRef : TileRefs)
		{
			const FBox TileBounds = NavMesh->GetNavMeshTileBounds(TileRef);
			const double Distance = Point.Z < TileBounds.Min.Z ? TileBounds.Min.Z - Point.Z : FMath::Max(0., Point.Z - TileBounds.Max.Z);
			if (Distance < BestDistance)
			{
				BestDistance = Distance;
				BestTileRef = TileRef;
			}
		}
		return BestTileRef;
	}

	/** Describes a poly ref with its tile coordinates, tile layer and poly index, for the test messages. */
	FString DescribePolyRef(const NavNodeRef PolyRef) const
	{
		const dtNavMesh* DetourMesh = NavMesh->GetRecastMesh();
		if (!DetourMesh)
		{
			return FString::Printf(TEXT("%llu"), uint64(PolyRef));
		}

		unsigned int Salt = 0, TileIndex = 0, PolyIndex = 0;
		DetourMesh->decodePolyId(static_cast<dtPolyRef>(PolyRef), Salt, TileIndex, PolyIndex);
		const dtMeshTile* Tile = DetourMesh->getTile(static_cast<int>(TileIndex));
		if (!Tile || !Tile->header)
		{
			return FString::Printf(TEXT("%llu (tile %u, poly %u)"), uint64(PolyRef), TileIndex, PolyIndex);
		}

		return FString::Printf(TEXT("%llu (tile %u at %d,%d layer %d, poly %u)"),
			uint64(PolyRef), TileIndex, Tile->header->x, Tile->header->y, Tile->header->layer, PolyIndex);
	}

	/** Calls GetNavLinksInTile, tests its return value and keeps the polys of the given link. */
	TArray<FNavPoly> GetLinkPolysInTile(FAutomationTestBase& Test, const FNavTileRef TileRef, const bool bIncludeLinksFromNeighborTiles, const UNavLinkCustomComponent& Link) const
	{
		TArray<FNavPoly> Polys;
		const bool bAddedPolys = NavMesh->GetNavLinksInTile(TileRef, Polys, bIncludeLinksFromNeighborTiles);
		Test.TestEqual(TEXT("GetNavLinksInTile should return true only when it adds link polys"), bAddedPolys, Polys.Num() > 0);
		return Polys.FilterByPredicate([this, &Link](const FNavPoly& Poly)
			{
				return NavMesh->GetNavLinkUserId(Poly.Ref) == Link.GetId();
			});
	}

	/** Returns the average of the vertices of the poly, the expected center of the link polys. */
	FVector ComputePolyCenter(const NavNodeRef PolyRef) const
	{
		TArray<FVector> Verts;
		if (!NavMesh->GetPolyVerts(PolyRef, Verts) || Verts.Num() == 0)
		{
			return FNavigationSystem::InvalidLocation;
		}

		FVector Sum = FVector::ZeroVector;
		for (const FVector& Vert : Verts)
		{
			Sum += Vert;
		}
		return Sum / Verts.Num();
	}

	/** Tests that the polys are unique and that their center is the average of their vertices. */
	void TestLinkPolys(FAutomationTestBase& Test, const TArray<FNavPoly>& Polys, const TCHAR* Context) const
	{
		TSet<NavNodeRef> UniqueRefs;
		for (const FNavPoly& Poly : Polys)
		{
			bool bAlreadyInSet = false;
			UniqueRefs.Add(Poly.Ref, &bAlreadyInSet);
			Test.TestFalse(*FString::Printf(TEXT("%s: link poly %llu should be returned once"), Context, uint64(Poly.Ref)), bAlreadyInSet);

			const FVector ExpectedCenter = ComputePolyCenter(Poly.Ref);
			Test.TestTrue(*FString::Printf(TEXT("%s: link poly %s center %s should be the average of its vertices %s"),
				Context, *DescribePolyRef(Poly.Ref), *Poly.Center.ToString(), *ExpectedCenter.ToString()),
				Poly.Center.Equals(ExpectedCenter, 1.));
		}
	}

	/** Tests that both arrays contain the same polys with the same centers, in any order. */
	void TestSameLinkPolys(FAutomationTestBase& Test, const TArray<FNavPoly>& Polys, const TArray<FNavPoly>& ExpectedPolys, const TCHAR* Context) const
	{
		Test.TestEqual(*FString::Printf(TEXT("%s: number of link polys"), Context), Polys.Num(), ExpectedPolys.Num());

		FString ReturnedRefs;
		for (const FNavPoly& Poly : Polys)
		{
			ReturnedRefs += FString::Printf(TEXT("%s%s"), ReturnedRefs.IsEmpty() ? TEXT("") : TEXT(", "), *DescribePolyRef(Poly.Ref));
		}

		for (const FNavPoly& ExpectedPoly : ExpectedPolys)
		{
			const FNavPoly* Poly = Polys.FindByPredicate([&ExpectedPoly](const FNavPoly& Candidate) { return Candidate.Ref == ExpectedPoly.Ref; });
			if (Test.TestNotNull(*FString::Printf(TEXT("%s: link poly %s should be returned (returned: [%s])"), Context, *DescribePolyRef(ExpectedPoly.Ref), *ReturnedRefs), Poly))
			{
				Test.TestTrue(*FString::Printf(TEXT("%s: link poly %s center %s should be the same as %s"),
					Context, *DescribePolyRef(ExpectedPoly.Ref), *Poly->Center.ToString(), *ExpectedPoly.Center.ToString()),
					Poly->Center.Equals(ExpectedPoly.Center, 1.));
			}
		}
	}

#if WITH_NAVMESH_SEGMENT_LINKS
	/** Counts the parts of the segment link stored in the tile, unused parts (no vertices) excluded. */
	int32 CountSegmentLinkPartsInTile(const FNavTileRef TileRef, const UNavLinkCustomComponent& Link) const
	{
		const dtNavMesh* DetourMesh = NavMesh->GetRecastMesh();
		const dtMeshTile* Tile = DetourMesh ? DetourMesh->getTileByRef(static_cast<dtTileRef>(TileRef)) : nullptr;
		if (!Tile || !Tile->header)
		{
			return 0;
		}

		int32 NumParts = 0;
		for (int32 SegIndex = 0; SegIndex < Tile->header->offMeshSegConCount; ++SegIndex)
		{
			if (Tile->offMeshSeg[SegIndex].userId != Link.GetId().GetId())
			{
				continue;
			}

			for (int32 PartIndex = 0; PartIndex < DT_MAX_OFFMESH_SEGMENT_PARTS; ++PartIndex)
			{
				const dtPoly& Poly = Tile->polys[Tile->header->offMeshSegPolyBase + SegIndex * DT_MAX_OFFMESH_SEGMENT_PARTS + PartIndex];
				if (Poly.vertCount > 0)
				{
					++NumParts;
				}
			}
		}
		return NumParts;
	}
#endif // WITH_NAVMESH_SEGMENT_LINKS
};

} // namespace UE::Navigation::NavMeshNavLinksInTileTest

//----------------------------------------------------------------------//
// Invalid tiles and tiles without links
//----------------------------------------------------------------------//

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshNavLinksInTile_NoLinks,
	"System.Navigation.NavMesh.NavLinksInTile.NoLinks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshNavLinksInTile_NoLinks::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshNavLinksInTileTest;

	FNavLinksInTileTestEnvironment Environment;
	if (!Environment.Setup(*this, [](FNavLinksInTileTestEnvironment&, FAutomationTestBase&) { return true; }))
	{
		return false;
	}

	TArray<FNavPoly> Polys;
	TestFalse(TEXT("Invalid tile ref should return false"), Environment.NavMesh->GetNavLinksInTile(FNavTileRef(), Polys, /*bIncludeLinksFromNeighborTiles*/ true));

	const dtNavMesh* DetourMesh = Environment.NavMesh->GetRecastMesh();
	if (TestNotNull(TEXT("Detour navmesh should exist"), DetourMesh))
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		TestFalse(TEXT("Deprecated version: negative tile index should return false"),
			Environment.NavMesh->GetNavLinksInTile(-1, Polys, /*bIncludeLinksFromNeighborTiles*/ true));
		TestFalse(TEXT("Deprecated version: tile index past the max tiles should return false"),
			Environment.NavMesh->GetNavLinksInTile(DetourMesh->getMaxTiles(), Polys, /*bIncludeLinksFromNeighborTiles*/ true));
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	const FNavTileRef TileRef = Environment.GetTileRefAt(Environment.NavMeshOrigin);
	if (TestTrue(TEXT("Navmesh should have a tile at the origin"), TileRef.IsValid()))
	{
		TestFalse(TEXT("Tile without links should return false"), Environment.NavMesh->GetNavLinksInTile(TileRef, Polys, /*bIncludeLinksFromNeighborTiles*/ true));
	}

	TestEqual(TEXT("No link poly should be returned"), Polys.Num(), 0);

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// Point links
//----------------------------------------------------------------------//

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshNavLinksInTile_LocalPointLink,
	"System.Navigation.NavMesh.NavLinksInTile.LocalPointLink",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshNavLinksInTile_LocalPointLink::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshNavLinksInTileTest;

	UNavLinkCustomComponent* Link = nullptr;
	FNavLinksInTileTestEnvironment Environment;
	const bool bSetup = Environment.Setup(*this, [&Link](FNavLinksInTileTestEnvironment& InEnvironment, FAutomationTestBase& InTest)
		{
			const double LinkZ = InEnvironment.GetFloorLinkZ();
			Link = InEnvironment.SpawnPointLink(InTest, FVector(Tile1NearBorderX, LinkRowY, LinkZ), FVector(Tile1FarX, LinkRowY, LinkZ));
			return Link != nullptr;
		});
	if (!bSetup)
	{
		return false;
	}

	const FNavTileRef TileRef = Environment.GetTileRefAt(Link->GetStartPoint());
	if (!TestTrue(TEXT("Both ends of the link should be in the same tile"), Environment.GetTileRefAt(Link->GetEndPoint()) == TileRef))
	{
		return false;
	}

	// The center is computed from the link poly, not from the ground polys of the tile.
	const TArray<FNavPoly> LinkPolys = Environment.GetLinkPolysInTile(*this, TileRef, /*bIncludeLinksFromNeighborTiles*/ false, *Link);
	TestEqual(TEXT("The link should be returned once by its tile"), LinkPolys.Num(), 1);
	Environment.TestLinkPolys(*this, LinkPolys, TEXT("Local point link"));

	if (LinkPolys.Num() > 0)
	{
		const FVector LinkMiddle = (Link->GetStartPoint() + Link->GetEndPoint()) * 0.5;
		TestTrue(*FString::Printf(TEXT("Link poly center %s should be close to the middle of the link %s"), *LinkPolys[0].Center.ToString(), *LinkMiddle.ToString()),
			FVector::Dist2D(LinkPolys[0].Center, LinkMiddle) < 50.);
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshNavLinksInTile_NeighborPointLink,
	"System.Navigation.NavMesh.NavLinksInTile.NeighborPointLink",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshNavLinksInTile_NeighborPointLink::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshNavLinksInTileTest;

	UNavLinkCustomComponent* Link = nullptr;
	FNavLinksInTileTestEnvironment Environment;
	const bool bSetup = Environment.Setup(*this, [&Link](FNavLinksInTileTestEnvironment& InEnvironment, FAutomationTestBase& InTest)
		{
			const double LinkZ = InEnvironment.GetFloorLinkZ();
			Link = InEnvironment.SpawnPointLink(InTest, FVector(Tile0NearBorderX, LinkRowY, LinkZ), FVector(Tile1NearBorderX, LinkRowY, LinkZ));
			return Link != nullptr;
		});
	if (!bSetup)
	{
		return false;
	}

	if (!TestTrue(TEXT("The link should land in the tile next to its start tile"), Environment.AreTilesAlongRow(Link->GetStartPoint(), Link->GetEndPoint(), 1)))
	{
		return false;
	}

	const FNavTileRef StartTileRef = Environment.GetTileRefAt(Link->GetStartPoint());
	const FNavTileRef EndTileRef = Environment.GetTileRefAt(Link->GetEndPoint());

	const TArray<FNavPoly> StartTilePolys = Environment.GetLinkPolysInTile(*this, StartTileRef, /*bIncludeLinksFromNeighborTiles*/ false, *Link);
	TestEqual(TEXT("The link should be returned once by its start tile"), StartTilePolys.Num(), 1);
	Environment.TestLinkPolys(*this, StartTilePolys, TEXT("Start tile"));

	TestEqual(TEXT("The landing tile should not return the link without the neighbor tiles"),
		Environment.GetLinkPolysInTile(*this, EndTileRef, /*bIncludeLinksFromNeighborTiles*/ false, *Link).Num(), 0);

	// The link poly and its center must be the same whether it is returned by the tile storing it or by the tile it lands on.
	const TArray<FNavPoly> EndTilePolys = Environment.GetLinkPolysInTile(*this, EndTileRef, /*bIncludeLinksFromNeighborTiles*/ true, *Link);
	Environment.TestSameLinkPolys(*this, EndTilePolys, StartTilePolys, TEXT("Landing tile with neighbor tiles"));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshNavLinksInTile_NeighborPointLinkLandingFarther,
	"System.Navigation.NavMesh.NavLinksInTile.NeighborPointLinkLandingFarther",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshNavLinksInTile_NeighborPointLinkLandingFarther::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshNavLinksInTileTest;

	UNavLinkCustomComponent* Link = nullptr;
	FNavLinksInTileTestEnvironment Environment;
	const bool bSetup = Environment.Setup(*this, [&Link](FNavLinksInTileTestEnvironment& InEnvironment, FAutomationTestBase& InTest)
		{
			const double LinkZ = InEnvironment.GetFloorLinkZ();
			Link = InEnvironment.SpawnPointLink(InTest, FVector(TileMinus1X, LinkRowY, LinkZ), FVector(Tile1X, LinkRowY, LinkZ));
			return Link != nullptr;
		});
	if (!bSetup)
	{
		return false;
	}

	if (!TestTrue(TEXT("The link should land two tiles away from its start tile"), Environment.AreTilesAlongRow(Link->GetStartPoint(), Link->GetEndPoint(), 2)))
	{
		return false;
	}

	const FVector MiddleTilePoint(Tile0X, LinkRowY, Link->GetStartPoint().Z);
	if (!TestTrue(TEXT("The middle tile should be between the start and landing tiles"),
		Environment.AreTilesAlongRow(Link->GetStartPoint(), MiddleTilePoint, 1) && Environment.AreTilesAlongRow(Link->GetEndPoint(), MiddleTilePoint, 1)))
	{
		return false;
	}

	TestEqual(TEXT("The link should be returned once by its start tile"),
		Environment.GetLinkPolysInTile(*this, Environment.GetTileRefAt(Link->GetStartPoint()), /*bIncludeLinksFromNeighborTiles*/ false, *Link).Num(), 1);

	// The link lands in the same direction as the middle tile but does not land on it.
	TestEqual(TEXT("The middle tile should not return the link, it does not land on it"),
		Environment.GetLinkPolysInTile(*this, Environment.GetTileRefAt(MiddleTilePoint), /*bIncludeLinksFromNeighborTiles*/ true, *Link).Num(), 0);

	// Off-mesh links are only connected to the tiles next to their start tile.
	TestEqual(TEXT("The landing tile should not return the link, it is not connected to it"),
		Environment.GetLinkPolysInTile(*this, Environment.GetTileRefAt(Link->GetEndPoint()), /*bIncludeLinksFromNeighborTiles*/ true, *Link).Num(), 0);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshNavLinksInTile_NeighborPointLinkNotConnected,
	"System.Navigation.NavMesh.NavLinksInTile.NeighborPointLinkNotConnected",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshNavLinksInTile_NeighborPointLinkNotConnected::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshNavLinksInTileTest;

	UNavLinkCustomComponent* Link = nullptr;
	FNavLinksInTileTestEnvironment Environment;
	const bool bSetup = Environment.Setup(*this, [&Link](FNavLinksInTileTestEnvironment& InEnvironment, FAutomationTestBase& InTest)
		{
			// The link lands in the air, far above the snap height of the floor: there is no navmesh around its end to connect to.
			const double LinkZ = InEnvironment.GetFloorLinkZ();
			Link = InEnvironment.SpawnPointLink(InTest, FVector(Tile0NearBorderX, LinkRowY, LinkZ), FVector(Tile1X, LinkRowY, LinkZ + 150.));
			return Link != nullptr;
		});
	if (!bSetup)
	{
		return false;
	}

	if (!TestTrue(TEXT("The link should land in the tile next to its start tile"), Environment.AreTilesAlongRow(Link->GetStartPoint(), Link->GetEndPoint(), 1)))
	{
		return false;
	}

	const TArray<FNavPoly> StartTilePolys = Environment.GetLinkPolysInTile(*this, Environment.GetTileRefAt(Link->GetStartPoint()), /*bIncludeLinksFromNeighborTiles*/ false, *Link);
	TestEqual(TEXT("The link should be returned once by its start tile"), StartTilePolys.Num(), 1);

	// The end of the link is in the air, the floor layer of the landing tile is found from the floor point under it.
	const FVector LandingFloorPoint(Tile1X, LinkRowY, Environment.GetFloorLinkZ());
	const TArray<FNavPoly> LandingTilePolys = Environment.GetLinkPolysInTile(*this, Environment.GetTileRefAt(LandingFloorPoint), /*bIncludeLinksFromNeighborTiles*/ true, *Link);
	if (!TestEqual(TEXT("The landing tile should not return the link, its end is not connected"), LandingTilePolys.Num(), 0) && StartTilePolys.Num() > 0)
	{
		// The landing vertex of a link is moved on the navmesh when it connects, show where it connected.
		TArray<FVector> LinkVerts;
		Environment.NavMesh->GetPolyVerts(StartTilePolys[0].Ref, LinkVerts);
		AddInfo(FString::Printf(TEXT("Link poly %s vertices: %s"), *Environment.DescribePolyRef(StartTilePolys[0].Ref),
			*FString::JoinBy(LinkVerts, TEXT(", "), [](const FVector& Vert) { return Vert.ToString(); })));
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshNavLinksInTile_NeighborPointLinkOneWay,
	"System.Navigation.NavMesh.NavLinksInTile.NeighborPointLinkOneWay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshNavLinksInTile_NeighborPointLinkOneWay::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshNavLinksInTileTest;

	UNavLinkCustomComponent* LeftToRightLink = nullptr;
	UNavLinkCustomComponent* RightToLeftLink = nullptr;
	FNavLinksInTileTestEnvironment Environment;
	const bool bSetup = Environment.Setup(*this, [&LeftToRightLink, &RightToLeftLink](FNavLinksInTileTestEnvironment& InEnvironment, FAutomationTestBase& InTest)
		{
			const double LinkZ = InEnvironment.GetFloorLinkZ();
			LeftToRightLink = InEnvironment.SpawnPointLink(InTest, FVector(Tile0NearBorderX, LinkRowY - 100., LinkZ), FVector(Tile1NearBorderX, LinkRowY - 100., LinkZ), ENavLinkDirection::LeftToRight);
			RightToLeftLink = InEnvironment.SpawnPointLink(InTest, FVector(Tile0NearBorderX, LinkRowY + 100., LinkZ), FVector(Tile1NearBorderX, LinkRowY + 100., LinkZ), ENavLinkDirection::RightToLeft);
			return LeftToRightLink != nullptr && RightToLeftLink != nullptr;
		});
	if (!bSetup)
	{
		return false;
	}

	// RightToLeft links are swapped by the navigation link processor (DefaultNavLinkProcessorImpl):
	// they are stored in the tile of their right point and land on the tile of their left point.
	struct FDirectionCase
	{
		const UNavLinkCustomComponent* Link;
		const TCHAR* Name;
		bool bStoredInLeftTile;
	};
	const FDirectionCase DirectionCases[] =
	{
		{ LeftToRightLink, TEXT("LeftToRight"), true },
		{ RightToLeftLink, TEXT("RightToLeft"), false },
	};

	for (const FDirectionCase& DirectionCase : DirectionCases)
	{
		const UNavLinkCustomComponent& Link = *DirectionCase.Link;
		if (!TestTrue(*FString::Printf(TEXT("%s link should land in the tile next to the tile storing it"), DirectionCase.Name),
			Environment.AreTilesAlongRow(Link.GetStartPoint(), Link.GetEndPoint(), 1)))
		{
			return false;
		}

		const FVector StoringPoint = DirectionCase.bStoredInLeftTile ? Link.GetStartPoint() : Link.GetEndPoint();
		const FVector LandingPoint = DirectionCase.bStoredInLeftTile ? Link.GetEndPoint() : Link.GetStartPoint();

		const TArray<FNavPoly> StoringTilePolys = Environment.GetLinkPolysInTile(*this, Environment.GetTileRefAt(StoringPoint), /*bIncludeLinksFromNeighborTiles*/ false, Link);
		TestEqual(*FString::Printf(TEXT("%s link should be returned once by the tile storing it"), DirectionCase.Name), StoringTilePolys.Num(), 1);

		// One-way links are connected to the tile they land on in both directions, a link poly is only traversed in its direction.
		const TArray<FNavPoly> LandingTilePolys = Environment.GetLinkPolysInTile(*this, Environment.GetTileRefAt(LandingPoint), /*bIncludeLinksFromNeighborTiles*/ true, Link);
		Environment.TestSameLinkPolys(*this, LandingTilePolys, StoringTilePolys, *FString::Printf(TEXT("%s link, landing tile with neighbor tiles"), DirectionCase.Name));
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshNavLinksInTile_LocalAndNeighborLinks,
	"System.Navigation.NavMesh.NavLinksInTile.LocalAndNeighborLinks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshNavLinksInTile_LocalAndNeighborLinks::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshNavLinksInTileTest;

	UNavLinkCustomComponent* LocalLink = nullptr;
	UNavLinkCustomComponent* NeighborLink = nullptr;
	FNavLinksInTileTestEnvironment Environment;
	const bool bSetup = Environment.Setup(*this, [&LocalLink, &NeighborLink](FNavLinksInTileTestEnvironment& InEnvironment, FAutomationTestBase& InTest)
		{
			const double LinkZ = InEnvironment.GetFloorLinkZ();
			LocalLink = InEnvironment.SpawnPointLink(InTest, FVector(Tile1X, LinkRowY - 100., LinkZ), FVector(Tile1FarX, LinkRowY - 100., LinkZ));
			NeighborLink = InEnvironment.SpawnPointLink(InTest, FVector(Tile0NearBorderX, LinkRowY + 100., LinkZ), FVector(Tile1NearBorderX, LinkRowY + 100., LinkZ));
			return LocalLink != nullptr && NeighborLink != nullptr;
		});
	if (!bSetup)
	{
		return false;
	}

	const FNavTileRef TileRef = Environment.GetTileRefAt(LocalLink->GetStartPoint());
	const FNavTileRef NeighborTileRef = Environment.GetTileRefAt(NeighborLink->GetStartPoint());
	if (!TestTrue(TEXT("The local link should be inside the tile the neighbor link lands on"),
		Environment.GetTileRefAt(LocalLink->GetEndPoint()) == TileRef && Environment.GetTileRefAt(NeighborLink->GetEndPoint()) == TileRef && NeighborTileRef != TileRef))
	{
		return false;
	}

	// Both the local link and the link from the neighbor tile are returned, each once.
	const TArray<FNavPoly> LocalLinkPolys = Environment.GetLinkPolysInTile(*this, TileRef, /*bIncludeLinksFromNeighborTiles*/ true, *LocalLink);
	TestEqual(TEXT("The local link should be returned once with the neighbor tiles"), LocalLinkPolys.Num(), 1);
	Environment.TestLinkPolys(*this, LocalLinkPolys, TEXT("Local link"));

	const TArray<FNavPoly> NeighborLinkPolys = Environment.GetLinkPolysInTile(*this, TileRef, /*bIncludeLinksFromNeighborTiles*/ true, *NeighborLink);
	TestEqual(TEXT("The link from the neighbor tile should be returned once"), NeighborLinkPolys.Num(), 1);
	Environment.TestLinkPolys(*this, NeighborLinkPolys, TEXT("Link from the neighbor tile"));

	// The tile storing a link is connected to it too, it must still be returned once with the neighbor tiles.
	TestEqual(TEXT("The tile storing the neighbor link should return it once with the neighbor tiles"),
		Environment.GetLinkPolysInTile(*this, NeighborTileRef, /*bIncludeLinksFromNeighborTiles*/ true, *NeighborLink).Num(), 1);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshNavLinksInTile_DeprecatedTileIndex,
	"System.Navigation.NavMesh.NavLinksInTile.DeprecatedTileIndex",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshNavLinksInTile_DeprecatedTileIndex::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshNavLinksInTileTest;

	UNavLinkCustomComponent* LocalLink = nullptr;
	UNavLinkCustomComponent* NeighborLink = nullptr;
	FNavLinksInTileTestEnvironment Environment;
	const bool bSetup = Environment.Setup(*this, [&LocalLink, &NeighborLink](FNavLinksInTileTestEnvironment& InEnvironment, FAutomationTestBase& InTest)
		{
			const double LinkZ = InEnvironment.GetFloorLinkZ();
			LocalLink = InEnvironment.SpawnPointLink(InTest, FVector(Tile1X, LinkRowY - 100., LinkZ), FVector(Tile1FarX, LinkRowY - 100., LinkZ));
			NeighborLink = InEnvironment.SpawnPointLink(InTest, FVector(Tile0NearBorderX, LinkRowY + 100., LinkZ), FVector(Tile1NearBorderX, LinkRowY + 100., LinkZ));
			return LocalLink != nullptr && NeighborLink != nullptr;
		});
	if (!bSetup)
	{
		return false;
	}

	const dtNavMesh* DetourMesh = Environment.NavMesh->GetRecastMesh();
	const FNavTileRef TileRef = Environment.GetTileRefAt(LocalLink->GetStartPoint());
	if (!TestNotNull(TEXT("Detour navmesh should exist"), DetourMesh) || !TestTrue(TEXT("The local link should have a tile"), TileRef.IsValid()))
	{
		return false;
	}

	// The deprecated version taking a tile index must return the same link polys as the version taking a tile ref.
	const int32 TileIndex = static_cast<int32>(DetourMesh->decodePolyIdTile(static_cast<dtPolyRef>(static_cast<uint64>(TileRef))));
	for (const bool bIncludeLinksFromNeighborTiles : { false, true })
	{
		TArray<FNavPoly> RefPolys;
		TestTrue(TEXT("Version taking a tile ref should return link polys"), Environment.NavMesh->GetNavLinksInTile(TileRef, RefPolys, bIncludeLinksFromNeighborTiles));

		TArray<FNavPoly> IndexPolys;
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		TestTrue(TEXT("Deprecated version taking a tile index should return link polys"), Environment.NavMesh->GetNavLinksInTile(TileIndex, IndexPolys, bIncludeLinksFromNeighborTiles));
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		Environment.TestSameLinkPolys(*this, IndexPolys, RefPolys,
			bIncludeLinksFromNeighborTiles ? TEXT("Deprecated version with neighbor tiles") : TEXT("Deprecated version without neighbor tiles"));
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshNavLinksInTile_OtherLayerPointLink,
	"System.Navigation.NavMesh.NavLinksInTile.OtherLayerPointLink",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshNavLinksInTile_OtherLayerPointLink::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshNavLinksInTileTest;

	// A platform above the floor creates a second tile layer in the same tile column, the link goes from the floor to the platform.
	const FVector PlatformCenter(-1500., -1500., 0.);
	const FVector PlatformHalfExtent(250., 250., 20.);
	const double PlatformHeight = 300.;

	UNavLinkCustomComponent* Link = nullptr;
	FNavLinksInTileTestEnvironment Environment;
	const bool bSetup = Environment.Setup(*this, [&](FNavLinksInTileTestEnvironment& InEnvironment, FAutomationTestBase& InTest)
		{
			const double PlatformZ = InEnvironment.FloorHalfExtent.Z + PlatformHeight;
			if (!InEnvironment.SpawnBox(InTest, FVector(PlatformCenter.X, PlatformCenter.Y, PlatformZ), PlatformHalfExtent))
			{
				return false;
			}

			// The default navmesh bounds do not reach the top of the platform.
			if (!InEnvironment.SpawnExtraNavMeshBounds(InTest, FVector(PlatformCenter.X, PlatformCenter.Y, PlatformZ), FVector(1000., 1000., 800.)))
			{
				return false;
			}

			const FVector Start(PlatformCenter.X - PlatformHalfExtent.X - 100., PlatformCenter.Y, InEnvironment.GetFloorLinkZ());
			const FVector End(PlatformCenter.X, PlatformCenter.Y, PlatformZ + PlatformHalfExtent.Z + 10.);
			Link = InEnvironment.SpawnPointLink(InTest, Start, End);
			return Link != nullptr;
		});
	if (!bSetup)
	{
		return false;
	}

	if (!TestTrue(TEXT("Both ends of the link should be in the same tile column"), Environment.GetTileCoord(Link->GetEndPoint()) == Environment.GetTileCoord(Link->GetStartPoint())))
	{
		return false;
	}

	const FNavTileRef FloorTileRef = Environment.GetTileRefAt(Link->GetStartPoint());
	const FNavTileRef PlatformTileRef = Environment.GetTileRefAt(Link->GetEndPoint());
	if (!TestTrue(TEXT("The platform should be in another tile layer than the floor"), PlatformTileRef != FloorTileRef))
	{
		return false;
	}

	const TArray<FNavPoly> FloorTilePolys = Environment.GetLinkPolysInTile(*this, FloorTileRef, /*bIncludeLinksFromNeighborTiles*/ false, *Link);
	TestEqual(TEXT("The link should be returned once by the floor tile storing it"), FloorTilePolys.Num(), 1);
	Environment.TestLinkPolys(*this, FloorTilePolys, TEXT("Floor tile"));

	TestEqual(TEXT("The platform tile should not return the link without the neighbor tiles"),
		Environment.GetLinkPolysInTile(*this, PlatformTileRef, /*bIncludeLinksFromNeighborTiles*/ false, *Link).Num(), 0);

	// The other layers of the same tile column are neighbor tiles too.
	const TArray<FNavPoly> PlatformTilePolys = Environment.GetLinkPolysInTile(*this, PlatformTileRef, /*bIncludeLinksFromNeighborTiles*/ true, *Link);
	Environment.TestSameLinkPolys(*this, PlatformTilePolys, FloorTilePolys, TEXT("Platform tile with neighbor tiles"));

	return !HasAnyErrors();
}

#if WITH_NAVMESH_SEGMENT_LINKS

//----------------------------------------------------------------------//
// Segment links
//----------------------------------------------------------------------//

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshNavLinksInTile_LocalSegmentLink,
	"System.Navigation.NavMesh.NavLinksInTile.LocalSegmentLink",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshNavLinksInTile_LocalSegmentLink::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshNavLinksInTileTest;

	UNavLinkCustomComponent* Link = nullptr;
	FNavLinksInTileTestEnvironment Environment;
	const bool bSetup = Environment.Setup(*this, [&Link](FNavLinksInTileTestEnvironment& InEnvironment, FAutomationTestBase& InTest)
		{
			Link = InEnvironment.SpawnSegmentLink(InTest, Tile1NearBorderX, Tile1FarX);
			return Link != nullptr;
		});
	if (!bSetup)
	{
		return false;
	}

	const FNavTileRef TileRef = Environment.GetTileRefAt(Link->GetStartPoint());
	const FNavTileRef OtherPointTiles[] =
	{
		Environment.GetTileRefAt(Link->GetStartSegmentEndPoint()),
		Environment.GetTileRefAt(Link->GetEndPoint()),
		Environment.GetTileRefAt(Link->GetEndSegmentEndPoint()),
	};
	for (const FNavTileRef OtherPointTile : OtherPointTiles)
	{
		if (!TestTrue(TEXT("All the points of the segment link should be in the same tile"), OtherPointTile == TileRef))
		{
			return false;
		}
	}

	const int32 NumParts = Environment.CountSegmentLinkPartsInTile(TileRef, *Link);
	if (!TestTrue(TEXT("The segment link should have parts"), NumParts > 0))
	{
		return false;
	}

	const TArray<FNavPoly> LinkPolys = Environment.GetLinkPolysInTile(*this, TileRef, /*bIncludeLinksFromNeighborTiles*/ false, *Link);
	TestEqual(TEXT("Each part of the segment link should be returned by its tile"), LinkPolys.Num(), NumParts);
	Environment.TestLinkPolys(*this, LinkPolys, TEXT("Local segment link"));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshNavLinksInTile_NeighborSegmentLink,
	"System.Navigation.NavMesh.NavLinksInTile.NeighborSegmentLink",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshNavLinksInTile_NeighborSegmentLink::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshNavLinksInTileTest;

	UNavLinkCustomComponent* Link = nullptr;
	FNavLinksInTileTestEnvironment Environment;
	const bool bSetup = Environment.Setup(*this, [&Link](FNavLinksInTileTestEnvironment& InEnvironment, FAutomationTestBase& InTest)
		{
			Link = InEnvironment.SpawnSegmentLink(InTest, Tile0NearBorderX, Tile1NearBorderX);
			return Link != nullptr;
		});
	if (!bSetup)
	{
		return false;
	}

	if (!TestTrue(TEXT("The right segment should be in the tile next to the tile of the left segment"), Environment.AreTilesAlongRow(Link->GetStartPoint(), Link->GetEndPoint(), 1)))
	{
		return false;
	}

	const FNavTileRef StartTileRef = Environment.GetTileRefAt(Link->GetStartPoint());
	const FNavTileRef EndTileRef = Environment.GetTileRefAt(Link->GetEndPoint());

	const int32 NumParts = Environment.CountSegmentLinkPartsInTile(StartTileRef, *Link);
	const int32 NumEndTileParts = Environment.CountSegmentLinkPartsInTile(EndTileRef, *Link);
	AddInfo(FString::Printf(TEXT("Segment link parts: %d in the start tile (%llu), %d in the landing tile (%llu)"),
		NumParts, static_cast<uint64>(StartTileRef), NumEndTileParts, static_cast<uint64>(EndTileRef)));
	if (!TestTrue(TEXT("The segment link should have parts"), NumParts + NumEndTileParts > 0))
	{
		return false;
	}

	// The left segment is in the start tile, which owns all the parts (the tile of the first intersection on the left segment).
	TestEqual(TEXT("The landing tile should not own parts of the segment link"), NumEndTileParts, 0);

	const TArray<FNavPoly> StartTilePolys = Environment.GetLinkPolysInTile(*this, StartTileRef, /*bIncludeLinksFromNeighborTiles*/ false, *Link);
	TestEqual(TEXT("Each part of the segment link should be returned by its start tile"), StartTilePolys.Num(), NumParts);
	Environment.TestLinkPolys(*this, StartTilePolys, TEXT("Start tile"));

	TestEqual(TEXT("The landing tile should not return the parts without the neighbor tiles"),
		Environment.GetLinkPolysInTile(*this, EndTileRef, /*bIncludeLinksFromNeighborTiles*/ false, *Link).Num(), 0);

	const TArray<FNavPoly> EndTilePolys = Environment.GetLinkPolysInTile(*this, EndTileRef, /*bIncludeLinksFromNeighborTiles*/ true, *Link);
	Environment.TestSameLinkPolys(*this, EndTilePolys, StartTilePolys, TEXT("Landing tile with neighbor tiles"));

	return !HasAnyErrors();
}

#endif // WITH_NAVMESH_SEGMENT_LINKS

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
