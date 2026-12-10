// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavMeshTestWorld.h"
#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "Components/BoxComponent.h"
#include "Detour/DetourNavMesh.h"
#include "Engine/CollisionProfile.h"
#include "Engine/World.h"
#include "NavAreas/NavArea_Default.h"
#include "NavAreas/NavArea_Obstacle.h"
#include "NavigationSystem.h"
#include "NavMesh/LinkGenerationConfig.h"
#include "NavMesh/NavMeshPath.h"
#include "NavMesh/RecastHelpers.h"
#include "NavMesh/RecastNavMesh.h"

namespace UE::Navigation::NavMeshGeneratedLinksTest
{

// The platform is higher than the agent step height, so the only way on and off it is a generated jump link.
constexpr double PlatformHeight = 100.;
// Distance from the platform edge of the path queries, on the platform and on the floor below.
constexpr double QueryDistanceFromEdge = 100.;
constexpr double QueryDistanceBeyondEdge = 150.;

/** Platform position, away from the default test obstacles. */
struct FPlatformLayout
{
	FVector2D Center = FVector2D::ZeroVector;
	FVector2D HalfExtent = FVector2D(250., 300.);
};

/** Tile size of the test navmesh, the layouts are placed relative to the tile grid so that they work with any navmesh settings.
 *  The test environment always uses ARecastNavMesh as the navigation data class, and the world origin is a corner of the tile grid. */
inline double GetTestTileSizeUU()
{
	return GetDefault<ARecastNavMesh>()->GetTileSizeUU();
}

/** The default platform is in the middle of the tile [1, 2] x [-2, -1]: its edges and the jumps off them cross no navmesh tile border. */
inline FPlatformLayout MakeDefaultLayout()
{
	const double TileSize = GetTestTileSizeUU();
	FPlatformLayout Layout;
	Layout.Center = FVector2D(1.5 * TileSize, -1.5 * TileSize);
	return Layout;
}

/** The east edge of the platform crosses the navmesh tile border at Y = -TileSize. */
inline FPlatformLayout MakeEdgeAcrossTileBorderLayout()
{
	const double TileSize = GetTestTileSizeUU();
	FPlatformLayout Layout;
	Layout.Center = FVector2D(1.5 * TileSize, -TileSize);
	return Layout;
}

/** The west edge of the platform is close to the navmesh tile border at X = TileSize: jumping off it lands in the neighbor tile. */
inline FPlatformLayout MakeLandingInNeighborTileLayout()
{
	constexpr double WestEdgeDistanceFromTileBorder = 36.;
	const double TileSize = GetTestTileSizeUU();
	FPlatformLayout Layout;
	Layout.HalfExtent = FVector2D(270., 250.);
	Layout.Center = FVector2D(TileSize + WestEdgeDistanceFromTileBorder + Layout.HalfExtent.X, -1.5 * TileSize);
	return Layout;
}

/** Jump down configuration: a single bidirectional link per jumpable range, unless the areas of the two directions differ. */
FNavLinkGenerationJumpConfig MakeJumpConfig(const ENavLinkBuilderFlags LinkBuilderFlags)
{
	FNavLinkGenerationJumpConfig JumpConfig;
	JumpConfig.Name = TEXT("GeneratedLinksTest");
	JumpConfig.LinkBuilderFlags = static_cast<uint16>(LinkBuilderFlags);
	return JumpConfig;
}

struct FGeneratedLinksTestEnvironment : UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment
{
	FPlatformLayout Layout;

	bool Setup(FAutomationTestBase& Test, const FPlatformLayout& InLayout, const FNavLinkGenerationJumpConfig& JumpConfig)
	{
		Layout = InLayout;
		OnPreBuild = [this](FNavMeshTestEnvironment&, FAutomationTestBase& InTest)
		{
			return SpawnPlatform(InTest);
		};

		if (!FNavMeshTestEnvironment::Setup(Test))
		{
			return false;
		}

		if (!Test.TestEqual(TEXT("The platform should be placed with the tile size of the test navmesh"), NavMesh->GetTileSizeUU(), static_cast<float>(GetTestTileSizeUU())))
		{
			return false;
		}

		return RebuildWithLinkGeneration(Test, JumpConfig);
	}

	/** Enables the link generation and rebuilds the navmesh: RebuildAll recreates the generator, which reads the settings at initialization. */
	bool RebuildWithLinkGeneration(FAutomationTestBase& Test, const FNavLinkGenerationJumpConfig& JumpConfig)
	{
		// NavLinkJumpConfigs is protected and has no setter.
		const FArrayProperty* JumpConfigsProperty = FindFProperty<FArrayProperty>(ARecastNavMesh::StaticClass(), TEXT("NavLinkJumpConfigs"));
		if (!Test.TestNotNull(TEXT("ARecastNavMesh::NavLinkJumpConfigs property"), JumpConfigsProperty))
		{
			return false;
		}

		NavMesh->bGenerateNavLinks = true;
		if (!Test.TestTrue(TEXT("The navmesh should generate links (ai.nav.AllowLinkGeneration)"), NavMesh->IsGeneratingLinks()))
		{
			return false;
		}

		*JumpConfigsProperty->ContainerPtrToValuePtr<TArray<FNavLinkGenerationJumpConfig>>(NavMesh) = { JumpConfig };
		NavMesh->RebuildAll();
		NavMesh->EnsureBuildCompletion();
		return true;
	}

	bool SpawnPlatform(FAutomationTestBase& Test)
	{
		AActor* PlatformActor = World->SpawnActor<AActor>();
		if (!PlatformActor)
		{
			Test.AddError(TEXT("Failed to spawn platform actor"));
			return false;
		}

		UBoxComponent* Platform = NewObject<UBoxComponent>(PlatformActor, TEXT("PlatformBox"));
		Platform->SetBoxExtent(FVector(Layout.HalfExtent.X, Layout.HalfExtent.Y, PlatformHeight / 2.));
		Platform->SetWorldLocation(FVector(Layout.Center.X, Layout.Center.Y, FloorHalfExtent.Z + PlatformHeight / 2.));
		Platform->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
		Platform->SetMobility(EComponentMobility::Static);
		PlatformActor->SetRootComponent(Platform);
		Platform->RegisterComponent();
		return true;
	}

	double GetPlatformTopZ() const
	{
		return FloorHalfExtent.Z + PlatformHeight;
	}

	double GetEastEdgeX() const
	{
		return Layout.Center.X + Layout.HalfExtent.X;
	}

	double GetWestEdgeX() const
	{
		return Layout.Center.X - Layout.HalfExtent.X;
	}

	/** Finds a path between a point on the platform and a point on the floor, both at Y, across the east edge (or the west edge). */
	FPathFindingResult FindPathAcrossEdge(const double Y, const bool bDown, const bool bWestEdge = false) const
	{
		const double EdgeX = bWestEdge ? GetWestEdgeX() : GetEastEdgeX();
		const double OutwardSign = bWestEdge ? -1. : 1.;
		const FVector OnPlatform(EdgeX - OutwardSign * QueryDistanceFromEdge, Y, GetPlatformTopZ());
		const FVector OnFloor(EdgeX + OutwardSign * QueryDistanceBeyondEdge, Y, FloorHalfExtent.Z);
		FPathFindingQuery Query(nullptr, *NavMesh, bDown ? OnPlatform : OnFloor, bDown ? OnFloor : OnPlatform);
		return NavSys->FindPathSync(Query);
	}

	static bool IsCompletePath(const FPathFindingResult& Result)
	{
		return Result.IsSuccessful() && Result.Path.IsValid() && !Result.Path->IsPartial();
	}

	/** Returns the path point where the path enters a link, or null. */
	static const FNavPathPoint* FindLinkEntry(const FPathFindingResult& Result)
	{
		if (!Result.Path.IsValid())
		{
			return nullptr;
		}

		return Result.Path->GetPathPoints().FindByPredicate([](const FNavPathPoint& PathPoint)
			{
				return FNavMeshNodeFlags(PathPoint.Flags).IsNavLink();
			});
	}

	/** Returns the area around the platform reachable by a jump of JumpLength from its edges. */
	FBox2D GetPlatformJumpArea(const double JumpLength) const
	{
		const FVector2D Extent = Layout.HalfExtent + FVector2D(JumpLength, JumpLength);
		return FBox2D(Layout.Center - Extent, Layout.Center + Extent);
	}

	/** Returns the number of connected point links in the navmesh, or only those starting in Area if set. */
	int32 CountPointLinks(const FBox2D* Area = nullptr) const
	{
		int32 NumLinks = 0;
		const dtNavMesh* DetourMesh = NavMesh->GetRecastMesh();
		for (int32 TileIndex = 0; DetourMesh && TileIndex < DetourMesh->getMaxTiles(); ++TileIndex)
		{
			const dtMeshTile* Tile = DetourMesh->getTile(TileIndex);
			for (int32 ConIndex = 0; Tile && Tile->header && ConIndex < Tile->header->offMeshConCount; ++ConIndex)
			{
				const dtOffMeshConnection& Connection = Tile->offMeshCons[ConIndex];
				if (Tile->polys[Connection.poly].firstLink == DT_NULL_LINK)
				{
					continue;
				}

				if (Area && !Area->IsInside(FVector2D(Recast2UnrealPoint(&Connection.pos[0]))))
				{
					continue;
				}

				++NumLinks;
			}
		}
		return NumLinks;
	}

#if WITH_NAVMESH_SEGMENT_LINKS
	/** Returns the area of the first segment link poly crossed by the path, or INDEX_NONE if the path crosses none. */
	int32 GetPathSegmentLinkArea(const FPathFindingResult& Result) const
	{
		const FNavMeshPath* NavMeshPath = Result.Path.IsValid() ? Result.Path->CastPath<FNavMeshPath>() : nullptr;
		const dtNavMesh* DetourMesh = NavMesh->GetRecastMesh();
		if (!NavMeshPath || !DetourMesh)
		{
			return INDEX_NONE;
		}

		for (const NavNodeRef PolyRef : NavMeshPath->PathCorridor)
		{
			const dtMeshTile* Tile = nullptr;
			const dtPoly* Poly = nullptr;
			if (dtStatusSucceed(DetourMesh->getTileAndPolyByRef((dtPolyRef)PolyRef, &Tile, &Poly)) && Poly->getType() == DT_POLYTYPE_OFFMESH_SEGMENT)
			{
				return static_cast<int32>(NavMesh->GetPolyAreaID(PolyRef));
			}
		}
		return INDEX_NONE;
	}

	/** Returns the number of segment links with at least one connected part in the navmesh. */
	int32 CountSegmentLinks() const
	{
		int32 NumLinks = 0;
		const dtNavMesh* DetourMesh = NavMesh->GetRecastMesh();
		for (int32 TileIndex = 0; DetourMesh && TileIndex < DetourMesh->getMaxTiles(); ++TileIndex)
		{
			const dtMeshTile* Tile = DetourMesh->getTile(TileIndex);
			for (int32 SegIndex = 0; Tile && Tile->header && SegIndex < Tile->header->offMeshSegConCount; ++SegIndex)
			{
				for (int32 PartIndex = 0; PartIndex < DT_MAX_OFFMESH_SEGMENT_PARTS; ++PartIndex)
				{
					const dtPoly& Poly = Tile->polys[Tile->header->offMeshSegPolyBase + SegIndex * DT_MAX_OFFMESH_SEGMENT_PARTS + PartIndex];
					if (Poly.vertCount > 0 && Poly.firstLink != DT_NULL_LINK)
					{
						++NumLinks;
						break;
					}
				}
			}
		}
		return NumLinks;
	}
#endif // WITH_NAVMESH_SEGMENT_LINKS
};

/** Tests that a path jumps down across the east edge of the platform through a link, and returns the point where it enters the link. */
bool TestPathDownUsesLink(FAutomationTestBase& Test, const FGeneratedLinksTestEnvironment& Environment, const double Y, FVector& OutLinkEntry, const bool bWestEdge = false)
{
	const FPathFindingResult Result = Environment.FindPathAcrossEdge(Y, /*bDown*/ true, bWestEdge);
	if (!Test.TestTrue(*FString::Printf(TEXT("Path down from the platform at Y=%.0f should be complete"), Y), Environment.IsCompletePath(Result)))
	{
		return false;
	}

	const FNavPathPoint* LinkEntry = Environment.FindLinkEntry(Result);
	if (!Test.TestNotNull(*FString::Printf(TEXT("Path down from the platform at Y=%.0f should use a link"), Y), LinkEntry))
	{
		return false;
	}

	OutLinkEntry = LinkEntry->Location;
	return true;
}

#if WITH_NAVMESH_SEGMENT_LINKS
/** Tests that a path across the east edge of the platform, at the center Y, is complete and goes through a segment link of the expected area. */
void TestPathSegmentLinkArea(FAutomationTestBase& Test, const FGeneratedLinksTestEnvironment& Environment, const bool bDown, const UClass* ExpectedAreaClass)
{
	const TCHAR* Direction = bDown ? TEXT("down from") : TEXT("up to");
	const FPathFindingResult Result = Environment.FindPathAcrossEdge(Environment.Layout.Center.Y, bDown);
	if (!Test.TestTrue(*FString::Printf(TEXT("Path %s the platform should be complete"), Direction), Environment.IsCompletePath(Result)))
	{
		return;
	}

	Test.TestEqual(*FString::Printf(TEXT("Path %s the platform should use a segment link of area %s"), Direction, *GetNameSafe(ExpectedAreaClass)),
		Environment.GetPathSegmentLinkArea(Result), Environment.NavMesh->GetAreaID(ExpectedAreaClass));
}
#endif // WITH_NAVMESH_SEGMENT_LINKS

} // namespace UE::Navigation::NavMeshGeneratedLinksTest

//----------------------------------------------------------------------//
// Generated point links (reference for the segment link tests)
//----------------------------------------------------------------------//

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshGeneratedLinks_PointGenerated,
	"System.Navigation.NavMesh.GeneratedLinks.Point.Generated",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshGeneratedLinks_PointGenerated::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshGeneratedLinksTest;

	FGeneratedLinksTestEnvironment Environment;
	if (!Environment.Setup(*this, MakeDefaultLayout(), MakeJumpConfig(ENavLinkBuilderFlags::CreateCenterPointLink)))
	{
		return false;
	}

	TestTrue(TEXT("Point links should be generated"), Environment.CountPointLinks() > 0);

	FVector LinkEntry;
	TestPathDownUsesLink(*this, Environment, Environment.Layout.Center.Y, LinkEntry);
	TestTrue(TEXT("Path up to the platform should be complete"), Environment.IsCompletePath(Environment.FindPathAcrossEdge(Environment.Layout.Center.Y, /*bDown*/ false)));

	return !HasAnyErrors();
}

#if WITH_NAVMESH_SEGMENT_LINKS
//----------------------------------------------------------------------//
// Generated segment links
//----------------------------------------------------------------------//

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshGeneratedLinks_SegmentGenerated,
	"System.Navigation.NavMesh.GeneratedLinks.Segment.Generated",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshGeneratedLinks_SegmentGenerated::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshGeneratedLinksTest;

	const FNavLinkGenerationJumpConfig JumpConfig = MakeJumpConfig(ENavLinkBuilderFlags::CreateSegmentLink);
	FGeneratedLinksTestEnvironment Environment;
	if (!Environment.Setup(*this, MakeDefaultLayout(), JumpConfig))
	{
		return false;
	}

	TestTrue(TEXT("Segment links should be generated"), Environment.CountSegmentLinks() > 0);

	// Ranges not longer than the agent radius fall back to point links (e.g. around the default test obstacles), the platform edges are long enough for segment links.
	const FBox2D PlatformJumpArea = Environment.GetPlatformJumpArea(JumpConfig.JumpLength);
	TestEqual(TEXT("No point link should be generated around the platform"), Environment.CountPointLinks(&PlatformJumpArea), 0);

	FVector LinkEntry;
	TestPathDownUsesLink(*this, Environment, Environment.Layout.Center.Y, LinkEntry);
	TestTrue(TEXT("Path up to the platform should be complete"), Environment.IsCompletePath(Environment.FindPathAcrossEdge(Environment.Layout.Center.Y, /*bDown*/ false)));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshGeneratedLinks_SegmentEntryAlongEdge,
	"System.Navigation.NavMesh.GeneratedLinks.Segment.EntryAlongEdge",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshGeneratedLinks_SegmentEntryAlongEdge::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshGeneratedLinksTest;

	FGeneratedLinksTestEnvironment Environment;
	if (!Environment.Setup(*this, MakeDefaultLayout(), MakeJumpConfig(ENavLinkBuilderFlags::CreateSegmentLink)))
	{
		return false;
	}

	// A point link would make both paths jump at its single location; a segment link lets each path jump straight down where it is.
	constexpr double EntryTolerance = 60.;
	const double QueryYs[] = { Environment.Layout.Center.Y - 150., Environment.Layout.Center.Y + 150. };
	for (const double QueryY : QueryYs)
	{
		FVector LinkEntry;
		if (TestPathDownUsesLink(*this, Environment, QueryY, LinkEntry))
		{
			TestTrue(*FString::Printf(TEXT("Path down at Y=%.0f should enter the link close to Y=%.0f (got %.0f)"), QueryY, QueryY, LinkEntry.Y),
				FMath::Abs(LinkEntry.Y - QueryY) < EntryTolerance);
		}
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshGeneratedLinks_SegmentDownOnly,
	"System.Navigation.NavMesh.GeneratedLinks.Segment.DownOnly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshGeneratedLinks_SegmentDownOnly::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshGeneratedLinksTest;

	FNavLinkGenerationJumpConfig JumpConfig = MakeJumpConfig(ENavLinkBuilderFlags::CreateSegmentLink);
	JumpConfig.UpDirectionAreaClass = nullptr;
	FGeneratedLinksTestEnvironment Environment;
	if (!Environment.Setup(*this, MakeDefaultLayout(), JumpConfig))
	{
		return false;
	}

	TestPathSegmentLinkArea(*this, Environment, /*bDown*/ true, UNavArea_Default::StaticClass());
	TestFalse(TEXT("Path up to the platform should not be complete without up links"),
		Environment.IsCompletePath(Environment.FindPathAcrossEdge(Environment.Layout.Center.Y, /*bDown*/ false)));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshGeneratedLinks_SegmentUpOnly,
	"System.Navigation.NavMesh.GeneratedLinks.Segment.UpOnly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshGeneratedLinks_SegmentUpOnly::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshGeneratedLinksTest;

	// A single one way link per jumpable range, going from the landing to the start of the jump: reversed.
	FNavLinkGenerationJumpConfig JumpConfig = MakeJumpConfig(ENavLinkBuilderFlags::CreateSegmentLink);
	JumpConfig.DownDirectionAreaClass = nullptr;
	FGeneratedLinksTestEnvironment Environment;
	if (!Environment.Setup(*this, MakeDefaultLayout(), JumpConfig))
	{
		return false;
	}

	TestPathSegmentLinkArea(*this, Environment, /*bDown*/ false, UNavArea_Default::StaticClass());
	TestFalse(TEXT("Path down from the platform should not be complete without down links"),
		Environment.IsCompletePath(Environment.FindPathAcrossEdge(Environment.Layout.Center.Y, /*bDown*/ true)));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshGeneratedLinks_SegmentUpAndDownAreas,
	"System.Navigation.NavMesh.GeneratedLinks.Segment.UpAndDownAreas",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshGeneratedLinks_SegmentUpAndDownAreas::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshGeneratedLinksTest;

	// Different areas make two one way links per jumpable range, one of them reversed.
	FNavLinkGenerationJumpConfig JumpConfig = MakeJumpConfig(ENavLinkBuilderFlags::CreateSegmentLink);
	JumpConfig.UpDirectionAreaClass = UNavArea_Obstacle::StaticClass();
	FGeneratedLinksTestEnvironment Environment;
	if (!Environment.Setup(*this, MakeDefaultLayout(), JumpConfig))
	{
		return false;
	}

	// Each direction uses the link of its own area: the up link is the reversed one.
	TestPathSegmentLinkArea(*this, Environment, /*bDown*/ true, UNavArea_Default::StaticClass());
	TestPathSegmentLinkArea(*this, Environment, /*bDown*/ false, UNavArea_Obstacle::StaticClass());

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshGeneratedLinks_SegmentEdgeAcrossTileBorder,
	"System.Navigation.NavMesh.GeneratedLinks.Segment.EdgeAcrossTileBorder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshGeneratedLinks_SegmentEdgeAcrossTileBorder::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshGeneratedLinksTest;

	FGeneratedLinksTestEnvironment Environment;
	const FPlatformLayout Layout = MakeEdgeAcrossTileBorderLayout();
	if (!Environment.Setup(*this, Layout, MakeJumpConfig(ENavLinkBuilderFlags::CreateSegmentLink)))
	{
		return false;
	}

	// Each tile generates the links of its part of the edge.
	const double QueryYs[] = { Layout.Center.Y - 150., Layout.Center.Y + 150. };
	int32 TileYs[2] = {};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(QueryYs); ++Index)
	{
		int32 TileX = 0;
		Environment.NavMesh->GetNavMeshTileXY(FVector(Environment.GetEastEdgeX(), QueryYs[Index], Environment.GetPlatformTopZ()), TileX, TileYs[Index]);

		FVector LinkEntry;
		TestPathDownUsesLink(*this, Environment, QueryYs[Index], LinkEntry);
	}
	TestNotEqual(TEXT("The two path queries should be in different navmesh tiles"), TileYs[0], TileYs[1]);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshGeneratedLinks_SegmentLandingInNeighborTile,
	"System.Navigation.NavMesh.GeneratedLinks.Segment.LandingInNeighborTile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshGeneratedLinks_SegmentLandingInNeighborTile::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshGeneratedLinksTest;

	FGeneratedLinksTestEnvironment Environment;
	const FPlatformLayout Layout = MakeLandingInNeighborTileLayout();
	if (!Environment.Setup(*this, Layout, MakeJumpConfig(ENavLinkBuilderFlags::CreateSegmentLink)))
	{
		return false;
	}

	int32 EdgeTileX = 0, EdgeTileY = 0, LandingTileX = 0, LandingTileY = 0;
	Environment.NavMesh->GetNavMeshTileXY(FVector(Environment.GetWestEdgeX() + 10., Layout.Center.Y, Environment.GetPlatformTopZ()), EdgeTileX, EdgeTileY);
	Environment.NavMesh->GetNavMeshTileXY(FVector(Environment.GetWestEdgeX() - QueryDistanceBeyondEdge, Layout.Center.Y, Environment.FloorHalfExtent.Z), LandingTileX, LandingTileY);
	TestNotEqual(TEXT("The landing should be in the neighbor navmesh tile"), LandingTileX, EdgeTileX);

	FVector LinkEntry;
	TestPathDownUsesLink(*this, Environment, Layout.Center.Y, LinkEntry, /*bWestEdge*/ true);
	TestTrue(TEXT("Path up to the platform should be complete"),
		Environment.IsCompletePath(Environment.FindPathAcrossEdge(Layout.Center.Y, /*bDown*/ false, /*bWestEdge*/ true)));

	return !HasAnyErrors();
}
#endif // WITH_NAVMESH_SEGMENT_LINKS

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
