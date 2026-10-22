// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavMeshTestWorld.h"
#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "Components/BoxComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/World.h"
#include "NavLinkCustomComponent.h"
#include "NavMesh/NavMeshPath.h"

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

struct FCustomLinkTestEnvironment : UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment
{
	UNavLinkCustomComponent* Link = nullptr;
	bool bUseSegmentLink = false;

	bool Setup(FAutomationTestBase& Test, const bool bInUseSegmentLink)
	{
		bUseSegmentLink = bInUseSegmentLink;
		OnPreBuild = [this](FNavMeshTestEnvironment&, FAutomationTestBase& InTest)
		{
			return SpawnWallAndLink(InTest);
		};

		return FNavMeshTestEnvironment::Setup(Test);
	}

	bool SpawnWallAndLink(FAutomationTestBase& Test)
	{
		AActor* WallActor = World->SpawnActor<AActor>();
		if (!WallActor)
		{
			Test.AddError(TEXT("Failed to spawn wall actor"));
			return false;
		}

		UBoxComponent* Wall = NewObject<UBoxComponent>(WallActor, TEXT("WallBox"));
		Wall->SetBoxExtent(FVector(WallHalfThickness, FloorHalfExtent.Y + 100., WallHalfHeight));
		Wall->SetWorldLocation(FVector(WallX, 0., FloorHalfExtent.Z + WallHalfHeight));
		Wall->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
		Wall->SetMobility(EComponentMobility::Static);
		WallActor->SetRootComponent(Wall);
		Wall->RegisterComponent();

		AActor* LinkActor = World->SpawnActor<AActor>();
		if (!LinkActor)
		{
			Test.AddError(TEXT("Failed to spawn link actor"));
			return false;
		}

		Link = NewObject<UNavLinkCustomComponent>(LinkActor, TEXT("CustomLink"));
		const double LinkZ = FloorHalfExtent.Z + 10.;
		if (bUseSegmentLink)
		{
			Link->SetSegmentLinkData(
				FVector(LinkLeftX, LinkY - SegmentHalfWidth, LinkZ), FVector(LinkLeftX, LinkY + SegmentHalfWidth, LinkZ),
				FVector(LinkRightX, LinkY - SegmentHalfWidth, LinkZ), FVector(LinkRightX, LinkY + SegmentHalfWidth, LinkZ),
				ENavLinkDirection::BothWays);
		}
		else
		{
			Link->SetLinkData(FVector(LinkLeftX, LinkY, LinkZ), FVector(LinkRightX, LinkY, LinkZ), ENavLinkDirection::BothWays);
		}
		Link->RegisterComponent();

		return true;
	}

	FPathFindingResult FindPathAcrossWall(const double Y) const
	{
		const FVector Start(QueryLeftX, Y, NavMeshOrigin.Z);
		const FVector End(QueryRightX, Y, NavMeshOrigin.Z);
		FPathFindingQuery Query(nullptr, *NavMesh, Start, End);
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
};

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

#endif // WITH_NAVMESH_SEGMENT_LINKS

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
