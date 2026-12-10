// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Containers/UnrealString.h"
#include "Math/Box2D.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "NavDrivablePathArcPath.h"
#include "NavDrivablePathBandFreeSpace.h"
#include "NavDrivablePathDubins.h"
#include "NavDrivablePathFreeSpace.h"
#include "NavDrivablePathPlanarGeometry.h"
#include "NavDrivablePathStationLattice.h"
#include "NavDrivablePathTestGrid.h"
#include "NavDrivablePathTestNavMesh.h"
#include "NavDrivablePathTestScenario.h"
#include "NavDrivablePathTestsCommon.h"
#include "NavDrivablePathTypes.h"
#include "Templates/Function.h"
#include "Templates/UnrealTemplate.h"

namespace UE::NavDrivablePath::Test
{
	namespace
	{
		/**
		 * The band's walls sit a tolerance outward and an oblique probe sees that offset magnified, so a band probe may exceed a
		 * polygon probe by this much.
		 */
		constexpr double ProbeSlack = 1e-3;

		/**
		 * The band's float wall test may disagree with the double one on a pair this close to flipping its answer: the float rounding of
		 * a coordinate is the band's extent times 2^-24, about 1e-5 on the test maps and the room, so this leaves a wide margin.
		 */
		constexpr double FloatDecisionSlack = 1e-3;

		/** Slack of the probe assertions on the hand-built rooms, on the distance and on the wall normal. */
		constexpr double BandProbeTolerance = 1e-6;

		/** Counts a point of the circle this close to the arc as on it when DistanceArcToSegment looks for a grazing contact. */
		constexpr double BandGrazingPointTolerance = 1e-6;

		/** Lattice words a test must have checked, so an empty lattice would fail it. */
		constexpr int32 BandMinWordsTested = 10000;

		/** Caps the disagreements the float-against-double test logs. */
		constexpr int32 BandMaxDisagreementsLogged = 3;

		/** Headings the room sweep tries at each location, evenly over the turn. */
		constexpr int32 BandSweepHeadings = 8;

		/** Turn radius and containment tolerance of the plan params for the hand-built rooms. */
		constexpr float BandRoomTurnRadius = 10.f;
		constexpr float BandRoomContainmentTolerance = 1e-9f;

		/** Containment tolerance of the pillar room, wide enough that the lean of the pillar's left face lies within it. */
		constexpr float PillarContainmentTolerance = 1.f;

		using FMakeTestMap = FTestMap (*)();

		/** Lists the preset maps the lattice tests run on: every one but the hairpin trap. */
		constexpr FMakeTestMap BandTestMaps[] =
		{
			&Maps::MakeOpenRoom, &Maps::MakeLCorridor, &Maps::MakeTownBlocks, &Maps::MakeZigzag, &Maps::MakeSliverStreet, &Maps::MakeDeadEndTurnaround
		};

		/** Plan params for the hand-built rooms, with the band first so the walls are kept. */
		FNavDrivablePathPlanParams MakeBandParams()
		{
			FNavDrivablePathPlanParams Params;
			Params.MinTurnRadius = BandRoomTurnRadius;
			Params.ContainmentTolerance = BandRoomContainmentTolerance;
			Params.bBandFirstAttempt = true;
			return Params;
		}

		/**
		 * Holds a room 40 by 10: a tooth hangs from the top wall over x 18 to 22 down to y = 8, an island fills x 28 to 30, y 4 to 6, and
		 * the route runs along y = 2 with the band cast Range out. Heading +X, the driver's right is +Y.
		 */
		struct FToothAndIslandRoom
		{
			static constexpr double Range = 12.;
			FHandBuiltMesh Mesh;
			FVector2D Route[2] = { FVector2D(2., 2.), FVector2D(38., 2.) };
			FNavDrivablePathPlanParams Params = MakeBandParams();
			FPolygonFreeSpace Polygons;
			FBandFreeSpace Band;

			FToothAndIslandRoom()
				: Polygons(Params)
				, Band(Polygons)
			{
			}

			/** False when the polygons or the band do not build. */
			bool Build()
			{
				const int32 West = Mesh.AddRectangle(0., 0., 18., 10., 0.);
				const int32 UnderTooth = Mesh.AddRectangle(18., 0., 22., 8., 0.);
				const int32 Middle = Mesh.AddRectangle(22., 0., 28., 10., 0.);
				const int32 SouthOfIsland = Mesh.AddRectangle(28., 0., 30., 4., 0.);
				const int32 NorthOfIsland = Mesh.AddRectangle(28., 6., 30., 10., 0.);
				const int32 East = Mesh.AddRectangle(30., 0., 40., 10., 0.);
				Mesh.Links = { { West, UnderTooth }, { UnderTooth, Middle }, { Middle, SouthOfIsland }, { Middle, NorthOfIsland }
					, { SouthOfIsland, East }, { NorthOfIsland, East } };
				return Mesh.TryBuild({ West }, Route, Range, Polygons) && Band.Build(Route, Range);
			}
		};

		/**
		 * A room 60 by 40 whose route turns toward +Y, the driver's right, by the 3-4-5 angle at (30, 10), with the band cast Range out.
		 * With bWithIsland an island fills x 27 to 28.5, y 12 to 13, at the inside of the corner.
		 */
		struct FCornerRoom
		{
			static constexpr double Range = 5.;
			/** Reach of the corner tests' probes, past Range so every probe ends on a wall. */
			static constexpr double ProbeRange = 10.;
			FHandBuiltMesh Mesh;
			FVector2D Route[3] = { FVector2D(10., 10.), FVector2D(30., 10.), FVector2D(46., 22.) };
			FNavDrivablePathPlanParams Params = MakeBandParams();
			FPolygonFreeSpace Polygons;
			FBandFreeSpace Band;

			FCornerRoom()
				: Polygons(Params)
				, Band(Polygons)
			{
			}

			/** False when the polygons or the band do not build. */
			bool Build(const bool bWithIsland)
			{
				if (bWithIsland)
				{
					const int32 West = Mesh.AddRectangle(0., 0., 27., 40., 0.);
					const int32 SouthOfIsland = Mesh.AddRectangle(27., 0., 28.5, 12., 0.);
					const int32 NorthOfIsland = Mesh.AddRectangle(27., 13., 28.5, 40., 0.);
					const int32 East = Mesh.AddRectangle(28.5, 0., 60., 40., 0.);
					Mesh.Links = { { West, SouthOfIsland }, { West, NorthOfIsland }, { SouthOfIsland, East }, { NorthOfIsland, East } };
				}
				else
				{
					Mesh.AddRectangle(0., 0., 60., 40., 0.);
				}

				return Mesh.TryBuild({ 0 }, Route, Range, Polygons) && Band.Build(Route, Range);
			}
		};

		/**
		 * A route that turns at the bottom-left corner of a pillar and runs on along its bottom face, with the band cast Range out. The
		 * pillar's left face leans in over its height, so a cast straight up from the corner runs inside the pillar within the room's
		 * tolerance; with bVerticalFace the face is vertical and the cast runs along it.
		 */
		struct FPillarCornerRoom
		{
			static constexpr double Range = 12.;
			FHandBuiltMesh Mesh;
			FVector2D Route[3] = { FVector2D(4., -6.), FVector2D(22., 0.), FVector2D(52., 0.) };
			FNavDrivablePathPlanParams Params = MakePillarParams();
			FPolygonFreeSpace Polygons;
			FBandFreeSpace Band;

			FPillarCornerRoom()
				: Polygons(Params)
				, Band(Polygons)
			{
			}

			static FNavDrivablePathPlanParams MakePillarParams()
			{
				FNavDrivablePathPlanParams PillarParams = MakeBandParams();
				PillarParams.ContainmentTolerance = PillarContainmentTolerance;
				return PillarParams;
			}

			/** False when the polygons or the band do not build. */
			bool Build(const bool bVerticalFace)
			{
				const double TopLeftX = bVerticalFace ? 22. : 20.;
				const int32 South = Mesh.AddRectangle(0., -10., 60., 0., 0.);
				Mesh.Polys.Add({ FVector(0., 0., 0.), FVector(22., 0., 0.), FVector(TopLeftX, 20., 0.), FVector(0., 20., 0.) });
				const int32 West = Mesh.Polys.Num() - 1;
				const int32 NorthWest = Mesh.AddRectangle(0., 20., TopLeftX, 30., 0.);
				const int32 NorthEast = Mesh.AddRectangle(TopLeftX, 20., 60., 30., 0.);
				const int32 East = Mesh.AddRectangle(40., 0., 60., 20., 0.);
				Mesh.Links = { { South, West }, { South, East }, { West, NorthWest }, { NorthWest, NorthEast }, { NorthEast, East } };
				return Mesh.TryBuild({ South }, Route, Range, Polygons) && Band.Build(Route, Range);
			}
		};

		/** Pairs of walls that cross away from both walls' ends; walls that meet end to end, as neighbors on the boundary do, are not counted. */
		int32 CountCrossingWallPairs(const TConstArrayView<FWall> Walls)
		{
			constexpr double EndParameter = 1e-6;
			int32 NumCrossing = 0;
			for (int32 First = 0; First < Walls.Num(); ++First)
			{
				for (int32 Second = First + 1; Second < Walls.Num(); ++Second)
				{
					double ParameterFirst = 0.;
					double ParameterSecond = 0.;
					const bool bCross = Planar::DoSegmentsIntersect(Walls[First].Start, Walls[First].End, Walls[Second].Start, Walls[Second].End
						, ParameterFirst, ParameterSecond);
					if (bCross && ParameterFirst > EndParameter && ParameterFirst < 1. - EndParameter
						&& ParameterSecond > EndParameter && ParameterSecond < 1. - EndParameter)
					{
						++NumCrossing;
					}
				}
			}

			return NumCrossing;
		}

		/** The double answer on the same walls: no primitive meets a wall near its box, by the Planar tests. */
		bool IsArcPathInsideReference(const TConstArrayView<FWall> Walls, const FArcPath& Path)
		{
			FDirectedLocation2D State = Path.Start;
			for (const FArcPath::FPrimitive& Primitive : Path.Primitives)
			{
				const FArcPath::FPrimitiveGeometry Geometry(State, Primitive);
				const FBox2D NearBounds = Geometry.Bounds.ExpandBy(FloatDecisionSlack);
				for (const FWall& Wall : Walls)
				{
					if (!Planar::GetSegmentBounds(Wall.Start, Wall.End).Intersect(NearBounds))
					{
						continue;
					}

					double PrimitiveParameter = 0.;
					double WallParameter = 0.;
					const bool bCrosses = Geometry.bIsStraight
						? Planar::DoSegmentsIntersect(Geometry.Start, Geometry.End.Location, Wall.Start, Wall.End, PrimitiveParameter, WallParameter)
						: DoesArcIntersectSegment(Geometry.Arc, Wall.Start, Wall.End);
					if (bCrosses)
					{
						return false;
					}
				}

				State = Geometry.End;
			}

			return true;
		}

		/** Distance from Point to the arc as a curve: radial within the sweep, else to the nearer end. */
		double DistancePointToArc(const FArc& Arc, const FVector2D& Point)
		{
			const FVector2D Offset = Point - Arc.Center;
			const double Angle = FMath::Atan2(Offset.Y, Offset.X);
			const double Relative = Planar::WrapToTwoPi(Arc.SweepAngle >= 0. ? Angle - Arc.StartAngle : Arc.StartAngle - Angle);
			if (Relative <= FMath::Abs(Arc.SweepAngle))
			{
				return FMath::Abs(Offset.Size() - Arc.Radius);
			}

			return FMath::Sqrt(FMath::Min(FVector2D::DistSquared(Point, Arc.Start), FVector2D::DistSquared(Point, Arc.End)));
		}

		/**
		 * How far the pair is from flipping its answer: the least of the segment's ends to the arc, the arc's ends to the segment, and
		 * the gap between the segment and the circle where it grazes, when the foot of the center lies on the segment.
		 */
		double DistanceArcToSegment(const FArc& Arc, const FVector2D& A, const FVector2D& B)
		{
			double Best = FMath::Min(FMath::Min(DistancePointToArc(Arc, A), DistancePointToArc(Arc, B))
				, FMath::Min(Planar::DistancePointToSegment(Arc.Start, A, B), Planar::DistancePointToSegment(Arc.End, A, B)));
			const FVector2D Delta = B - A;
			const double LengthSquared = Delta.SizeSquared();
			const double FootParameter = LengthSquared > 0. ? FVector2D::DotProduct(Arc.Center - A, Delta) / LengthSquared : -1.;
			if (FootParameter >= 0. && FootParameter <= 1.)
			{
				const FVector2D ToFoot = A + Delta * FootParameter - Arc.Center;
				const double FootDistance = ToFoot.Size();
				if (FootDistance > 0.)
				{
					const double Sides[2] = { 1., -1. };
					for (const double Side : Sides)
					{
						if (DistancePointToArc(Arc, Arc.Center + ToFoot * (Side * Arc.Radius / FootDistance)) < BandGrazingPointTolerance)
						{
							Best = FMath::Min(Best, FMath::Abs(FootDistance - Side * Arc.Radius));
						}
					}
				}
			}

			return Best;
		}

		/** How far the pair is from flipping its answer: the least end-to-other-segment distance, whether they cross or not. */
		double DistanceStraightToSegment(const FVector2D& Start, const FVector2D& End, const FVector2D& A, const FVector2D& B)
		{
			return FMath::Min(FMath::Min(Planar::DistancePointToSegment(Start, A, B), Planar::DistancePointToSegment(End, A, B))
				, FMath::Min(Planar::DistancePointToSegment(A, Start, End), Planar::DistancePointToSegment(B, Start, End)));
		}

		/**
		 * Returns how far the path is from flipping the wall test. When the reference crosses, the float test has to miss every crossing
		 * pair, so it is the largest distance over the pairs the double test says cross; else it is the least distance over every pair
		 * with a wall near a primitive's box, the closest the path comes to any wall.
		 */
		double FlipDistance(const TConstArrayView<FWall> Walls, const FArcPath& Path, const bool bReferenceCrosses)
		{
			double Best = bReferenceCrosses ? 0. : TNumericLimits<double>::Max();
			FDirectedLocation2D State = Path.Start;
			for (const FArcPath::FPrimitive& Primitive : Path.Primitives)
			{
				const FArcPath::FPrimitiveGeometry Geometry(State, Primitive);
				const FBox2D NearBounds = Geometry.Bounds.ExpandBy(FloatDecisionSlack);
				for (const FWall& Wall : Walls)
				{
					if (!Planar::GetSegmentBounds(Wall.Start, Wall.End).Intersect(NearBounds))
					{
						continue;
					}

					double PrimitiveParameter = 0.;
					double WallParameter = 0.;
					const bool bCrosses = Geometry.bIsStraight
						? Planar::DoSegmentsIntersect(Geometry.Start, Geometry.End.Location, Wall.Start, Wall.End, PrimitiveParameter, WallParameter)
						: DoesArcIntersectSegment(Geometry.Arc, Wall.Start, Wall.End);
					if (bReferenceCrosses && !bCrosses)
					{
						continue;
					}

					const double Distance = Geometry.bIsStraight
						? DistanceStraightToSegment(Geometry.Start, Geometry.End.Location, Wall.Start, Wall.End)
						: DistanceArcToSegment(Geometry.Arc, Wall.Start, Wall.End);
					Best = bReferenceCrosses ? FMath::Max(Best, Distance) : FMath::Min(Best, Distance);
				}

				State = Geometry.End;
			}

			return Best;
		}

		/** Visits every this-many-th junction of a station ahead, which keeps the word count down. */
		constexpr int32 BandJunctionTargetStride = 3;

		/** Stations ahead of a junction whose junctions are visited; the goal follows from the last this many stations. */
		constexpr int32 BandStationsAheadVisited = 2;

		/** Caps the targets of one junction, which the stride and the stations ahead keep well under. */
		constexpr int32 BandMaxTargetsPerJunction = 64;

		/**
		 * Calls Visit for every Dubins word at Radius from the start and each station's junctions to every BandJunctionTargetStride-th
		 * junction of the next BandStationsAheadVisited stations, and to the goal from the last ones: pairs the lattice solves.
		 */
		void ForEachLatticeWord(const FStationLattice& Lattice, const double Radius, const TFunctionRef<void(const FArcPath&)> Visit)
		{
			// Junction 0 is the start, 1 the goal, then each station's junctions in station order.
			const TConstArrayView<FJunction> Junctions = Lattice.GetJunctions();
			const int32 NumStations = Lattice.GetStations().Num();
			TArray<int32> FirstJunctionOfStation;
			FirstJunctionOfStation.Init(Junctions.Num(), NumStations + 1);
			for (int32 Index = Junctions.Num() - 1; Index >= 2; --Index)
			{
				FirstJunctionOfStation[Junctions[Index].Station] = Index;
			}

			for (int32 Index = NumStations - 1; Index >= 0; --Index)
			{
				FirstJunctionOfStation[Index] = FMath::Min(FirstJunctionOfStation[Index], FirstJunctionOfStation[Index + 1]);
			}

			TArray<FArcPath, TInlineAllocator<Dubins::MaxWords>> Words;
			for (int32 FromIndex = 0; FromIndex < Junctions.Num(); ++FromIndex)
			{
				if (FromIndex == FStationLattice::GoalIndex)
				{
					continue;
				}

				const FJunction& From = Junctions[FromIndex];
				const int32 FromStation = FromIndex == FStationLattice::StartIndex ? INDEX_NONE : From.Station;
				const int32 FirstTarget = FirstJunctionOfStation[FromStation + 1];
				const int32 EndTarget = FirstJunctionOfStation[FMath::Min(FromStation + 1 + BandStationsAheadVisited, NumStations)];
				TArray<int32, TInlineAllocator<BandMaxTargetsPerJunction>> Targets;
				for (int32 Target = FirstTarget; Target < EndTarget; Target += BandJunctionTargetStride)
				{
					Targets.Add(Target);
				}

				if (FromStation + BandStationsAheadVisited >= NumStations)
				{
					Targets.Add(FStationLattice::GoalIndex);
				}

				for (const int32 Target : Targets)
				{
					Words.Reset();
					SolveAllWords(From.Location, Junctions[Target].Location, Radius, Words);
					for (const FArcPath& Word : Words)
					{
						Visit(Word);
					}
				}
			}
		}
	}

	struct FNavDrivablePathTest_BandFreeSpaceWallsFollowTheRoomItsToothAndItsIsland : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FToothAndIslandRoom Room;
			AITEST_TRUE("the polygons and the band build", Room.Build());
			AITEST_TRUE("their walls are kept", !Room.Polygons.GetWalls().IsEmpty());
			const FPolygonFreeSpace& Polygons = Room.Polygons;
			const FBandFreeSpace& Band = Room.Band;

			const FVector2D Up(0., 1.);
			const double Range = FToothAndIslandRoom::Range;
			AITEST_TRUE("the top wall is 8 above the route"
				, FMath::IsNearlyEqual(Band.Probe(FVector2D(10., 2.), Up, Range).Distance, 8., BandProbeTolerance));
			AITEST_TRUE("the tooth is 6 above", FMath::IsNearlyEqual(Band.Probe(FVector2D(20., 2.), Up, Range).Distance, 6., BandProbeTolerance));
			AITEST_TRUE("the bottom wall is 2 below"
				, FMath::IsNearlyEqual(Band.Probe(FVector2D(20., 2.), -Up, Range).Distance, 2., BandProbeTolerance));
			const FProbeResult Island = Band.Probe(FVector2D(29., 2.), Up, Range);
			AITEST_TRUE("the island is 2 above", FMath::IsNearlyEqual(Island.Distance, 2., BandProbeTolerance));
			AITEST_TRUE("its south face is the wall"
				, Island.WallNormal.IsSet() && Island.WallNormal.GetValue().Equals(FVector2D(0., -1.), BandProbeTolerance));
			AITEST_TRUE("the start cap sees the wall behind the start"
				, FMath::IsNearlyEqual(Band.Probe(FVector2D(2., 2.), FVector2D(-1., 0.), Range).Distance, 2., BandProbeTolerance));
			AITEST_TRUE("the goal cap sees the wall ahead of the goal"
				, FMath::IsNearlyEqual(Band.Probe(FVector2D(38., 2.), FVector2D(1., 0.), Range).Distance, 2., BandProbeTolerance));
			const FProbeResult ThroughCorner = Band.Probe(FVector2D(2., 2.), FVector2D(-1., -1.).GetSafeNormal(), Range);
			AITEST_TRUE("the room's corner ends a diagonal probe"
				, FMath::IsNearlyEqual(ThroughCorner.Distance, 2. * UE_DOUBLE_SQRT_2, BandProbeTolerance));

			AITEST_TRUE("a straight under the tooth is inside", Band.IsArcPathInside(MakeStraightPath(FVector2D(10., 7.), FVector2D(26., 7.))));
			AITEST_FALSE("a straight through the tooth is not", Band.IsArcPathInside(MakeStraightPath(FVector2D(10., 9.), FVector2D(26., 9.))));
			const FArcPath OverTheIsland = MakeStraightPath(FVector2D(27., 8.), FVector2D(31., 8.));
			AITEST_TRUE("the polygons hold the space north of the island", Polygons.IsArcPathInside(OverTheIsland));
			AITEST_FALSE("the band leaves it out, since no sideways cast from the route reaches it", Band.IsArcPathInside(OverTheIsland));

			const FDirectedLocation2D East16(FVector2D(16., 5.), 0.);
			AITEST_FALSE("a right turn up into the tooth is not inside"
				, Band.IsArcPathInside(MakeSinglePrimitivePath(East16, EArcPathPrimitive::TurnRight, 3.5 * UE_DOUBLE_HALF_PI, 3.5)));
			AITEST_TRUE("a left turn down toward the bottom wall is inside"
				, Band.IsArcPathInside(MakeSinglePrimitivePath(East16, EArcPathPrimitive::TurnLeft, 3. * UE_DOUBLE_HALF_PI, 3.)));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_BandFreeSpaceWallsFollowTheRoomItsToothAndItsIsland
		, "System.AI.NavDrivablePath.BandFreeSpace.WallsFollowTheRoomItsToothAndItsIsland");

	struct FNavDrivablePathTest_BandFreeSpaceStaysOutOfAPillarItsRouteHugs : FAITestBase
	{
		virtual bool InstantTest() override
		{
			for (const bool bVerticalFace : { false, true })
			{
				FPillarCornerRoom Room;
				AITEST_TRUE("the polygons and the band build", Room.Build(bVerticalFace));
				// Paths start inside the band, as IsArcPathInside requires, and cross into the pillar through its bottom and its left face.
				const FArcPath UpIntoThePillar = MakeStraightPath(FVector2D(30., -5.), FVector2D(30., 8.));
				AITEST_FALSE("the polygons reject a straight up into the pillar", Room.Polygons.IsArcPathInside(UpIntoThePillar));
				AITEST_FALSE("so does the band", Room.Band.IsArcPathInside(UpIntoThePillar));
				AITEST_TRUE("the bottom face, shifted out by the tolerance, stops a probe from under the pillar"
					, FMath::IsNearlyEqual(Room.Band.Probe(FVector2D(30., -5.), FVector2D(0., 1.), FPillarCornerRoom::Range).Distance, 6.
						, BandProbeTolerance));
				AITEST_FALSE("the band rejects a straight from the west through the pillar's left face"
					, Room.Band.IsArcPathInside(MakeStraightPath(FVector2D(12., 5.), FVector2D(30., 8.))));
				AITEST_TRUE("the band holds the space under the pillar"
					, Room.Band.IsArcPathInside(MakeStraightPath(FVector2D(24., -3.), FVector2D(38., -3.))));
				AITEST_TRUE("and the space west of its left face"
					, Room.Band.IsArcPathInside(MakeStraightPath(FVector2D(10., 4.), FVector2D(18., 8.))));
			}

			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_BandFreeSpaceStaysOutOfAPillarItsRouteHugs
		, "System.AI.NavDrivablePath.BandFreeSpace.StaysOutOfAPillarItsRouteHugs");

	struct FNavDrivablePathTest_BandFreeSpaceJoinsTheSidesAtTheInsideOfACorner : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FCornerRoom Room;
			AITEST_TRUE("the polygons and the band build", Room.Build(false));
			const FBandFreeSpace& Band = Room.Band;
			AITEST_EQUAL("walls that cross another away from their ends", CountCrossingWallPairs(Band.GetWalls()), 0);

			// The two legs' inside sides meet at (28.333, 15); past it the second leg's side bounds the band, so a probe up from x = 29 reaches it.
			const FVector2D Up(0., 1.);
			AITEST_TRUE("the second leg's side ends a probe up at x 29"
				, FMath::IsNearlyEqual(Band.Probe(FVector2D(29., 10.), Up, FCornerRoom::ProbeRange).Distance, 5.5, BandProbeTolerance));
			AITEST_TRUE("the first leg's side ends a probe up at x 20"
				, FMath::IsNearlyEqual(Band.Probe(FVector2D(20., 10.), Up, FCornerRoom::ProbeRange).Distance, 5., BandProbeTolerance));
			AITEST_TRUE("the outside fan ends a probe down from the corner"
				, FMath::IsNearlyEqual(Band.Probe(FVector2D(30., 10.), -Up, FCornerRoom::ProbeRange).Distance, 5., BandProbeTolerance));
			AITEST_TRUE("a straight under the first leg's side near the corner is inside"
				, Band.IsArcPathInside(MakeStraightPath(FVector2D(28.5, 14.8), FVector2D(29.8, 14.8))));
			AITEST_TRUE("a straight from the first leg's side into the second leg's is inside"
				, Band.IsArcPathInside(MakeStraightPath(FVector2D(29.2, 13.5), FVector2D(29.6, 15.4))));
			AITEST_FALSE("a straight out through the second leg's side is not"
				, Band.IsArcPathInside(MakeStraightPath(FVector2D(29.2, 13.5), FVector2D(29.2, 16.5))));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_BandFreeSpaceJoinsTheSidesAtTheInsideOfACorner
		, "System.AI.NavDrivablePath.BandFreeSpace.JoinsTheSidesAtTheInsideOfACorner");

	struct FNavDrivablePathTest_BandFreeSpaceKeepsAnIslandAtTheInsideOfACorner : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FCornerRoom Room;
			AITEST_TRUE("the polygons and the band build", Room.Build(true));
			const FBandFreeSpace& Band = Room.Band;
			AITEST_EQUAL("walls that cross another away from their ends", CountCrossingWallPairs(Band.GetWalls()), 0);

			const FVector2D Up(0., 1.);
			AITEST_TRUE("the island's south face ends a probe up"
				, FMath::IsNearlyEqual(Band.Probe(FVector2D(27.75, 10.), Up, FCornerRoom::ProbeRange).Distance, 2., BandProbeTolerance));
			AITEST_TRUE("the second leg's side ends a probe up past the island"
				, FMath::IsNearlyEqual(Band.Probe(FVector2D(29.5, 10.), Up, FCornerRoom::ProbeRange).Distance, 5.875, BandProbeTolerance));
			AITEST_TRUE("a straight under the island is inside", Band.IsArcPathInside(MakeStraightPath(FVector2D(26., 11.5), FVector2D(29.5, 11.5))));
			AITEST_FALSE("a straight through the island is not", Band.IsArcPathInside(MakeStraightPath(FVector2D(26., 12.5), FVector2D(29.5, 12.5))));
			AITEST_TRUE("a straight from the first leg's side into the second leg's, past the island, is inside"
				, Band.IsArcPathInside(MakeStraightPath(FVector2D(29.2, 13.5), FVector2D(29.6, 15.4))));
			AITEST_FALSE("a straight into the island's shadow, which no cast from the route reaches, is not"
				, Band.IsArcPathInside(MakeStraightPath(FVector2D(29., 14.), FVector2D(27.2, 14.2))));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_BandFreeSpaceKeepsAnIslandAtTheInsideOfACorner
		, "System.AI.NavDrivablePath.BandFreeSpace.KeepsAnIslandAtTheInsideOfACorner");

	/**
	 * The lattice runs on the band of each preset map: the words between its junctions that the band accepts, the polygons accept;
	 * its station probes reach no farther through the band than through the polygons; a planned path lies in the polygons and on the mesh.
	 */
	struct FNavDrivablePathTest_BandFreeSpaceAcceptsOnlyWordsThePolygonsAccept : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FNavDrivablePathPlanParams Params = MakeCellUnitParams(Maps::TurnRadiusInCells);
			Params.bBandFirstAttempt = true;
			Params.bSparseFirstAttempt = false;
			const double Radius = Params.MinTurnRadius;
			const double Range = Params.GetFreeSpaceRange();
			const double ProbeRange = Params.ProbeRangeInRadii * Radius;
			int32 NumWords = 0;
			int32 NumBandAccepted = 0;
			int32 NumPolygonsAccepted = 0;
			int32 NumViolations = 0;
			int32 NumWithinFloatSlack = 0;
			int32 NumProbes = 0;
			int32 NumNarrowerProbes = 0;
			int32 NumFartherProbes = 0;
			int32 NumPlannedOnBand = 0;
			int32 NumPlannedOnPolygons = 0;
			int32 NumPathsOutside = 0;
			const int32 NumMaps = UE_ARRAY_COUNT(BandTestMaps);
			for (int32 MapIndex = 0; MapIndex < NumMaps; ++MapIndex)
			{
				FTestScenario Scenario;
				AITEST_TRUE("a corridor exists", TryBuildScenario(BandTestMaps[MapIndex](), Maps::AgentRadiusInCells, nullptr, Scenario));
				FPolygonFreeSpace Polygons(Params);
				AITEST_TRUE("the polygons build", MakeFreeSpaceAlongRoute(Scenario.Mesh, Scenario.Corridor.Polys, Scenario.Route, Range, Polygons));
				AITEST_TRUE("the plan params keep the walls", !Polygons.GetWalls().IsEmpty());
				FBandFreeSpace Band(Polygons);
				AITEST_TRUE("the band builds", Band.Build(Scenario.Route, Range));

				FNavDrivablePathPlanStats Stats;
				TStationLatticePlanner<FBandFreeSpace> Lattice(Band, Params, Stats);
				FJunctionChain Chain;
				const bool bBandPlanned = Lattice.Plan(Scenario.Route, Scenario.Start, Scenario.Goal, Chain) == EStationLatticePlanResult::Planned;
				FNavDrivablePathPlanStats PolygonStats;
				TStationLatticePlanner<FPolygonFreeSpace> PolygonLattice(Polygons, Params, PolygonStats);
				FJunctionChain PolygonChain;
				const bool bPolygonsPlanned = PolygonLattice.Plan(Scenario.Route, Scenario.Start, Scenario.Goal, PolygonChain)
					== EStationLatticePlanResult::Planned;
				AITEST_INFO(FString::Printf(TEXT("map %d: band %ls in %d solves, polygons %ls in %d solves; %d band walls from %d polygon walls")
					, MapIndex + 1, bBandPlanned ? TEXT("planned") : TEXT("failed"), Stats.NumSolves
					, bPolygonsPlanned ? TEXT("planned") : TEXT("failed"), PolygonStats.NumSolves, Band.NumWalls(), Polygons.GetWalls().Num()));
				NumPlannedOnBand += bBandPlanned ? 1 : 0;
				NumPlannedOnPolygons += bPolygonsPlanned ? 1 : 0;
				if (bBandPlanned)
				{
					FArcPath Path;
					for (const FArcPath& Word : Chain.Words)
					{
						Path.Append(Word);
					}

					if (!Polygons.IsArcPathInside(Path) || !IsPathInsideMesh(Scenario.Mesh, Path, SampleStepInCells, InsideTolerance))
					{
						++NumPathsOutside;
					}
				}

				for (const FStation& Station : Lattice.GetLattice().GetStations())
				{
					const FVector2D LeftDirection = Planar::LeftOfHeading(Station.HeadingInRadians);
					const FVector2D Directions[2] = { LeftDirection, -LeftDirection };
					for (const FVector2D& Direction : Directions)
					{
						const double ThroughBand = Band.Probe(Station.CrossSection.RouteLocation, Direction, ProbeRange).Distance;
						const double ThroughPolygons = Polygons.Probe(Station.CrossSection.RouteLocation, Direction, ProbeRange).Distance;
						++NumProbes;
						NumNarrowerProbes += ThroughBand < ThroughPolygons - ProbeSlack ? 1 : 0;
						if (ThroughBand > ThroughPolygons + ProbeSlack)
						{
							++NumFartherProbes;
							const FVector2D& Location = Station.CrossSection.RouteLocation;
							AITEST_INFO(FString::Printf(TEXT("farther through the band: station at (%.4f, %.4f) heading %.4f, direction (%.4f, %.4f)")
								TEXT(": band %.4f, polygons %.4f")
								, Location.X, Location.Y, Station.HeadingInRadians, Direction.X, Direction.Y, ThroughBand, ThroughPolygons));
						}
					}
				}

				// Counts the word against both free spaces; one the band accepts and the polygons reject is a violation unless it lies
				// within FloatDecisionSlack of a wall.
				const auto CompareWord = [this, &Band, &Polygons, &NumWords, &NumBandAccepted, &NumPolygonsAccepted, &NumViolations
					, &NumWithinFloatSlack](const FArcPath& Word)
				{
					++NumWords;
					const bool bBandAccepts = Band.IsArcPathInside(Word);
					const bool bPolygonsAccept = Polygons.IsArcPathInside(Word);
					NumBandAccepted += bBandAccepts ? 1 : 0;
					NumPolygonsAccepted += bPolygonsAccept ? 1 : 0;
					// The band's float wall test may pass a word within rounding of a wall, as its header says, so one that close is no violation.
					if (bBandAccepts && !bPolygonsAccept && FlipDistance(Band.GetWalls(), Word, false) <= FloatDecisionSlack)
					{
						++NumWithinFloatSlack;
					}
					else if (bBandAccepts && !bPolygonsAccept)
					{
						if (NumViolations == 0)
						{
							AITEST_INFO(FString::Printf(TEXT("first word the band accepts and the polygons reject: from (%.3f, %.3f)")
								TEXT(" heading %.3f, %d primitives")
								, Word.Start.Location.X, Word.Start.Location.Y, Word.Start.GetHeadingInRadians(), Word.Primitives.Num()));
						}

						++NumViolations;
					}
				};

				ForEachLatticeWord(Lattice.GetLattice(), Radius, CompareWord);
			}

			AITEST_INFO(FString::Printf(TEXT("band: %d of %d words accepted against the polygons' %d; %d of %d station probes narrower;")
				TEXT(" %d of %d routes planned against the polygons' %d")
				, NumBandAccepted, NumWords, NumPolygonsAccepted, NumNarrowerProbes, NumProbes, NumPlannedOnBand, NumMaps, NumPlannedOnPolygons));
			AITEST_TRUE("words were tested", NumWords > BandMinWordsTested);
			AITEST_INFO(FString::Printf(TEXT("band: %d words accepted within the float slack of a wall that the polygons reject")
				, NumWithinFloatSlack));
			AITEST_EQUAL("words the band accepts and the polygons reject, beyond the float slack", NumViolations, 0);
			AITEST_EQUAL("station probes that reach farther through the band than through the polygons", NumFartherProbes, 0);
			AITEST_TRUE("the band planned at least one map, so the path checks ran", NumPlannedOnBand > 0);
			AITEST_EQUAL("planned paths outside the polygons or the mesh", NumPathsOutside, 0);
			AITEST_TRUE("the band accepts words", NumBandAccepted > 0);
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_BandFreeSpaceAcceptsOnlyWordsThePolygonsAccept
		, "System.AI.NavDrivablePath.BandFreeSpace.AcceptsOnlyWordsThePolygonsAccept");

	/**
	 * The band's float wall test agrees with the double Planar tests on its own walls, on every lattice word of the preset maps and on a
	 * sweep of arcs and straights across the room, except on pairs within FloatDecisionSlack of flipping their answer.
	 */
	struct FNavDrivablePathTest_BandFreeSpaceAgreesWithTheDoubleWallTestBeyondRounding : FAITestBase
	{
		virtual bool InstantTest() override
		{
			int32 NumPaths = 0;
			int32 NumCrossing = 0;
			int32 NumDisagreements = 0;
			int32 NumDisagreementsBeyondSlack = 0;
			double FarthestDisagreement = 0.;
			// Compares the band's answer on the path with the double reference on the same walls, and logs the first disagreements farther
			// than FloatDecisionSlack from flipping.
			const auto Compare = [this, &NumPaths, &NumCrossing, &NumDisagreements, &NumDisagreementsBeyondSlack, &FarthestDisagreement]
				(const FBandFreeSpace& Band, const FArcPath& Path)
			{
				++NumPaths;
				const bool bReferenceInside = IsArcPathInsideReference(Band.GetWalls(), Path);
				NumCrossing += bReferenceInside ? 0 : 1;
				if (Band.IsArcPathInside(Path) != bReferenceInside)
				{
					++NumDisagreements;
					const double Distance = FlipDistance(Band.GetWalls(), Path, !bReferenceInside);
					FarthestDisagreement = FMath::Max(FarthestDisagreement, Distance);
					if (Distance > FloatDecisionSlack)
					{
						if (NumDisagreementsBeyondSlack < BandMaxDisagreementsLogged)
						{
							FString Primitives;
							for (const FArcPath::FPrimitive& Primitive : Path.Primitives)
							{
								Primitives += FString::Printf(TEXT(" %d:%.6f"), static_cast<int32>(Primitive.Type), Primitive.Length);
							}

							AITEST_INFO(FString::Printf(TEXT("disagreement beyond the slack: double says %ls, from (%.6f, %.6f) heading %.6f")
								TEXT(" radius %.3f, primitives%ls, %.3e from flipping"), bReferenceInside ? TEXT("inside") : TEXT("crossing")
								, Path.Start.Location.X, Path.Start.Location.Y, Path.Start.GetHeadingInRadians(), Path.Primitives[0].Radius
								, *Primitives, Distance));
						}

						++NumDisagreementsBeyondSlack;
					}
				}
			};

			FNavDrivablePathPlanParams Params = MakeCellUnitParams(Maps::TurnRadiusInCells);
			Params.bBandFirstAttempt = true;
			Params.bSparseFirstAttempt = false;
			const double Range = Params.GetFreeSpaceRange();
			for (const FMakeTestMap MakeMap : BandTestMaps)
			{
				FTestScenario Scenario;
				AITEST_TRUE("a corridor exists", TryBuildScenario(MakeMap(), Maps::AgentRadiusInCells, nullptr, Scenario));
				FPolygonFreeSpace Polygons(Params);
				AITEST_TRUE("the polygons build", MakeFreeSpaceAlongRoute(Scenario.Mesh, Scenario.Corridor.Polys, Scenario.Route, Range, Polygons));
				FBandFreeSpace Band(Polygons);
				AITEST_TRUE("the band builds", Band.Build(Scenario.Route, Range));
				FNavDrivablePathPlanStats Stats;
				TStationLatticePlanner<FBandFreeSpace> Lattice(Band, Params, Stats);
				FJunctionChain Chain;
				Lattice.Plan(Scenario.Route, Scenario.Start, Scenario.Goal, Chain);
				ForEachLatticeWord(Lattice.GetLattice(), Params.MinTurnRadius, [&Compare, &Band](const FArcPath& Word) { Compare(Band, Word); });
			}

			const int32 NumLatticePaths = NumPaths;
			FToothAndIslandRoom Room;
			AITEST_TRUE("the polygons and the band build", Room.Build());
			const double Radius = 3.;
			const double Sweeps[5] = { 0.3, 1., 2., 3.5, 5. };
			const double Lengths[3] = { 1., 4., 12. };
			const EArcPathPrimitive Turns[2] = { EArcPathPrimitive::TurnLeft, EArcPathPrimitive::TurnRight };
			for (double X = 1.; X < 40.; X += 2.)
			{
				for (double Y = 1.; Y < 10.; Y += 2.)
				{
					for (int32 HeadingStep = 0; HeadingStep < BandSweepHeadings; ++HeadingStep)
					{
						const FDirectedLocation2D State(FVector2D(X, Y), HeadingStep * UE_DOUBLE_TWO_PI / BandSweepHeadings);
						// IsArcPathInside requires a start inside the band. The band is the space cast sideways from the route, so it holds
						// the state when it holds the straight from the route point under it; the tooth, the island and its shadow fail this.
						if (!Room.Band.IsArcPathInside(MakeStraightPath(FVector2D(X, Room.Route[0].Y), State.Location)))
						{
							continue;
						}

						for (const EArcPathPrimitive Turn : Turns)
						{
							for (const double Sweep : Sweeps)
							{
								Compare(Room.Band, MakeSinglePrimitivePath(State, Turn, Sweep * Radius, Radius));
							}
						}

						for (const double Length : Lengths)
						{
							Compare(Room.Band, MakeSinglePrimitivePath(State, EArcPathPrimitive::Straight, Length, 0.));
						}
					}
				}
			}

			AITEST_INFO(FString::Printf(TEXT("float against double: %d paths (%d lattice words), %d cross a wall, %d disagreements,")
				TEXT(" the farthest %.2e from flipping"), NumPaths, NumLatticePaths, NumCrossing, NumDisagreements, FarthestDisagreement));
			AITEST_TRUE("lattice words were tested", NumLatticePaths > BandMinWordsTested);
			AITEST_TRUE("both answers occur", NumCrossing > 0 && NumCrossing < NumPaths);
			AITEST_EQUAL("disagreements on pairs farther than the slack from flipping", NumDisagreementsBeyondSlack, 0);
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_BandFreeSpaceAgreesWithTheDoubleWallTestBeyondRounding
		, "System.AI.NavDrivablePath.BandFreeSpace.AgreesWithTheDoubleWallTestBeyondRounding");
}
