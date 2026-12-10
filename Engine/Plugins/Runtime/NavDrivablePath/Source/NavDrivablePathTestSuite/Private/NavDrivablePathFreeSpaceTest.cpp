// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Math/NumericLimits.h"
#include "NavDrivablePathArcPath.h"
#include "NavDrivablePathDubins.h"
#include "NavDrivablePathFreeSpace.h"
#include "NavDrivablePathPlanarGeometry.h"
#include "NavDrivablePathTestFragmentation.h"
#include "NavDrivablePathTestGrid.h"
#include "NavDrivablePathTestNavMesh.h"
#include "NavDrivablePathTestScenario.h"
#include "NavDrivablePathTestsCommon.h"

namespace UE::NavDrivablePath::Test
{
	namespace
	{
		/** Containment tolerance of the free spaces, and the slack of the assertions that compare against exact geometry. */
		constexpr double FreeSpaceTolerance = 1e-9;

		/** Slack of an assertion against a value with a square root in it. */
		constexpr double FreeSpaceRootTolerance = 1e-6;

		/** Bucket size of the free spaces built on the preset maps: the turn radius they are drawn for, as FPolygonFreeSpace asks. */
		constexpr double BucketSizeInCells = Maps::TurnRadiusInCells;

		/** Bucket size of the hand-built free spaces, and the range their routes build out to. */
		constexpr double HandBuiltBucketSize = 10.;
		constexpr double HandBuiltRouteRange = 12.;

		/** Least distance from a free-space polygon to any segment of the route. */
		double DistanceToRoute(const FPolygonFreeSpace::FPoly& Poly, const TConstArrayView<FVector2D> Route)
		{
			double Best = TNumericLimits<double>::Max();
			for (int32 Index = 0; Index + 1 < Route.Num(); ++Index)
			{
				Best = FMath::Min(Best, Planar::DistancePolygonToSegment(Poly.Vertices2D, Poly.HalfPlanes, Route[Index], Route[Index + 1]));
			}

			return Best;
		}
	}

	struct FNavDrivablePathTest_FreeSpacePolygonsWithinRangeOfTheRouteJoin : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FTestScenario Scenario;
			AITEST_TRUE("a corridor exists", TryBuildScenario(Maps::MakeTownBlocks(), Maps::AgentRadiusInCells, nullptr, Scenario));
			constexpr double RangeInCells = 6.;
			FPolygonFreeSpace FreeSpace(BucketSizeInCells, FreeSpaceTolerance);
			AITEST_TRUE("the free space builds"
				, MakeFreeSpaceAlongRoute(Scenario.Mesh, Scenario.Corridor.Polys, Scenario.Route, RangeInCells, FreeSpace));
			AITEST_TRUE("more polygons than the corridor", FreeSpace.NumPolys() > Scenario.Corridor.Polys.Num());
			AITEST_TRUE("fewer polygons than the mesh", FreeSpace.NumPolys() < Scenario.Mesh.Polys.Num());
			for (const int32 PolyIndex : Scenario.Corridor.Polys)
			{
				AITEST_TRUE("the corridor polygon center is inside", FreeSpace.Contains(Scenario.Mesh.Polys[PolyIndex].Center));
			}

			for (int32 PolyIndex = 0; PolyIndex < FreeSpace.NumPolys(); ++PolyIndex)
			{
				AITEST_TRUE("every polygon lies within the range of the route"
					, DistanceToRoute(FreeSpace.GetPoly(PolyIndex), Scenario.Route) <= RangeInCells + FreeSpaceTolerance);
			}

			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_FreeSpacePolygonsWithinRangeOfTheRouteJoin
		, "System.AI.NavDrivablePath.FreeSpace.PolygonsWithinRangeOfTheRouteJoin");

	struct FNavDrivablePathTest_FreeSpaceDropsTheStackedLayerAndTheFarPolygon : FAITestBase
	{
		virtual bool InstantTest() override
		{
			// A road of two polygons, a bridge over the join at Z = 300 that overlaps both in XY, and a side lot beyond the range.
			FHandBuiltMesh Mesh;
			const int32 RoadA = Mesh.AddRectangle(0., 0., 10., 10., 0.);
			const int32 RoadB = Mesh.AddRectangle(10., 0., 20., 10., 0.);
			const int32 Bridge = Mesh.AddRectangle(5., 2., 15., 8., 300.);
			const int32 SideLot = Mesh.AddRectangle(5., 20., 15., 30., 0.);
			Mesh.Links = { { RoadA, RoadB }, { RoadA, Bridge }, { RoadB, Bridge }, { RoadA, SideLot } };
			const FVector2D Route[2] = { FVector2D(1., 5.), FVector2D(19., 5.) };

			FPolygonFreeSpace FreeSpace(HandBuiltBucketSize, FreeSpaceTolerance);
			AITEST_TRUE("the free space builds", Mesh.TryBuild({ RoadA }, Route, HandBuiltRouteRange, FreeSpace));
			AITEST_EQUAL("the bridge and the far lot are dropped", FreeSpace.NumPolys(), 2);
			AITEST_TRUE("the road continues past the join", FreeSpace.Contains(FVector2D(15., 5.)));
			AITEST_FALSE("the side lot is not free space", FreeSpace.Contains(FVector2D(10., 25.)));
			AITEST_FALSE("a corridor over its own bridge fails the build", Mesh.TryBuild({ RoadA, Bridge }, Route, HandBuiltRouteRange, FreeSpace));
			AITEST_EQUAL("and leaves no polygon", FreeSpace.NumPolys(), 0);

			// Within range, a polygon that does not overlap joins; a lone seed joins whatever its distance.
			Mesh.Polys[SideLot] = { FVector(5., 10., 0.), FVector(15., 10., 0.), FVector(15., 14., 0.), FVector(5., 14., 0.) };
			AITEST_TRUE("the free space builds again", Mesh.TryBuild({ RoadA }, Route, HandBuiltRouteRange, FreeSpace));
			AITEST_EQUAL("the moved lot joins", FreeSpace.NumPolys(), 3);
			const FVector2D FarRoute[2] = { FVector2D(100., 100.), FVector2D(110., 100.) };
			AITEST_TRUE("a seed joins whatever its distance", Mesh.TryBuild({ SideLot }, FarRoute, 0.5, FreeSpace) && FreeSpace.NumPolys() == 1);
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_FreeSpaceDropsTheStackedLayerAndTheFarPolygon
		, "System.AI.NavDrivablePath.FreeSpace.DropsTheStackedLayerAndTheFarPolygon");

	struct FNavDrivablePathTest_FreeSpaceContainsPathsAcrossTheUnionAndRejectsBlockedOnes : FAITestBase
	{
		virtual bool InstantTest() override
		{
			// An L of two rectangles that share the edge x = 20 between y = 0 and y = 10.
			FPolygonFreeSpace FreeSpace(HandBuiltBucketSize, FreeSpaceTolerance);
			AddRectangle(FreeSpace, 0., 0., 20., 10.);
			AddRectangle(FreeSpace, 20., 0., 30., 40.);
			AITEST_TRUE("the shared edge is inside", FreeSpace.Contains(FVector2D(20., 5.)));
			AITEST_FALSE("the corner outside the L is not", FreeSpace.Contains(FVector2D(10., 20.)));
			AITEST_TRUE("a straight across the shared edge is inside"
				, FreeSpace.IsArcPathInside(MakeStraightPath(FVector2D(2., 5.), FVector2D(28., 5.))));
			AITEST_TRUE("a straight up the second rectangle is inside"
				, FreeSpace.IsArcPathInside(MakeStraightPath(FVector2D(25., 2.), FVector2D(25., 38.))));
			AITEST_FALSE("a straight through the missing corner is not"
				, FreeSpace.IsArcPathInside(MakeStraightPath(FVector2D(2., 5.), FVector2D(28., 35.))));
			const FDirectedLocation2D Start(FVector2D(15., 5.), 0.);
			AITEST_TRUE("a quarter turn of radius 4 stays inside the first rectangle"
				, FreeSpace.IsArcPathInside(MakeSinglePrimitivePath(Start, EArcPathPrimitive::TurnLeft, 2. * UE_DOUBLE_PI, 4.)));
			AITEST_FALSE("a quarter turn of radius 8 leaves it"
				, FreeSpace.IsArcPathInside(MakeSinglePrimitivePath(Start, EArcPathPrimitive::TurnLeft, 4. * UE_DOUBLE_PI, 8.)));
			AITEST_FALSE("a path outside every box is not inside"
				, FreeSpace.IsArcPathInside(MakeStraightPath(FVector2D(50., 50.), FVector2D(60., 50.))));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_FreeSpaceContainsPathsAcrossTheUnionAndRejectsBlockedOnes
		, "System.AI.NavDrivablePath.FreeSpace.ContainsPathsAcrossTheUnionAndRejectsBlockedOnes");

	struct FNavDrivablePathTest_FreeSpaceProbeReportsTheDistanceAndTheWall : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FPolygonFreeSpace FreeSpace(HandBuiltBucketSize, FreeSpaceTolerance);
			AddRectangle(FreeSpace, 0., 0., 20., 10.);
			AddRectangle(FreeSpace, 20., 0., 40., 10.);
			const FProbeResult Up = FreeSpace.Probe(FVector2D(10., 5.), FVector2D(0., 1.), 20.);
			AITEST_TRUE("the wall at y = 10 is 5 away", FMath::IsNearlyEqual(Up.Distance, 5., FreeSpaceTolerance));
			AITEST_TRUE("its normal points back at the probe"
				, Up.WallNormal.IsSet() && Up.WallNormal.GetValue().Equals(FVector2D(0., -1.), FreeSpaceTolerance));

			const FProbeResult Across = FreeSpace.Probe(FVector2D(10., 5.), FVector2D(1., 0.), 100.);
			AITEST_TRUE("the shared edge does not stop the probe", FMath::IsNearlyEqual(Across.Distance, 30., FreeSpaceTolerance));
			AITEST_TRUE("the far wall's normal is reported"
				, Across.WallNormal.IsSet() && Across.WallNormal.GetValue().Equals(FVector2D(-1., 0.), FreeSpaceTolerance));

			const FProbeResult ToRange = FreeSpace.Probe(FVector2D(10., 5.), FVector2D(1., 0.), 4.);
			AITEST_TRUE("a probe that ends in free space returns its range", FMath::IsNearlyEqual(ToRange.Distance, 4., FreeSpaceTolerance));
			AITEST_FALSE("with no wall", ToRange.WallNormal.IsSet());

			const FProbeResult Outside = FreeSpace.Probe(FVector2D(50., 5.), FVector2D(1., 0.), 4.);
			AITEST_TRUE("a probe from outside finds no free distance", Outside.Distance == 0.);

			const FVector2D Diagonal = FVector2D(1., 1.).GetSafeNormal();
			const FProbeResult ThroughVertex = FreeSpace.Probe(FVector2D(35., 5.), Diagonal, 20.);
			AITEST_TRUE("the corner at (40, 10) ends the probe"
				, FMath::IsNearlyEqual(ThroughVertex.Distance, 5. * UE_DOUBLE_SQRT_2, FreeSpaceRootTolerance));
			AITEST_FALSE("a vertex names no single wall", ThroughVertex.WallNormal.IsSet());

			// A gap thinner than any sampling step between two polygons is still a wall.
			FPolygonFreeSpace Sliver(HandBuiltBucketSize, FreeSpaceTolerance);
			AddRectangle(Sliver, 0., 0., 10., 10.);
			AddRectangle(Sliver, 10.001, 0., 20., 10.);
			const FProbeResult AtGap = Sliver.Probe(FVector2D(5., 5.), FVector2D(1., 0.), 20.);
			AITEST_TRUE("the probe stops at the gap", FMath::IsNearlyEqual(AtGap.Distance, 5., FreeSpaceTolerance));
			AITEST_TRUE("the gap's near edge is the wall"
				, AtGap.WallNormal.IsSet() && AtGap.WallNormal.GetValue().Equals(FVector2D(-1., 0.), FreeSpaceTolerance));

			// A probe that ends within the tolerance of a wall is free to its range; one that ends past the tolerance stops at the wall.
			constexpr double WideTolerance = 1.;
			FPolygonFreeSpace Tolerant(HandBuiltBucketSize, WideTolerance);
			AddRectangle(Tolerant, 0., 0., 10., 10.);
			AITEST_TRUE("a probe ending inside the tolerance returns its range"
				, FMath::IsNearlyEqual(Tolerant.Probe(FVector2D(5., 5.), FVector2D(1., 0.), 5.5).Distance, 5.5, FreeSpaceTolerance));
			const FProbeResult PastTolerance = Tolerant.Probe(FVector2D(5., 5.), FVector2D(1., 0.), 6.5);
			AITEST_TRUE("a probe ending past the tolerance stops at the wall", FMath::IsNearlyEqual(PastTolerance.Distance, 5., FreeSpaceTolerance));
			AITEST_TRUE("which it reports"
				, PastTolerance.WallNormal.IsSet() && PastTolerance.WallNormal.GetValue().Equals(FVector2D(-1., 0.), FreeSpaceTolerance));

			// A probe runs 0.7 under a polygon it never crosses, inside that polygon's tolerance until the polygon ends at x = 20.
			AddRectangle(Tolerant, 0., 10.5, 20., 20.);
			AITEST_TRUE("a probe alongside a polygon within the tolerance is free to its range"
				, FMath::IsNearlyEqual(Tolerant.Probe(FVector2D(5., 9.8), FVector2D(1., 0.), 14.).Distance, 14., FreeSpaceTolerance));
			const FProbeResult PastThePolygon = Tolerant.Probe(FVector2D(5., 9.8), FVector2D(1., 0.), 20.);
			AITEST_TRUE("and stops where that polygon ends", FMath::IsNearlyEqual(PastThePolygon.Distance, 15., FreeSpaceTolerance));
			AITEST_TRUE("at its far edge"
				, PastThePolygon.WallNormal.IsSet() && PastThePolygon.WallNormal.GetValue().Equals(FVector2D(-1., 0.), FreeSpaceTolerance));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_FreeSpaceProbeReportsTheDistanceAndTheWall
		, "System.AI.NavDrivablePath.FreeSpace.ProbeReportsTheDistanceAndTheWall");

	struct FNavDrivablePathTest_FreeSpaceSegmentCrossingsWalkTheBucketsAlongTheSegment : FAITestBase
	{
		virtual bool InstantTest() override
		{
			// A grid of cells around the origin filed in buckets of one unit, and the same grid in one bucket, which a crossing search scans
			// whole.
			constexpr int32 NumCellsPerSide = 20;
			constexpr double CellSize = 10.;
			constexpr double SmallBucketSize = 1.;
			constexpr double GridSize = NumCellsPerSide * CellSize;
			constexpr double GridMin = -GridSize / 2.;
			FPolygonFreeSpace SmallBuckets(SmallBucketSize, FreeSpaceTolerance);
			FPolygonFreeSpace OneBucket(GridSize, FreeSpaceTolerance);
			for (int32 Y = 0; Y < NumCellsPerSide; ++Y)
			{
				for (int32 X = 0; X < NumCellsPerSide; ++X)
				{
					const double X0 = GridMin + X * CellSize;
					const double Y0 = GridMin + Y * CellSize;
					AddRectangle(SmallBuckets, X0, Y0, X0 + CellSize, Y0 + CellSize);
					AddRectangle(OneBucket, X0, Y0, X0 + CellSize, Y0 + CellSize);
				}
			}

			// A diagonal across the grid that passes through no cell corner.
			const FVector2D A(GridMin + 0.5, GridMin + 0.3);
			const FVector2D B(GridMin + GridSize - 0.5, GridMin + GridSize - 0.9);
			Planar::FBoundaryCrossings AlongBuckets;
			SmallBuckets.AppendSegmentCrossings(A, B, AlongBuckets);
			Planar::FBoundaryCrossings OverEveryPoly;
			OneBucket.AppendSegmentCrossings(A, B, OverEveryPoly);
			AlongBuckets.Sort();
			OverEveryPoly.Sort();
			// Each of the shared cell edges the diagonal crosses, one per inner grid line each way, counts once per cell on either side.
			AITEST_EQUAL("the diagonal crosses each shared edge from both sides", OverEveryPoly.Num(), 2 * 2 * (NumCellsPerSide - 1));
			AITEST_EQUAL("the bucket walk finds as many crossings as the scan of every polygon", AlongBuckets.Num(), OverEveryPoly.Num());
			for (int32 Index = 0; Index < AlongBuckets.Num() && Index < OverEveryPoly.Num(); ++Index)
			{
				AITEST_TRUE("at the same parameters", FMath::IsNearlyEqual(AlongBuckets[Index], OverEveryPoly[Index], FreeSpaceTolerance));
			}

			const int32 Cell = SmallBuckets.FindPolyContaining(FVector2D(GridMin + 5., GridMin + 5.));
			AITEST_TRUE("a cell holds its center", Cell != INDEX_NONE);
			AITEST_TRUE("the diagonal crosses the first cell", SmallBuckets.DoesSegmentCrossPoly(Cell, A, B));
			AITEST_FALSE("a segment beside the cell does not cross it"
				, SmallBuckets.DoesSegmentCrossPoly(Cell, FVector2D(GridMin + 15., GridMin), FVector2D(GridMin + 15., GridMin + GridSize)));
			AITEST_FALSE("nor does one inside it"
				, SmallBuckets.DoesSegmentCrossPoly(Cell, FVector2D(GridMin + 2., GridMin + 2.), FVector2D(GridMin + 8., GridMin + 8.)));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_FreeSpaceSegmentCrossingsWalkTheBucketsAlongTheSegment
		, "System.AI.NavDrivablePath.FreeSpace.SegmentCrossingsWalkTheBucketsAlongTheSegment");

	struct FNavDrivablePathTest_FreeSpaceContainsMatchesTheMeshOnFragments : FAITestBase
	{
		virtual bool InstantTest() override
		{
			constexpr int32 MinFragmentCount = 200;
			constexpr uint32 Seed = 11;
			constexpr int32 NumSamples = 3000;
			// Each side of the mesh boundary must get at least MinSamplesPerSide samples.
			constexpr int32 MinSamplesPerSide = NumSamples / 6;
			FFragmentParams Fragments;
			Fragments.TargetArea = 10.;
			const FTestMap Map = Maps::MakeTownBlocks();
			FTestScenario Scenario;
			AITEST_TRUE("a corridor exists", TryBuildScenario(Map, Maps::AgentRadiusInCells, &Fragments, Scenario));
			AITEST_TRUE("the mesh is fragmented", Scenario.Mesh.Polys.Num() > MinFragmentCount);
			for (const FTestNavMesh::FPoly& Poly : Scenario.Mesh.Polys)
			{
				AITEST_TRUE("a polygon's worth of vertices up to the cap"
					, Poly.Vertices2D.Num() >= Planar::MinPolygonVertexCount && Poly.Vertices2D.Num() <= Fragments.MaxVertices);
			}

			// Checks that the box grid indexes every polygon: a bucket miss would show as a point the mesh holds and the free space denies.
			FPolygonFreeSpace FreeSpace(BucketSizeInCells, FreeSpaceTolerance);
			MakeFreeSpace(Scenario.Mesh, FreeSpace);
			FDeterministicRandom Random(Seed);
			int32 NumInside = 0;
			for (int32 Sample = 0; Sample < NumSamples; ++Sample)
			{
				const double X = Random.Next() * Map.Grid.NumColumns * Map.Grid.CellSize;
				const double Y = Random.Next() * Map.Grid.NumRows * Map.Grid.CellSize;
				const FVector2D Point(X, Y);
				const bool bOnMesh = Scenario.Mesh.FindPolyContaining(Point, FreeSpaceTolerance) != INDEX_NONE;
				NumInside += bOnMesh ? 1 : 0;
				AITEST_EQUAL("the free space agrees with the mesh", FreeSpace.Contains(Point), bOnMesh);
			}

			AITEST_TRUE("the samples hit both sides", NumInside > MinSamplesPerSide && NumInside < NumSamples - MinSamplesPerSide);
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_FreeSpaceContainsMatchesTheMeshOnFragments
		, "System.AI.NavDrivablePath.FreeSpace.ContainsMatchesTheMeshOnFragments");

	namespace
	{
		/** The definition IsArcPathInside computes lazily: every primitive is covered by its inside intervals over every polygon. */
		bool IsArcPathInsideExhaustive(const FPolygonFreeSpace& FreeSpace, const FArcPath& Path)
		{
			Planar::FParameterIntervals Intervals;
			FDirectedLocation2D State = Path.Start;
			for (const FArcPath::FPrimitive& Primitive : Path.Primitives)
			{
				const FArcPath::FPrimitiveGeometry Geometry(State, Primitive);
				Intervals.Reset();
				for (int32 PolyIndex = 0; PolyIndex < FreeSpace.NumPolys(); ++PolyIndex)
				{
					const Planar::FHalfPlanes& HalfPlanes = FreeSpace.GetPoly(PolyIndex).HalfPlanes;
					if (Geometry.bIsStraight)
					{
						Planar::AppendSegmentInsideIntervals(Geometry.Start, Geometry.End.Location, HalfPlanes, FreeSpace.GetTolerance(), Intervals);
					}
					else
					{
						Planar::AppendArcInsideIntervals(Geometry.Arc, HalfPlanes, FreeSpace.GetTolerance(), Intervals);
					}
				}

				if (!DoIntervalsCoverUnitInterval(Intervals))
				{
					return false;
				}

				State = Geometry.End;
			}

			return true;
		}

		/** Draws a state on the mesh with a random heading; false after MaxStateDraws draws off the mesh. */
		bool TryDrawStateOnMesh(const FTestNavMesh& Mesh, const FTestGrid& Grid, FDeterministicRandom& InOutRandom, FDirectedLocation2D& OutState)
		{
			constexpr int32 MaxStateDraws = 100;
			for (int32 Draw = 0; Draw < MaxStateDraws; ++Draw)
			{
				const double X = InOutRandom.Next() * Grid.NumColumns * Grid.CellSize;
				const double Y = InOutRandom.Next() * Grid.NumRows * Grid.CellSize;
				const double Heading = InOutRandom.Next() * UE_DOUBLE_TWO_PI;
				OutState = FDirectedLocation2D(FVector2D(X, Y), Heading);
				if (Mesh.FindPolyContaining(OutState.Location, FreeSpaceTolerance) != INDEX_NONE)
				{
					return true;
				}
			}

			return false;
		}
	}

	struct FNavDrivablePathTest_FreeSpaceSweepMatchesTheExhaustiveCover : FAITestBase
	{
		virtual bool InstantTest() override
		{
			// Rectangles, then fragments of two sizes: the fragments have acute vertices, where the tolerance reaches past a polygon's box.
			constexpr int32 NumFragmentChoices = 3;
			FFragmentParams Fragments;
			const FFragmentParams* const FragmentChoices[NumFragmentChoices] = { nullptr, &Fragments, &Fragments };
			const double TargetAreas[NumFragmentChoices] = { 0., 30., 10. };
			const double Radii[2] = { Maps::TurnRadiusInCells, 2. };
			constexpr int32 NumPairsPerChoice = 150;
			constexpr uint32 FirstChoiceSeed = 2026;
			constexpr int32 MinWordsTested = 3000;
			// Each answer must cover at least 1 / MinAnswerShareDivisor of the words.
			constexpr int32 MinAnswerShareDivisor = 20;
			int32 NumWords = 0;
			int32 NumInside = 0;
			for (int32 Choice = 0; Choice < NumFragmentChoices; ++Choice)
			{
				Fragments.TargetArea = TargetAreas[Choice];
				const FTestMap Map = Maps::MakeTownBlocks();
				FTestScenario Scenario;
				AITEST_TRUE("a corridor exists", TryBuildScenario(Map, Maps::AgentRadiusInCells, FragmentChoices[Choice], Scenario));
				FPolygonFreeSpace FreeSpace(BucketSizeInCells, FreeSpaceTolerance);
				MakeFreeSpace(Scenario.Mesh, FreeSpace);
				// The indexed boxes stop one cell past a polygon, so the sweep is exact: the tolerance reaches at most 1e6 times 1e-9, within a cell.
				FDeterministicRandom Random(FirstChoiceSeed + Choice);
				TArray<FArcPath, TInlineAllocator<Dubins::MaxWords>> Words;
				for (int32 Pair = 0; Pair < NumPairsPerChoice; ++Pair)
				{
					FDirectedLocation2D From;
					FDirectedLocation2D To;
					if (!TryDrawStateOnMesh(Scenario.Mesh, Map.Grid, Random, From) || !TryDrawStateOnMesh(Scenario.Mesh, Map.Grid, Random, To))
					{
						continue;
					}

					for (const double Radius : Radii)
					{
						SolveAllWords(From, To, Radius, Words);
						for (const FArcPath& Word : Words)
						{
							const bool bExhaustive = IsArcPathInsideExhaustive(FreeSpace, Word);
							AITEST_EQUAL("the sweep agrees with the exhaustive cover", FreeSpace.IsArcPathInside(Word), bExhaustive);
							++NumWords;
							NumInside += bExhaustive ? 1 : 0;
						}
					}
				}
			}

			AITEST_TRUE("words were tested", NumWords > MinWordsTested);
			AITEST_TRUE("both answers occurred"
				, NumInside > NumWords / MinAnswerShareDivisor && NumInside < NumWords - NumWords / MinAnswerShareDivisor);
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_FreeSpaceSweepMatchesTheExhaustiveCover
		, "System.AI.NavDrivablePath.FreeSpace.SweepMatchesTheExhaustiveCover");

	struct FNavDrivablePathTest_FreeSpaceSlopeCorrectedRadiusFollowsTheSteepestPolygonUnderThePath : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FPolygonFreeSpace FreeSpace(HandBuiltBucketSize, FreeSpaceTolerance);
			AddRectangle(FreeSpace, 0., 0., 10., 10.);
			// Adds a ramp climbing 45 degrees along X.
			const FVector Ramp[4] = { FVector(10., 0., 0.), FVector(20., 0., 10.), FVector(20., 10., 10.), FVector(10., 10., 0.) };
			FreeSpace.AddPoly(Ramp);
			const double Radius = 6.;
			AITEST_TRUE("a path over the flat polygon keeps its radius"
				, FMath::IsNearlyEqual(FreeSpace.GetSlopeCorrectedRadius(MakeStraightPath(FVector2D(1., 5.), FVector2D(9., 5.)), Radius)
					, Radius
					, FreeSpaceTolerance));
			AITEST_TRUE("a path over the ramp divides by cos 45"
				, FMath::IsNearlyEqual(FreeSpace.GetSlopeCorrectedRadius(MakeStraightPath(FVector2D(11., 5.), FVector2D(19., 5.)), Radius)
					, Radius * UE_DOUBLE_SQRT_2
					, FreeSpaceRootTolerance));
			AITEST_TRUE("a path over both takes the steeper"
				, FMath::IsNearlyEqual(FreeSpace.GetSlopeCorrectedRadius(MakeStraightPath(FVector2D(1., 5.), FVector2D(19., 5.)), Radius)
					, Radius * UE_DOUBLE_SQRT_2
					, FreeSpaceRootTolerance));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_FreeSpaceSlopeCorrectedRadiusFollowsTheSteepestPolygonUnderThePath
		, "System.AI.NavDrivablePath.FreeSpace.SlopeCorrectedRadiusFollowsTheSteepestPolygonUnderThePath");

	namespace
	{
		bool HasWall(const TConstArrayView<FWall> Walls, const FVector2D& A, const FVector2D& B)
		{
			for (const FWall& Wall : Walls)
			{
				if ((Wall.Start.Equals(A, FreeSpaceTolerance) && Wall.End.Equals(B, FreeSpaceTolerance))
					|| (Wall.Start.Equals(B, FreeSpaceTolerance) && Wall.End.Equals(A, FreeSpaceTolerance)))
				{
					return true;
				}
			}

			return false;
		}
	}

	struct FNavDrivablePathTest_FreeSpaceWallsAreTheEdgesWithoutAKeptPortal : FAITestBase
	{
		virtual bool InstantTest() override
		{
			// A road of two rectangles, two half-height rectangles against the road's end (a T-junction on that edge), a side
			// room off the road's second half, a bridge over the road at Z = 300, and a lot touching the road's top edge without a link.
			FHandBuiltMesh Mesh;
			const int32 RoadA = Mesh.AddRectangle(0., 0., 10., 10., 0.);
			const int32 RoadB = Mesh.AddRectangle(10., 0., 20., 10., 0.);
			const int32 LowerEnd = Mesh.AddRectangle(20., 0., 30., 5., 0.);
			const int32 UpperEnd = Mesh.AddRectangle(20., 5., 30., 10., 0.);
			const int32 SideRoom = Mesh.AddRectangle(10., 10., 20., 20., 0.);
			const int32 Bridge = Mesh.AddRectangle(5., 2., 15., 8., 300.);
			Mesh.AddRectangle(0., 10., 10., 20., 0.);
			Mesh.Links = { { RoadA, RoadB }, { RoadB, LowerEnd }, { RoadB, UpperEnd }, { LowerEnd, UpperEnd }, { RoadB, SideRoom }
				, { RoadA, Bridge }, { RoadB, Bridge } };
			const FVector2D Route[2] = { FVector2D(1., 5.), FVector2D(29., 5.) };

			// The band-first params keep the walls; the radius is the bucket size the mesh was drawn for.
			FNavDrivablePathPlanParams Params;
			Params.MinTurnRadius = static_cast<float>(HandBuiltBucketSize);
			Params.ContainmentTolerance = static_cast<float>(FreeSpaceTolerance);
			Params.bBandFirstAttempt = true;
			FPolygonFreeSpace FreeSpace(Params);
			AITEST_TRUE("the free space builds", Mesh.TryBuild({ RoadA }, Route, HandBuiltRouteRange, FreeSpace));
			AITEST_EQUAL("the bridge and the unlinked lot are not free space", FreeSpace.NumPolys(), 5);

			const TConstArrayView<FWall> Walls = FreeSpace.GetWalls();
			AITEST_EQUAL("eleven edge pieces are walls", Walls.Num(), 11);
			AITEST_TRUE("the road's outer edges are walls"
				, HasWall(Walls, FVector2D(0., 0.), FVector2D(10., 0.)) && HasWall(Walls, FVector2D(0., 10.), FVector2D(10., 10.))
					&& HasWall(Walls, FVector2D(0., 0.), FVector2D(0., 10.)) && HasWall(Walls, FVector2D(10., 0.), FVector2D(20., 0.)));
			AITEST_TRUE("the end pieces' outer edges are walls"
				, HasWall(Walls, FVector2D(20., 0.), FVector2D(30., 0.)) && HasWall(Walls, FVector2D(30., 0.), FVector2D(30., 5.))
					&& HasWall(Walls, FVector2D(30., 5.), FVector2D(30., 10.)) && HasWall(Walls, FVector2D(20., 10.), FVector2D(30., 10.)));
			AITEST_TRUE("the side room's outer edges are walls"
				, HasWall(Walls, FVector2D(10., 10.), FVector2D(10., 20.)) && HasWall(Walls, FVector2D(10., 20.), FVector2D(20., 20.))
					&& HasWall(Walls, FVector2D(20., 10.), FVector2D(20., 20.)));
			AITEST_FALSE("the edge into the side room is no wall", HasWall(Walls, FVector2D(10., 10.), FVector2D(20., 10.)));
			for (const FWall& Wall : Walls)
			{
				const bool bVertical = FMath::IsNearlyEqual(Wall.Start.X, Wall.End.X, FreeSpaceTolerance);
				const bool bBelowTheRoadTop = Wall.Start.Y < 10. - FreeSpaceTolerance || Wall.End.Y < 10. - FreeSpaceTolerance;
				const bool bOnAnInteriorLine = FMath::IsNearlyEqual(Wall.Start.X, 10., FreeSpaceTolerance)
					|| FMath::IsNearlyEqual(Wall.Start.X, 20., FreeSpaceTolerance);
				AITEST_FALSE("no wall lies on the shared edge at x = 10 or on the T-junction edge at x = 20 along the road"
					, bVertical && bBelowTheRoadTop && bOnAnInteriorLine);
				AITEST_FALSE("no wall lies on the edge the two end pieces share"
					, FMath::IsNearlyEqual(Wall.Start.Y, 5., FreeSpaceTolerance) && FMath::IsNearlyEqual(Wall.End.Y, 5., FreeSpaceTolerance));
			}

			// A free space built without the band collects no walls.
			FPolygonFreeSpace WithoutBand(Params.GetFreeSpaceBucketSize(), FreeSpaceTolerance);
			AITEST_TRUE("the free space builds again", Mesh.TryBuild({ RoadA }, Route, HandBuiltRouteRange, WithoutBand));
			AITEST_TRUE("without the band it keeps no walls", WithoutBand.GetWalls().IsEmpty());
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_FreeSpaceWallsAreTheEdgesWithoutAKeptPortal
		, "System.AI.NavDrivablePath.FreeSpace.WallsAreTheEdgesWithoutAKeptPortal");
}
