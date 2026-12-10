// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavMeshTestWorld.h"
#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR && WITH_NAVMESH_SEGMENT_LINKS

#include "Detour/DetourCommon.h"
#include "Detour/DetourNavMesh.h"
#include "Detour/DetourNavMeshQuery.h"
#include "Engine/World.h"
#include "Math/RandomStream.h"
#include "NavLinkCustomComponent.h"

namespace UE::Navigation::NavMeshSegmentLinkPolyTest
{

// Segment links are placed along this row of the test floor, away from the default test obstacles,
// with both segments in the same navmesh tile (world X between 1024 and 2048 with Fortnite tiles of 1024 units).
constexpr double LinkRowY = -1750.;
constexpr double LinkRowSpacing = 120.;
constexpr double SegmentHalfWidth = 50.;
constexpr double LinkNearX = 1300.;
constexpr double LinkFarX = 1700.;

/** Segment link part poly, A0-A1 is its range on segment A and B0-B1 its range on segment B (stored in contour order: A0, A1, B1, B0).
 *  Positions are in Detour space. */
struct FSegmentPart
{
	dtPolyRef Ref = 0;
	dtReal A0[3] = {};
	dtReal A1[3] = {};
	dtReal B0[3] = {};
	dtReal B1[3] = {};
};

/** Point used by the tests, in Detour space. */
struct FTestPoint
{
	dtReal Pos[3] = {};
};

FTestPoint Lerp(const dtReal* A, const dtReal* B, const dtReal T)
{
	FTestPoint Result;
	dtVlerp(Result.Pos, A, B, T);
	return Result;
}

bool AreEqual2D(const dtReal* A, const dtReal* B, const dtReal Tolerance)
{
	return dtSqr(A[0] - B[0]) + dtSqr(A[2] - B[2]) <= dtSqr(Tolerance);
}

/** Crossing test on the XZ plane, as dtPointInPolygon which is not exported by the Navmesh module. */
bool IsPointInPolygon2D(const dtReal* Point, const dtReal* Verts, const int32 NumVerts)
{
	bool bInside = false;
	for (int32 i = 0, j = NumVerts - 1; i < NumVerts; j = i++)
	{
		const dtReal* Vi = &Verts[i * 3];
		const dtReal* Vj = &Verts[j * 3];
		if (((Vi[2] > Point[2]) != (Vj[2] > Point[2])) &&
			(Point[0] < (Vj[0] - Vi[0]) * (Point[2] - Vi[2]) / (Vj[2] - Vi[2]) + Vi[0]))
		{
			bInside = !bInside;
		}
	}
	return bInside;
}

FString ToString(const dtReal* Pos)
{
	return FString::Printf(TEXT("(%.1f, %.1f, %.1f)"), Pos[0], Pos[1], Pos[2]);
}

// Deterministic random numbers for dtNavMeshQuery::findRandomPointInPoly.
FRandomStream RandomStream;
float RandomFloat()
{
	return RandomStream.GetFraction();
}

struct FSegmentLinkPolyTestEnvironment : UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment
{
	/** Link from the near segment to the far segment, and the same link the other way around (left and right swapped). */
	UNavLinkCustomComponent* NearToFarLink = nullptr;
	UNavLinkCustomComponent* FarToNearLink = nullptr;
	dtNavMeshQuery* NavQuery = nullptr;

	~FSegmentLinkPolyTestEnvironment()
	{
		dtFreeNavMeshQuery(NavQuery);
	}

	bool Setup(FAutomationTestBase& Test)
	{
		OnPreBuild = [this](FNavMeshTestEnvironment&, FAutomationTestBase& InTest)
		{
			NearToFarLink = SpawnSegmentLink(InTest, LinkNearX, LinkFarX, LinkRowY - LinkRowSpacing);
			FarToNearLink = SpawnSegmentLink(InTest, LinkFarX, LinkNearX, LinkRowY + LinkRowSpacing);
			return NearToFarLink != nullptr && FarToNearLink != nullptr;
		};

		if (!FNavMeshTestEnvironment::Setup(Test))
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

	UNavLinkCustomComponent* SpawnSegmentLink(FAutomationTestBase& Test, const double LeftX, const double RightX, const double CenterY) const
	{
		AActor* LinkActor = World->SpawnActor<AActor>();
		if (!LinkActor)
		{
			Test.AddError(TEXT("Failed to spawn link actor"));
			return nullptr;
		}

		const double LinkZ = FloorHalfExtent.Z + 10.;
		UNavLinkCustomComponent* Link = NewObject<UNavLinkCustomComponent>(LinkActor);
		Link->SetSegmentLinkData(
			FVector(LeftX, CenterY - SegmentHalfWidth, LinkZ), FVector(LeftX, CenterY + SegmentHalfWidth, LinkZ),
			FVector(RightX, CenterY - SegmentHalfWidth, LinkZ), FVector(RightX, CenterY + SegmentHalfWidth, LinkZ),
			ENavLinkDirection::BothWays);
		Link->RegisterComponent();
		return Link;
	}

	/** Finds the first connected part of the segment link. */
	bool FindSegmentPart(const UNavLinkCustomComponent& Link, FSegmentPart& OutPart) const
	{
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
					if (Poly.vertCount == 4 && Poly.firstLink != DT_NULL_LINK)
					{
						OutPart.Ref = DetourMesh->getPolyRefBase(Tile) | (dtPolyRef)PolyIndex;
						Tile->verts[Poly.verts[0]].toWorld(Tile->header->bmin, OutPart.A0);
						Tile->verts[Poly.verts[1]].toWorld(Tile->header->bmin, OutPart.A1);
						Tile->verts[Poly.verts[2]].toWorld(Tile->header->bmin, OutPart.B1);
						Tile->verts[Poly.verts[3]].toWorld(Tile->header->bmin, OutPart.B0);
						return true;
					}
				}
			}
		}
		return false;
	}
};

/** Points inside and outside a part. The points near the middle of the A0-B0 and A1-B1 edges are inside the part
 *  but outside the crossed quad A0, A1, B0, B1, which is what the queries would use if they read the segment ranges one after the other. */
struct FPartPoints
{
	FTestPoint Center;
	FTestPoint MiddleOfA0B0;
	FTestPoint MiddleOfA1B1;
	FTestPoint InsideNearA0B0;
	FTestPoint InsideNearA1B1;
	FTestPoint OutsideNearA0B0;

	explicit FPartPoints(const FSegmentPart& Part)
	{
		const FTestPoint MiddleOfA = Lerp(Part.A0, Part.A1, 0.5);
		const FTestPoint MiddleOfB = Lerp(Part.B0, Part.B1, 0.5);
		Center = Lerp(MiddleOfA.Pos, MiddleOfB.Pos, 0.5);
		MiddleOfA0B0 = Lerp(Part.A0, Part.B0, 0.5);
		MiddleOfA1B1 = Lerp(Part.A1, Part.B1, 0.5);
		InsideNearA0B0 = Lerp(MiddleOfA0B0.Pos, Center.Pos, 0.2);
		InsideNearA1B1 = Lerp(MiddleOfA1B1.Pos, Center.Pos, 0.2);
		OutsideNearA0B0 = Lerp(MiddleOfA0B0.Pos, Center.Pos, -0.5);
	}
};

/** Runs the test function on a part of both segment links (both left and right orders). */
bool RunOnParts(FAutomationTestBase& Test, TFunctionRef<void(FSegmentLinkPolyTestEnvironment&, const FSegmentPart&, const TCHAR*)> TestPart)
{
	FSegmentLinkPolyTestEnvironment Environment;
	if (!Environment.Setup(Test))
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
		{ Environment.NearToFarLink, TEXT("Near to far link") },
		{ Environment.FarToNearLink, TEXT("Far to near link") },
	};

	for (const FLinkCase& LinkCase : LinkCases)
	{
		FSegmentPart Part;
		if (Test.TestTrue(*FString::Printf(TEXT("%s should have a connected part"), LinkCase.Name), Environment.FindSegmentPart(*LinkCase.Link, Part)))
		{
			TestPart(Environment, Part, LinkCase.Name);
		}
	}

	return !Test.HasAnyErrors();
}

} // namespace UE::Navigation::NavMeshSegmentLinkPolyTest

//----------------------------------------------------------------------//
// dtNavMeshQuery on segment link part polys
//----------------------------------------------------------------------//

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshSegmentLinkPoly_IsPointInsidePoly,
	"System.Navigation.NavMesh.SegmentLinkPoly.IsPointInsidePoly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshSegmentLinkPoly_IsPointInsidePoly::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshSegmentLinkPolyTest;

	return RunOnParts(*this, [this](FSegmentLinkPolyTestEnvironment& Environment, const FSegmentPart& Part, const TCHAR* Name)
		{
			const FPartPoints Points(Part);
			struct FPointCase
			{
				const FTestPoint& Point;
				const TCHAR* PointName;
				bool bExpectedInside;
			};
			const FPointCase PointCases[] =
			{
				{ Points.Center, TEXT("center"), true },
				{ Points.InsideNearA0B0, TEXT("point inside near the A0-B0 edge"), true },
				{ Points.InsideNearA1B1, TEXT("point inside near the A1-B1 edge"), true },
				{ Points.OutsideNearA0B0, TEXT("point outside near the A0-B0 edge"), false },
			};

			for (const FPointCase& PointCase : PointCases)
			{
				bool bInside = false;
				TestTrue(*FString::Printf(TEXT("%s: isPointInsidePoly should succeed for the %s"), Name, PointCase.PointName),
					dtStatusSucceed(Environment.NavQuery->isPointInsidePoly(Part.Ref, PointCase.Point.Pos, bInside)));
				TestEqual(*FString::Printf(TEXT("%s: the %s %s should be inside the part"), Name, PointCase.PointName, *ToString(PointCase.Point.Pos)),
					bInside, PointCase.bExpectedInside);
			}
		});
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshSegmentLinkPoly_ClosestPointOnPoly,
	"System.Navigation.NavMesh.SegmentLinkPoly.ClosestPointOnPoly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshSegmentLinkPoly_ClosestPointOnPoly::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshSegmentLinkPolyTest;

	return RunOnParts(*this, [this](FSegmentLinkPolyTestEnvironment& Environment, const FSegmentPart& Part, const TCHAR* Name)
		{
			const FPartPoints Points(Part);
			struct FPointCase
			{
				const FTestPoint& Point;
				const FTestPoint& ExpectedClosest;
				const TCHAR* PointName;
			};
			const FPointCase PointCases[] =
			{
				{ Points.InsideNearA0B0, Points.InsideNearA0B0, TEXT("point inside near the A0-B0 edge") },
				{ Points.InsideNearA1B1, Points.InsideNearA1B1, TEXT("point inside near the A1-B1 edge") },
				{ Points.OutsideNearA0B0, Points.MiddleOfA0B0, TEXT("point outside near the A0-B0 edge") },
			};

			for (const FPointCase& PointCase : PointCases)
			{
				dtReal Closest[3];
				TestTrue(*FString::Printf(TEXT("%s: closestPointOnPoly should succeed for the %s"), Name, PointCase.PointName),
					dtStatusSucceed(Environment.NavQuery->closestPointOnPoly(Part.Ref, PointCase.Point.Pos, Closest)));
				TestTrue(*FString::Printf(TEXT("%s: closest point on the part to the %s should be %s, got %s"),
					Name, PointCase.PointName, *ToString(PointCase.ExpectedClosest.Pos), *ToString(Closest)),
					AreEqual2D(Closest, PointCase.ExpectedClosest.Pos, 1.));
			}
		});
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshSegmentLinkPoly_ClosestPointOnPolyBoundary,
	"System.Navigation.NavMesh.SegmentLinkPoly.ClosestPointOnPolyBoundary",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshSegmentLinkPoly_ClosestPointOnPolyBoundary::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshSegmentLinkPolyTest;

	return RunOnParts(*this, [this](FSegmentLinkPolyTestEnvironment& Environment, const FSegmentPart& Part, const TCHAR* Name)
		{
			// Points inside the poly are returned as is, points outside are moved on the closest edge.
			const FPartPoints Points(Part);
			struct FPointCase
			{
				const FTestPoint& Point;
				const FTestPoint& ExpectedClosest;
				const TCHAR* PointName;
			};
			const FPointCase PointCases[] =
			{
				{ Points.InsideNearA0B0, Points.InsideNearA0B0, TEXT("point inside near the A0-B0 edge") },
				{ Points.InsideNearA1B1, Points.InsideNearA1B1, TEXT("point inside near the A1-B1 edge") },
				{ Points.OutsideNearA0B0, Points.MiddleOfA0B0, TEXT("point outside near the A0-B0 edge") },
			};

			for (const FPointCase& PointCase : PointCases)
			{
				dtReal Closest[3];
				TestTrue(*FString::Printf(TEXT("%s: closestPointOnPolyBoundary should succeed for the %s"), Name, PointCase.PointName),
					dtStatusSucceed(Environment.NavQuery->closestPointOnPolyBoundary(Part.Ref, PointCase.Point.Pos, Closest)));
				TestTrue(*FString::Printf(TEXT("%s: closest point on the part boundary to the %s should be %s, got %s"),
					Name, PointCase.PointName, *ToString(PointCase.ExpectedClosest.Pos), *ToString(Closest)),
					AreEqual2D(Closest, PointCase.ExpectedClosest.Pos, 1.));
			}
		});
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshSegmentLinkPoly_ProjectedPointOnPoly,
	"System.Navigation.NavMesh.SegmentLinkPoly.ProjectedPointOnPoly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshSegmentLinkPoly_ProjectedPointOnPoly::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshSegmentLinkPolyTest;

	return RunOnParts(*this, [this](FSegmentLinkPolyTestEnvironment& Environment, const FSegmentPart& Part, const TCHAR* Name)
		{
			// projectedPointOnPoly only succeeds for points inside the poly.
			const FPartPoints Points(Part);
			struct FPointCase
			{
				const FTestPoint& Point;
				const TCHAR* PointName;
				bool bExpectedSuccess;
			};
			const FPointCase PointCases[] =
			{
				{ Points.Center, TEXT("center"), true },
				{ Points.InsideNearA0B0, TEXT("point inside near the A0-B0 edge"), true },
				{ Points.InsideNearA1B1, TEXT("point inside near the A1-B1 edge"), true },
				{ Points.OutsideNearA0B0, TEXT("point outside near the A0-B0 edge"), false },
			};

			for (const FPointCase& PointCase : PointCases)
			{
				dtReal Projected[3];
				const bool bSuccess = dtStatusSucceed(Environment.NavQuery->projectedPointOnPoly(Part.Ref, PointCase.Point.Pos, Projected));
				TestEqual(*FString::Printf(TEXT("%s: projectedPointOnPoly should %s for the %s %s"),
					Name, PointCase.bExpectedSuccess ? TEXT("succeed") : TEXT("fail"), PointCase.PointName, *ToString(PointCase.Point.Pos)),
					bSuccess, PointCase.bExpectedSuccess);
			}
		});
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshSegmentLinkPoly_FindRandomPointInPoly,
	"System.Navigation.NavMesh.SegmentLinkPoly.FindRandomPointInPoly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshSegmentLinkPoly_FindRandomPointInPoly::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::NavMeshSegmentLinkPolyTest;

	return RunOnParts(*this, [this](FSegmentLinkPolyTestEnvironment& Environment, const FSegmentPart& Part, const TCHAR* Name)
		{
			// The part is split in 4 triangles by its diagonals, the random points must be in the part and in all of them.
			const FPartPoints Points(Part);
			dtReal Contour[4 * 3];
			dtVcopy(&Contour[0], Part.A0);
			dtVcopy(&Contour[3], Part.A1);
			dtVcopy(&Contour[6], Part.B1);
			dtVcopy(&Contour[9], Part.B0);

			struct FTriangle
			{
				const dtReal* V0;
				const dtReal* V1;
				const TCHAR* TriangleName;
				int32 NumPoints = 0;
			};
			FTriangle Triangles[] =
			{
				{ Part.A0, Part.B0, TEXT("A0-B0 side") },
				{ Part.B0, Part.B1, TEXT("B side") },
				{ Part.B1, Part.A1, TEXT("A1-B1 side") },
				{ Part.A1, Part.A0, TEXT("A side") },
			};

			RandomStream.Initialize(1234);
			constexpr int32 NumRandomPoints = 400;
			int32 NumPointsOutside = 0;
			for (int32 PointIndex = 0; PointIndex < NumRandomPoints; ++PointIndex)
			{
				dtReal RandomPoint[3];
				if (!TestTrue(*FString::Printf(TEXT("%s: findRandomPointInPoly should succeed"), Name),
					dtStatusSucceed(Environment.NavQuery->findRandomPointInPoly(Part.Ref, &RandomFloat, RandomPoint))))
				{
					return;
				}

				if (!IsPointInPolygon2D(RandomPoint, Contour, 4))
				{
					++NumPointsOutside;
				}

				for (FTriangle& Triangle : Triangles)
				{
					dtReal TriangleVerts[3 * 3];
					dtVcopy(&TriangleVerts[0], Triangle.V0);
					dtVcopy(&TriangleVerts[3], Triangle.V1);
					dtVcopy(&TriangleVerts[6], Points.Center.Pos);
					if (IsPointInPolygon2D(RandomPoint, TriangleVerts, 3))
					{
						++Triangle.NumPoints;
						break;
					}
				}
			}

			TestEqual(*FString::Printf(TEXT("%s: random points outside the part"), Name), NumPointsOutside, 0);
			for (const FTriangle& Triangle : Triangles)
			{
				TestTrue(*FString::Printf(TEXT("%s: random points should be found on the %s of the part (%d of %d)"),
					Name, Triangle.TriangleName, Triangle.NumPoints, NumRandomPoints), Triangle.NumPoints > 0);
			}
		});
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR && WITH_NAVMESH_SEGMENT_LINKS
