// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavMeshTestWorld.h"
#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "AI/Navigation/NavigationTypes.h"
#include "Detour/DetourNavMesh.h"
#include "Detour/DetourNavMeshQuery.h"
#include "Engine/World.h"
#include "NavLinkCustomComponent.h"
#include "NavMesh/RecastHelpers.h"
#include "NavMesh/RecastNavMesh.h"

namespace UE::Navigation::NavMeshPolyEdgesTest
{

// Links cross the first tile border along X, at this distance on each side: ground polys don't span tiles, so the two ends of a link are
// always on different ground polys, whatever the navmesh settings. Links are placed along these rows of the test floor, away from the default test obstacles.
constexpr double LinkDistanceFromTileBorder = 300.;
constexpr double PointLinkY = -1450.;
constexpr double SegmentLinkRowY = -1730.;
constexpr double SegmentLinkRowSpacing = 130.;
// The left segment is shorter than the right one, so that the edges of the two sides can't be mistaken for each other.
constexpr double LeftSegmentHalfWidth = 50.;
constexpr double RightSegmentHalfWidth = 80.;
constexpr double PositionTolerance = 0.01;

struct FPolyEdgesTestEnvironment : UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment
{
	UNavLinkCustomComponent* PointLink = nullptr;
	/** Link from a short segment at the near X to a long segment at the far X, and from a short segment at the far X to a long segment at the near X. */
	UNavLinkCustomComponent* NearToFarSegmentLink = nullptr;
	UNavLinkCustomComponent* FarToNearSegmentLink = nullptr;
	dtNavMeshQuery* NavQuery = nullptr;
	/** Tile size used to place the links, the navmesh doesn't exist yet when they are spawned. */
	double LinkTileSizeUU = 0.;
	double LinkNearX = 0.;
	double LinkFarX = 0.;

	~FPolyEdgesTestEnvironment()
	{
		dtFreeNavMeshQuery(NavQuery);
	}

	bool Setup(FAutomationTestBase& Test)
	{
		// The test environment always uses ARecastNavMesh as the navigation data class.
		LinkTileSizeUU = GetDefault<ARecastNavMesh>()->GetTileSizeUU();
		LinkNearX = LinkTileSizeUU - LinkDistanceFromTileBorder;
		LinkFarX = LinkTileSizeUU + LinkDistanceFromTileBorder;

		OnPreBuild = [this](FNavMeshTestEnvironment&, FAutomationTestBase& InTest)
		{
			PointLink = SpawnLink(InTest);
			if (!PointLink)
			{
				return false;
			}
			PointLink->SetLinkData(FVector(LinkNearX, PointLinkY, GetLinkZ()), FVector(LinkFarX, PointLinkY, GetLinkZ()), ENavLinkDirection::BothWays);
			PointLink->RegisterComponent();

#if WITH_NAVMESH_SEGMENT_LINKS
			NearToFarSegmentLink = SpawnSegmentLink(InTest, LinkNearX, LinkFarX, SegmentLinkRowY - SegmentLinkRowSpacing);
			FarToNearSegmentLink = SpawnSegmentLink(InTest, LinkFarX, LinkNearX, SegmentLinkRowY + SegmentLinkRowSpacing);
			if (!NearToFarSegmentLink || !FarToNearSegmentLink)
			{
				return false;
			}
#endif // WITH_NAVMESH_SEGMENT_LINKS
			return true;
		};

		if (!FNavMeshTestEnvironment::Setup(Test))
		{
			return false;
		}

		if (!Test.TestEqual(TEXT("Links should be placed with the tile size of the test navmesh"), NavMesh->GetTileSizeUU(), static_cast<float>(LinkTileSizeUU)))
		{
			return false;
		}

		NavQuery = dtAllocNavMeshQuery();
		if (!NavQuery || dtStatusFailed(NavQuery->init(NavMesh->GetRecastMesh(), 2048)))
		{
			Test.AddError(TEXT("Failed to create the Detour navmesh query"));
			return false;
		}
		return true;
	}

	double GetLinkZ() const
	{
		return FloorHalfExtent.Z + 10.;
	}

	UNavLinkCustomComponent* SpawnLink(FAutomationTestBase& Test) const
	{
		AActor* LinkActor = World->SpawnActor<AActor>();
		if (!LinkActor)
		{
			Test.AddError(TEXT("Failed to spawn link actor"));
			return nullptr;
		}
		return NewObject<UNavLinkCustomComponent>(LinkActor);
	}

#if WITH_NAVMESH_SEGMENT_LINKS
	UNavLinkCustomComponent* SpawnSegmentLink(FAutomationTestBase& Test, const double LeftX, const double RightX, const double CenterY) const
	{
		UNavLinkCustomComponent* Link = SpawnLink(Test);
		if (Link)
		{
			const double LinkZ = GetLinkZ();
			Link->SetSegmentLinkData(
				FVector(LeftX, CenterY - LeftSegmentHalfWidth, LinkZ), FVector(LeftX, CenterY + LeftSegmentHalfWidth, LinkZ),
				FVector(RightX, CenterY - RightSegmentHalfWidth, LinkZ), FVector(RightX, CenterY + RightSegmentHalfWidth, LinkZ),
				ENavLinkDirection::BothWays);
			Link->RegisterComponent();
		}
		return Link;
	}

	/** Gathers the connected parts of the segment link from all the navmesh tiles. */
	TArray<dtPolyRef> GatherSegmentLinkParts(const UNavLinkCustomComponent& Link) const
	{
		TArray<dtPolyRef> Parts;
		const dtNavMesh* DetourMesh = NavMesh->GetRecastMesh();
		for (int32 TileIndex = 0; DetourMesh && TileIndex < DetourMesh->getMaxTiles(); ++TileIndex)
		{
			const dtMeshTile* Tile = DetourMesh->getTile(TileIndex);
			if (!Tile || !Tile->header)
			{
				continue;
			}

			for (int32 SegIndex = 0; SegIndex < Tile->header->offMeshSegConCount; ++SegIndex)
			{
				if (Tile->offMeshSeg[SegIndex].userId != Link.GetId().GetId())
				{
					continue;
				}

				for (int32 PartIndex = 0; PartIndex < DT_MAX_OFFMESH_SEGMENT_PARTS; ++PartIndex)
				{
					const int32 PolyIndex = Tile->header->offMeshSegPolyBase + SegIndex * DT_MAX_OFFMESH_SEGMENT_PARTS + PartIndex;
					const dtPoly& Poly = Tile->polys[PolyIndex];
					if (Poly.vertCount > 0 && Poly.firstLink != DT_NULL_LINK)
					{
						Parts.Add(DetourMesh->getPolyRefBase(Tile) | (dtPolyRef)PolyIndex);
					}
				}
			}
		}
		return Parts;
	}
#endif // WITH_NAVMESH_SEGMENT_LINKS

	/** Finds the connected polys of the point link, there is one per tile layer storing it. */
	TArray<dtPolyRef> GatherPointLinkPolys(const UNavLinkCustomComponent& Link) const
	{
		TArray<dtPolyRef> Polys;
		const dtNavMesh* DetourMesh = NavMesh->GetRecastMesh();
		for (int32 TileIndex = 0; DetourMesh && TileIndex < DetourMesh->getMaxTiles(); ++TileIndex)
		{
			const dtMeshTile* Tile = DetourMesh->getTile(TileIndex);
			if (!Tile || !Tile->header)
			{
				continue;
			}

			for (int32 ConIndex = 0; ConIndex < Tile->header->offMeshConCount; ++ConIndex)
			{
				const dtOffMeshConnection& Con = Tile->offMeshCons[ConIndex];
				if (Con.userId == Link.GetId().GetId() && Tile->polys[Con.poly].firstLink != DT_NULL_LINK)
				{
					Polys.Add(DetourMesh->getPolyRefBase(Tile) | (dtPolyRef)Con.poly);
				}
			}
		}
		return Polys;
	}

	/** Returns the number of Detour links of the poly. */
	int32 GetNumLinks(const dtPolyRef PolyRef) const
	{
		const dtNavMesh* DetourMesh = NavMesh->GetRecastMesh();
		const dtMeshTile* Tile = nullptr;
		const dtPoly* Poly = nullptr;
		if (!DetourMesh || dtStatusFailed(DetourMesh->getTileAndPolyByRef(PolyRef, &Tile, &Poly)))
		{
			return 0;
		}

		int32 NumLinks = 0;
		for (unsigned int LinkIndex = Poly->firstLink; LinkIndex != DT_NULL_LINK; LinkIndex = DetourMesh->getLink(Tile, LinkIndex).next)
		{
			++NumLinks;
		}
		return NumLinks;
	}

	/** Tests the edges of a link poly against the portals Detour uses for pathfinding (dtNavMeshQuery::getPortalPoints). */
	void TestLinkPolyEdges(FAutomationTestBase& Test, const dtPolyRef PolyRef, const bool bExpectSegmentEdges, const TCHAR* Name) const
	{
		TArray<FNavigationPortalEdge> Edges;
		if (!Test.TestTrue(*FString::Printf(TEXT("%s: GetPolyEdges should succeed"), Name), NavMesh->GetPolyEdges(PolyRef, Edges)))
		{
			return;
		}
		Test.TestEqual(*FString::Printf(TEXT("%s: GetPolyEdges should return one edge per link"), Name), Edges.Num(), GetNumLinks(PolyRef));

		// getPortalPoints only returns the portal of the first link to a poly, so it can only be used as reference when each edge leads to a different poly.
		TSet<NavNodeRef> ToRefs;
		for (const FNavigationPortalEdge& Edge : Edges)
		{
			bool bIsAlreadyInSet = false;
			ToRefs.Add(Edge.ToRef, &bIsAlreadyInSet);
			if (bIsAlreadyInSet)
			{
				Test.AddError(FString::Printf(TEXT("%s: several edges lead to %llu, both ends of the link are on the same ground poly and the test layout is invalid"), Name, (uint64)Edge.ToRef));
				return;
			}
		}

		for (const FNavigationPortalEdge& Edge : Edges)
		{
			dtReal PortalLeft[3], PortalRight[3];
			unsigned char FromType = 0, ToType = 0;
			if (!Test.TestTrue(*FString::Printf(TEXT("%s: getPortalPoints should succeed for the edge to %llu"), Name, (uint64)Edge.ToRef),
				dtStatusSucceed(NavQuery->getPortalPoints(PolyRef, (dtPolyRef)Edge.ToRef, PortalLeft, PortalRight, FromType, ToType))))
			{
				continue;
			}

			const FVector ExpectedLeft = Recast2UnrealPoint(PortalLeft);
			const FVector ExpectedRight = Recast2UnrealPoint(PortalRight);
			Test.TestTrue(*FString::Printf(TEXT("%s: edge to %llu should start at the portal left point %s (got %s)"), Name, (uint64)Edge.ToRef, *ExpectedLeft.ToString(), *Edge.Left.ToString()),
				Edge.Left.Equals(ExpectedLeft, PositionTolerance));
			Test.TestTrue(*FString::Printf(TEXT("%s: edge to %llu should end at the portal right point %s (got %s)"), Name, (uint64)Edge.ToRef, *ExpectedRight.ToString(), *Edge.Right.ToString()),
				Edge.Right.Equals(ExpectedRight, PositionTolerance));

			if (bExpectSegmentEdges)
			{
				Test.TestFalse(*FString::Printf(TEXT("%s: edge to %llu should be a segment, not a point (%s)"), Name, (uint64)Edge.ToRef, *Edge.Left.ToString()),
					Edge.Left.Equals(Edge.Right, PositionTolerance));
			}
			else
			{
				Test.TestTrue(*FString::Printf(TEXT("%s: edge to %llu should be a point (%s, %s)"), Name, (uint64)Edge.ToRef, *Edge.Left.ToString(), *Edge.Right.ToString()),
					Edge.Left.Equals(Edge.Right, PositionTolerance));
			}
		}
	}
};

} // namespace UE::Navigation::NavMeshPolyEdgesTest

//----------------------------------------------------------------------//
// ARecastNavMesh::GetPolyEdges
//----------------------------------------------------------------------//

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshPolyEdges_GroundPoly,
	"System.Navigation.NavMesh.PolyEdges.GroundPoly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshPolyEdges_GroundPoly::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshPolyEdgesTest;

	FPolyEdgesTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	FNavLocation Origin;
	if (!TestTrue(TEXT("Navmesh origin should project on the navmesh"), Environment.NavMesh->ProjectPoint(Environment.NavMeshOrigin, Origin, FVector(50.))))
	{
		return false;
	}

	TArray<FVector> Verts;
	TArray<FNavigationPortalEdge> Edges;
	if (!TestTrue(TEXT("GetPolyVerts should succeed"), Environment.NavMesh->GetPolyVerts(Origin.NodeRef, Verts))
		|| !TestTrue(TEXT("GetPolyEdges should succeed"), Environment.NavMesh->GetPolyEdges(Origin.NodeRef, Edges)))
	{
		return false;
	}
	TestTrue(TEXT("Ground poly should have edges"), Edges.Num() > 0);

	// Each edge of a ground poly goes from a poly vertex to the next one.
	for (const FNavigationPortalEdge& Edge : Edges)
	{
		bool bIsPolyEdge = false;
		for (int32 Index = 0; Index < Verts.Num() && !bIsPolyEdge; ++Index)
		{
			bIsPolyEdge = Verts[Index].Equals(Edge.Left, PositionTolerance) && Verts[(Index + 1) % Verts.Num()].Equals(Edge.Right, PositionTolerance);
		}
		TestTrue(*FString::Printf(TEXT("Edge %s - %s should be an edge of the ground poly"), *Edge.Left.ToString(), *Edge.Right.ToString()), bIsPolyEdge);
		TestTrue(TEXT("Edge should lead to a valid poly"), Edge.ToRef != INVALID_NAVNODEREF);
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshPolyEdges_PointLink,
	"System.Navigation.NavMesh.PolyEdges.PointLink",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshPolyEdges_PointLink::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshPolyEdgesTest;

	FPolyEdgesTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	const TArray<dtPolyRef> LinkPolys = Environment.GatherPointLinkPolys(*Environment.PointLink);
	TestTrue(TEXT("Point link should be connected"), LinkPolys.Num() > 0);
	for (const dtPolyRef LinkPoly : LinkPolys)
	{
		Environment.TestLinkPolyEdges(*this, LinkPoly, /*bExpectSegmentEdges*/false, TEXT("Point link"));
	}

	return !HasAnyErrors();
}

#if WITH_NAVMESH_SEGMENT_LINKS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshPolyEdges_SegmentLink,
	"System.Navigation.NavMesh.PolyEdges.SegmentLink",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshPolyEdges_SegmentLink::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshPolyEdgesTest;

	FPolyEdgesTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	struct FLinkCase
	{
		const UNavLinkCustomComponent* Link;
		const TCHAR* Name;
	};
	const FLinkCase LinkCases[] =
	{
		{ Environment.NearToFarSegmentLink, TEXT("Near to far segment link") },
		{ Environment.FarToNearSegmentLink, TEXT("Far to near segment link") },
	};

	for (const FLinkCase& LinkCase : LinkCases)
	{
		const TArray<dtPolyRef> Parts = Environment.GatherSegmentLinkParts(*LinkCase.Link);
		TestTrue(*FString::Printf(TEXT("%s should have connected parts"), LinkCase.Name), Parts.Num() > 0);
		for (const dtPolyRef Part : Parts)
		{
			Environment.TestLinkPolyEdges(*this, Part, /*bExpectSegmentEdges*/true, LinkCase.Name);
		}
	}

	return !HasAnyErrors();
}
#endif // WITH_NAVMESH_SEGMENT_LINKS

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
