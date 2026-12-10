// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "AI/Navigation/NavigationTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "NavDrivablePathArcPath.h"
#include "NavDrivablePathCornerArcPlanner.h"
#include "NavDrivablePathFreeSpace.h"
#include "NavDrivablePathPlanarGeometry.h"
#include "NavDrivablePathPlanner.h"
#include "NavDrivablePathTestFragmentation.h"
#include "NavDrivablePathTestGrid.h"
#include "NavDrivablePathTestNavMesh.h"
#include "NavDrivablePathTestScenario.h"
#include "NavDrivablePathTestsCommon.h"
#include "NavDrivablePathTypes.h"

namespace UE::NavDrivablePath::Test
{
	namespace
	{
		/** Dubins words tested per route, from and to states drawn near the route. */
		constexpr int32 OnDemandWordsPerRoute = 12;

		/** How far from the route the drawn states lie at most, in radii; past the free space's range some starts lie on no kept polygon. */
		constexpr double OnDemandStateOffsetInRadii = 2.;

		/** Side of each square room of FTwoRoomMesh, the x where the east room ends, and the height and x span of the bridge over both. */
		constexpr double RoomSizeInCells = 10.;
		constexpr double EastRoomMaxXInCells = 2. * RoomSizeInCells;
		constexpr double BridgeMinXInCells = 5.;
		constexpr double BridgeMaxXInCells = 15.;
		constexpr double BridgeHeightInCells = 3.;

		/** Names the bridge polygon, which RejectsOverlappingSeeds adds after the two rooms. */
		constexpr int32 BridgePolyIndex = 2;

		/** Points along the rooms' middle line, by the room they lie in. */
		const FVector2D SeedRouteStart(1., 5.);
		const FVector2D SeedRouteEnd(9., 5.);
		const FVector2D SeedWest(2., 5.);
		const FVector2D SeedEast(8., 5.);
		const FVector2D SeedMiddle(5., 5.);
		const FVector2D NextRoomWest(12., 5.);
		const FVector2D NextRoomMiddle(15., 5.);
		const FVector2D NextRoomEast(18., 5.);
		const FVector2D PastBothRooms(25., 5.);
		const FVector2D BridgeRouteEnd(14., 5.);

		/** Range of the hand-built free spaces, wide enough for both rooms. */
		constexpr double TwoRoomRangeInCells = 30.;

		/** Returns the point at Fraction of the route's length and the direction of the leg it lies on. */
		FVector2D GetRoutePointAtFraction(const TConstArrayView<FVector2D> Route, const double Fraction, FVector2D& OutDirection)
		{
			double Length = 0.;
			for (int32 Index = 0; Index + 1 < Route.Num(); ++Index)
			{
				Length += FVector2D::Distance(Route[Index], Route[Index + 1]);
			}

			double Remaining = Fraction * Length;
			for (int32 Index = 0; Index + 1 < Route.Num(); ++Index)
			{
				const FVector2D Leg = Route[Index + 1] - Route[Index];
				const double LegLength = Leg.Size();
				if (LegLength > UE_DOUBLE_SMALL_NUMBER && (Remaining <= LegLength || Index + 2 == Route.Num()))
				{
					OutDirection = Leg / LegLength;
					return Route[Index] + OutDirection * FMath::Min(Remaining, LegLength);
				}

				Remaining -= LegLength;
			}

			OutDirection = FVector2D(1., 0.);
			return Route.Last();
		}

		/** Returns a draw between -1 and 1. */
		double DrawSignedFraction(FDeterministicRandom& InOutRandom)
		{
			constexpr double SignedSpan = 2.;
			return SignedSpan * InOutRandom.Next() - 1.;
		}

		/** Draws a state beside the route: a point on it pushed sideways by up to OnDemandStateOffsetInRadii, with any heading. */
		FDirectedLocation2D DrawStateNearRoute(const TConstArrayView<FVector2D> Route, const double Radius, FDeterministicRandom& InOutRandom)
		{
			const double Fraction = InOutRandom.Next();
			const double Offset = DrawSignedFraction(InOutRandom) * OnDemandStateOffsetInRadii * Radius;
			const double Heading = InOutRandom.Next() * UE_DOUBLE_TWO_PI;
			FVector2D Direction;
			const FVector2D OnRoute = GetRoutePointAtFraction(Route, Fraction, Direction);
			return FDirectedLocation2D(OnRoute + Offset * Planar::LeftOf(Direction), Heading);
		}

		using FGetPolyVertices = FOnDemandPolygonFreeSpace::FGetPolyVertices;
		using FGetNeighborPortals = FOnDemandPolygonFreeSpace::FGetNeighborPortals;

		/**
		 * Returns what Call returns given the two free-space callbacks over Mesh, its GetPolyVertices and GetNeighborPortals. They hold Mesh
		 * by reference, so it must outlive every query of the free space they reach.
		 */
		template <typename MeshType, typename CallType>
		bool CallWithMeshCallbacks(const MeshType& Mesh, CallType&& Call)
		{
			const FGetPolyVertices GetPolyVertices = [&Mesh](const NavNodeRef NodeRef, TArray<FVector>& OutVertices)
			{
				return Mesh.GetPolyVertices(NodeRef, OutVertices);
			};

			const FGetNeighborPortals GetNeighborPortals = [&Mesh](const NavNodeRef NodeRef, TArray<FNavigationPortalEdge>& OutPortals)
			{
				return Mesh.GetNeighborPortals(NodeRef, OutPortals);
			};

			return Call(GetPolyVertices, GetNeighborPortals);
		}

		/** Two rooms side by side, A from x 0 to 10 and B from 10 to 20, joined along x = 10; the portal callback can be made to fail. */
		struct FTwoRoomMesh
		{
			FHandBuiltMesh Mesh;
			bool bFailPortals = false;

			FTwoRoomMesh()
			{
				Mesh.AddRectangle(0., 0., RoomSizeInCells, RoomSizeInCells, 0.);
				Mesh.AddRectangle(RoomSizeInCells, 0., EastRoomMaxXInCells, RoomSizeInCells, 0.);
				Mesh.Links.Add({ 0, 1 });
			}

			bool GetPolyVertices(const NavNodeRef NodeRef, TArray<FVector>& OutVertices) const
			{
				OutVertices = Mesh.Polys[static_cast<int32>(NodeRef)];
				return true;
			}

			bool GetNeighborPortals(const NavNodeRef NodeRef, TArray<FNavigationPortalEdge>& OutPortals) const
			{
				if (bFailPortals)
				{
					return false;
				}

				const int32 PolyIndex = static_cast<int32>(NodeRef);
				const int32 Other = PolyIndex == 0 ? 1 : 0;
				OutPortals.Add(MakePortalEdgeBetweenPolys(Mesh.Polys[PolyIndex], Mesh.Polys[Other], static_cast<NavNodeRef>(Other)));
				return true;
			}

			bool Start(const TConstArrayView<NavNodeRef> Seeds, const TConstArrayView<FVector2D> Route, FOnDemandPolygonFreeSpace& OutFreeSpace) const
			{
				return CallWithMeshCallbacks(*this
					, [&OutFreeSpace, Seeds, Route](const FGetPolyVertices& GetVertices, const FGetNeighborPortals& GetPortals)
					{
						return OutFreeSpace.StartAlongRoute(Seeds, Route, TwoRoomRangeInCells, GetVertices, GetPortals);
					});
			}
		};

		/** Holds hand-written polygons and the portals between them, end to end, for meshes whose portals no box overlap gives. */
		struct FPortalMesh
		{
			struct FPortal
			{
				int32 PolyA = INDEX_NONE;
				int32 PolyB = INDEX_NONE;
				FVector2D EndA = FVector2D::ZeroVector;
				FVector2D EndB = FVector2D::ZeroVector;
			};

			/** Holds the polygons; its links are unused, Portals joins them. */
			FHandBuiltMesh Polygons;
			TArray<FPortal> Portals;

			bool GetPolyVertices(const NavNodeRef NodeRef, TArray<FVector>& OutVertices) const
			{
				OutVertices = Polygons.Polys[static_cast<int32>(NodeRef)];
				return true;
			}

			bool GetNeighborPortals(const NavNodeRef NodeRef, TArray<FNavigationPortalEdge>& OutPortals) const
			{
				const int32 PolyIndex = static_cast<int32>(NodeRef);
				for (const FPortal& Portal : Portals)
				{
					if (Portal.PolyA == PolyIndex || Portal.PolyB == PolyIndex)
					{
						const int32 Other = Portal.PolyA == PolyIndex ? Portal.PolyB : Portal.PolyA;
						OutPortals.Add(FNavigationPortalEdge(FVector(Portal.EndA, 0.), FVector(Portal.EndB, 0.), static_cast<NavNodeRef>(Other)));
					}
				}

				return true;
			}

			/** Starts the on-demand free space on the mesh; the mesh must outlive its queries. */
			bool Start(const TConstArrayView<NavNodeRef> Seeds
				, const TConstArrayView<FVector2D> Route
				, const double Range
				, FOnDemandPolygonFreeSpace& OutFreeSpace) const
			{
				return CallWithMeshCallbacks(*this
					, [&OutFreeSpace, Seeds, Route, Range](const FGetPolyVertices& GetVertices, const FGetNeighborPortals& GetPortals)
					{
						return OutFreeSpace.StartAlongRoute(Seeds, Route, Range, GetVertices, GetPortals);
					});
			}

			bool Build(const TConstArrayView<NavNodeRef> Seeds
				, const TConstArrayView<FVector2D> Route
				, const double Range
				, FPolygonFreeSpace& OutFreeSpace) const
			{
				return CallWithMeshCallbacks(*this
					, [&OutFreeSpace, Seeds, Route, Range](const FGetPolyVertices& GetVertices, const FGetNeighborPortals& GetPortals)
					{
						return OutFreeSpace.BuildAlongRoute(Seeds, Route, Range, GetVertices, GetPortals);
					});
			}
		};

		/** Holds the bucket size and the tolerance of the gap tests, which give a gap reach of about 3.23, as in the BugHawk proofs. */
		constexpr float GapTestBucketSizeInCells = 400.f;
		constexpr float GapTestToleranceInCells = 1.f;

		/** Returns cell-unit params with a containment tolerance a path can visibly use; MinTurnRadiusInCells is also the bucket size. */
		FNavDrivablePathPlanParams MakeTolerantParams(const float MinTurnRadiusInCells, const float ToleranceInCells)
		{
			FNavDrivablePathPlanParams Params = MakeCellUnitParams(MinTurnRadiusInCells);
			Params.ContainmentTolerance = ToleranceInCells;
			return Params;
		}
	}

	/**
	 * Draws Dubins words beside the routes of the preset pairs and tests each on an on-demand free space and on the free space
	 * BuildAlongRoute builds over the same input: the on-demand one, shared by the words of a route, accepts none the built one rejects.
	 */
	struct FNavDrivablePathTest_OnDemandFreeSpaceAcceptsOnlyWhatTheBuiltFreeSpaceAccepts : FAITestBase
	{
		virtual bool InstantTest() override
		{
			const FNavDrivablePathPlanParams Params = MakeCornerArcParams(Maps::TurnRadiusInCells);
			FFragmentParams Fragments;
			Fragments.TargetArea = PresetPairs::FragmentTargetAreaInCells;
			int32 NumWords = 0;
			int32 NumAcceptedByBoth = 0;
			int32 NumAcceptedOnlyByBuilt = 0;
			for (const Maps::FNamedMap& Map : Maps::NamedMaps)
			{
				for (const bool bOnFragments : { false, true })
				{
					const FTestMap TestMap = Map.Make();
					FTestScenario Scenario;
					BuildScenarioMesh(TestMap, Maps::AgentRadiusInCells, bOnFragments ? &Fragments : nullptr, Scenario);
					FDeterministicRandom Random(PresetPairs::Seed);
					for (int32 Pair = 0; Pair < PresetPairs::PairsPerMap; ++Pair)
					{
						FVector2D StartLocation;
						FVector2D GoalLocation;
						const bool bDrewStart = TryDrawLocationOnMesh(Scenario.Mesh, TestMap.Grid, Random, StartLocation);
						if (!bDrewStart || !TryDrawLocationOnMesh(Scenario.Mesh, TestMap.Grid, Random, GoalLocation))
						{
							break;
						}

						Scenario.Start = FDirectedLocation2D(StartLocation, 0.);
						Scenario.Goal = FDirectedLocation2D(GoalLocation, 0.);
						const double Range = Params.GetCornerArcFreeSpaceRange();
						FPolygonFreeSpace Built(Params);
						if (!TryFindScenarioRoute(Scenario) || Scenario.Route.Num() < 2
							|| !MakeFreeSpaceAlongRoute(Scenario.Mesh, Scenario.Corridor.Polys, Scenario.Route, Range, Built))
						{
							continue;
						}

						FOnDemandPolygonFreeSpace OnDemand(Params);
						AITEST_TRUE(FString::Printf(TEXT("%s: the on-demand free space starts on the corridor"), Map.Name)
							, StartFreeSpaceAlongRoute(Scenario.Mesh, Scenario.Corridor.Polys, Scenario.Route, Range, OnDemand));
						for (int32 Word = 0; Word < OnDemandWordsPerRoute; ++Word)
						{
							const FDirectedLocation2D From = DrawStateNearRoute(Scenario.Route, Params.MinTurnRadius, Random);
							const FDirectedLocation2D To = DrawStateNearRoute(Scenario.Route, Params.MinTurnRadius, Random);
							FArcPath Path;
							if (!TrySolveShortestPath(From, To, Params.MinTurnRadius, Path))
							{
								continue;
							}

							++NumWords;
							const bool bInsideBuilt = Built.IsArcPathInside(Path);
							const bool bInsideOnDemand = OnDemand.IsArcPathInside(Path);
							AITEST_TRUE(FString::Printf(TEXT("%s, pair %d, word %d: the built free space accepts what the on-demand one accepts")
								, Map.Name, Pair, Word), !bInsideOnDemand || bInsideBuilt);
							NumAcceptedByBoth += bInsideOnDemand ? 1 : 0;
							NumAcceptedOnlyByBuilt += bInsideBuilt && !bInsideOnDemand ? 1 : 0;
						}
					}
				}
			}

			AITEST_INFO(FString::Printf(TEXT("%d words: %d accepted by both free spaces, %d by the built one alone"), NumWords, NumAcceptedByBoth
				, NumAcceptedOnlyByBuilt));
			AITEST_TRUE("some words lie inside", NumAcceptedByBoth > 0);
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_OnDemandFreeSpaceAcceptsOnlyWhatTheBuiltFreeSpaceAccepts
		, "System.AI.NavDrivablePath.OnDemandFreeSpace.AcceptsOnlyWhatTheBuiltFreeSpaceAccepts");

	/** A path that leaves the seed keeps the room it enters; one past every room is rejected. */
	struct FNavDrivablePathTest_OnDemandFreeSpaceKeepsTheRoomAPathEnters : FAITestBase
	{
		virtual bool InstantTest() override
		{
			const FTwoRoomMesh Rooms;
			const NavNodeRef Seeds[] = { 0 };
			const FVector2D Route[] = { SeedRouteStart, SeedRouteEnd };
			FOnDemandPolygonFreeSpace FreeSpace(MakeCellUnitParams(Maps::TurnRadiusInCells));
			AITEST_TRUE("the start keeps the seed", Rooms.Start(Seeds, Route, FreeSpace));
			AITEST_EQUAL("and nothing else", FreeSpace.GetKeptPolygons().NumPolys(), 1);
			AITEST_TRUE("a path inside the seed", FreeSpace.IsArcPathInside(MakeStraightPath(SeedWest, SeedEast)));
			AITEST_EQUAL("keeps nothing", FreeSpace.GetKeptPolygons().NumPolys(), 1);
			AITEST_TRUE("a path into the next room", FreeSpace.IsArcPathInside(MakeStraightPath(SeedMiddle, NextRoomMiddle)));
			AITEST_EQUAL("keeps it", FreeSpace.GetKeptPolygons().NumPolys(), 2);
			AITEST_FALSE("a path past both rooms", FreeSpace.IsArcPathInside(MakeStraightPath(SeedMiddle, PastBothRooms)));
			AITEST_TRUE("a path that starts in the next room", FreeSpace.IsArcPathInside(MakeStraightPath(NextRoomEast, NextRoomWest)));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_OnDemandFreeSpaceKeepsTheRoomAPathEnters
		, "System.AI.NavDrivablePath.OnDemandFreeSpace.KeepsTheRoomAPathEnters");

	/** Fails every query after a failed neighbor query, as BuildAlongRoute fails. */
	struct FNavDrivablePathTest_OnDemandFreeSpaceFailsAfterANeighborQueryFails : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FTwoRoomMesh Rooms;
			Rooms.bFailPortals = true;
			const NavNodeRef Seeds[] = { 0 };
			const FVector2D Route[] = { SeedRouteStart, SeedRouteEnd };
			FOnDemandPolygonFreeSpace FreeSpace(MakeCellUnitParams(Maps::TurnRadiusInCells));
			AITEST_TRUE("the start asks no neighbor", Rooms.Start(Seeds, Route, FreeSpace));
			AITEST_TRUE("a path inside the seed asks none", FreeSpace.IsArcPathInside(MakeStraightPath(SeedWest, SeedEast)));
			const FArcPath IntoNextRoom = MakeStraightPath(SeedMiddle, NextRoomMiddle);
			AITEST_FALSE("a path into the next room asks and fails", FreeSpace.IsArcPathInside(IntoNextRoom));
			const FArcPath InsideSeed = MakeStraightPath(SeedWest, SeedEast);
			AITEST_FALSE("after which a path inside the seed fails too", FreeSpace.IsArcPathInside(InsideSeed));
			FPolygonFreeSpace Built(MakeCellUnitParams(Maps::TurnRadiusInCells));
			AITEST_FALSE("as the built free space fails", Built.BuildAlongRoute(Seeds, Route, TwoRoomRangeInCells
				, [&Rooms](const NavNodeRef NodeRef, TArray<FVector>& OutVertices)
				{
					return Rooms.GetPolyVertices(NodeRef, OutVertices);
				}
				, [&Rooms](const NavNodeRef NodeRef, TArray<FNavigationPortalEdge>& OutPortals)
				{
					return Rooms.GetNeighborPortals(NodeRef, OutPortals);
				}));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_OnDemandFreeSpaceFailsAfterANeighborQueryFails
		, "System.AI.NavDrivablePath.OnDemandFreeSpace.FailsAfterANeighborQueryFails");

	/** Two seeds that overlap in XY are two layers of one corridor; the start fails, as BuildAlongRoute does. */
	struct FNavDrivablePathTest_OnDemandFreeSpaceRejectsOverlappingSeeds : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FTwoRoomMesh Rooms;
			Rooms.Mesh.AddRectangle(BridgeMinXInCells, 0., BridgeMaxXInCells, RoomSizeInCells, BridgeHeightInCells);
			const NavNodeRef Seeds[] = { 0, BridgePolyIndex };
			const FVector2D Route[] = { SeedRouteStart, BridgeRouteEnd };
			FOnDemandPolygonFreeSpace FreeSpace(MakeCellUnitParams(Maps::TurnRadiusInCells));
			AITEST_FALSE("the start fails", Rooms.Start(Seeds, Route, FreeSpace));
			AITEST_EQUAL("and keeps nothing", FreeSpace.GetKeptPolygons().NumPolys(), 0);
			FPolygonFreeSpace Built(MakeCellUnitParams(Maps::TurnRadiusInCells));
			AITEST_FALSE("as the built free space fails", Rooms.Mesh.TryBuild({ 0, BridgePolyIndex }, Route, TwoRoomRangeInCells, Built));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_OnDemandFreeSpaceRejectsOverlappingSeeds
		, "System.AI.NavDrivablePath.OnDemandFreeSpace.RejectsOverlappingSeeds");

	/**
	 * A corner-arc path that bulges past a flat room into a sloped one by less than the tolerance keeps the sloped room, and turns no
	 * tighter than the slope-corrected radius the built free space gives for it (BugHawk 966655, 966651, 966649, 966624, 966650).
	 */
	struct FNavDrivablePathTest_OnDemandFreeSpaceKeepsASlopedNeighborEnteredWithinTheTolerance : FAITestBase
	{
		virtual bool InstantTest() override
		{
			constexpr float RadiusInCells = 2.f;
			constexpr float ToleranceInCells = 0.5f;
			constexpr double FlatRoomSizeInCells = 20.;
			constexpr double SlopedRoomMaxXInCells = 30.;
			constexpr double SlopeRiseInCells = 5.;
			constexpr double RangeInCells = 30.;
			FPortalMesh Mesh;
			const int32 Flat = Mesh.Polygons.AddRectangle(0., 0., FlatRoomSizeInCells, FlatRoomSizeInCells, 0.);
			const int32 Sloped = Mesh.Polygons.Polys.Add({ FVector(FlatRoomSizeInCells, 0., 0.), FVector(SlopedRoomMaxXInCells, 0., SlopeRiseInCells)
				, FVector(SlopedRoomMaxXInCells, FlatRoomSizeInCells, SlopeRiseInCells), FVector(FlatRoomSizeInCells, FlatRoomSizeInCells, 0.) });
			Mesh.Portals.Add({ Flat, Sloped, FVector2D(FlatRoomSizeInCells, 0.), FVector2D(FlatRoomSizeInCells, FlatRoomSizeInCells) });

			// The goal turns past a quarter turn, so its circle reaches 0.3 past the flat room before it ends inside it.
			const FDirectedLocation2D Start(FVector2D(5., 10.), 0.);
			const FDirectedLocation2D Goal(FVector2D(19.3, 13.732), FMath::DegreesToRadians(150.));
			const FVector2D Route[] = { Start.Location, Goal.Location };
			const NavNodeRef Seeds[] = { static_cast<NavNodeRef>(Flat) };
			FNavDrivablePathPlanParams Params = MakeCornerArcParams(RadiusInCells);
			Params.ContainmentTolerance = ToleranceInCells;

			FOnDemandPolygonFreeSpace OnDemand(Params);
			AITEST_TRUE("the on-demand free space starts", Mesh.Start(Seeds, Route, RangeInCells, OnDemand));
			FCornerArcPlanner Planner(OnDemand, Params);
			FArcPath Path;
			AITEST_TRUE("the corner arcs plan", Planner.Plan(Route, Start, Goal, Path));
			AITEST_TRUE("the path enters the sloped room", Path.GetBounds().Max.X > FlatRoomSizeInCells);
			AITEST_TRUE("by less than the tolerance", Path.GetBounds().Max.X < FlatRoomSizeInCells + ToleranceInCells);
			AITEST_TRUE("the sloped room is kept", OnDemand.GetKeptPolygons().FindPolyIndex(static_cast<NavNodeRef>(Sloped)) != INDEX_NONE);

			FPolygonFreeSpace Built(Params);
			AITEST_TRUE("the built free space builds", Mesh.Build(Seeds, Route, RangeInCells, Built));
			const double RequiredRadius = Built.GetSlopeCorrectedRadius(Path, RadiusInCells);
			AITEST_TRUE("the slope grows the radius", RequiredRadius > RadiusInCells * (1. + NegligibleRadiusGrowth));
			for (const FArcPath::FPrimitive& Primitive : Path.Primitives)
			{
				AITEST_TRUE(FString::Printf(TEXT("an arc of radius %f turns no tighter than the slope needs, %f"), Primitive.Radius, RequiredRadius)
					, Primitive.Type == EArcPathPrimitive::Straight || Primitive.Radius * (1. + NegligibleRadiusGrowth) >= RequiredRadius);
			}

			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_OnDemandFreeSpaceKeepsASlopedNeighborEnteredWithinTheTolerance
		, "System.AI.NavDrivablePath.OnDemandFreeSpace.KeepsASlopedNeighborEnteredWithinTheTolerance");

	/**
	 * A path that starts within the gap reach of the seed, but far from its portals, is reached by the flood through the polygon above
	 * both, as the built free space reaches it (BugHawk 966653).
	 */
	struct FNavDrivablePathTest_OnDemandFreeSpaceFloodsWhenTheGapPortalsLeadAway : FAITestBase
	{
		virtual bool InstantTest() override
		{
			constexpr double RangeInCells = 300.;
			constexpr double SeedSizeInCells = 100.;
			constexpr double TargetMinXInCells = 102.;
			constexpr double MaxXInCells = 200.;
			constexpr double MiddleYInCells = 50.;
			constexpr double PathStartXInCells = TargetMinXInCells + 0.5;
			FPortalMesh Mesh;
			const int32 Seed = Mesh.Polygons.AddRectangle(0., 0., SeedSizeInCells, SeedSizeInCells, 0.);
			const int32 Target = Mesh.Polygons.AddRectangle(TargetMinXInCells, 0., MaxXInCells, SeedSizeInCells, 0.);
			const int32 Above = Mesh.Polygons.AddRectangle(0., SeedSizeInCells, MaxXInCells, MaxXInCells, 0.);
			Mesh.Portals.Add({ Seed, Above, FVector2D(0., SeedSizeInCells), FVector2D(SeedSizeInCells, SeedSizeInCells) });
			Mesh.Portals.Add({ Above, Target, FVector2D(TargetMinXInCells, SeedSizeInCells), FVector2D(MaxXInCells, SeedSizeInCells) });
			const NavNodeRef Seeds[] = { static_cast<NavNodeRef>(Seed) };
			const FVector2D Route[] = { FVector2D(10., MiddleYInCells), FVector2D(90., MiddleYInCells) };
			const FNavDrivablePathPlanParams Params = MakeTolerantParams(GapTestBucketSizeInCells, GapTestToleranceInCells);
			// Starts 2.5 past the seed: beyond its tolerance, within its gap reach.
			const FArcPath Path = MakeStraightPath(FVector2D(PathStartXInCells, MiddleYInCells), FVector2D(190., MiddleYInCells));

			FPolygonFreeSpace Built(Params);
			AITEST_TRUE("the built free space builds", Mesh.Build(Seeds, Route, RangeInCells, Built));
			AITEST_TRUE("and holds the path", Built.IsArcPathInside(Path));
			FOnDemandPolygonFreeSpace OnDemand(Params);
			AITEST_TRUE("the on-demand free space starts", Mesh.Start(Seeds, Route, RangeInCells, OnDemand));
			AITEST_TRUE("and holds the path too", OnDemand.IsArcPathInside(Path));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_OnDemandFreeSpaceFloodsWhenTheGapPortalsLeadAway
		, "System.AI.NavDrivablePath.OnDemandFreeSpace.FloodsWhenTheGapPortalsLeadAway");

	/**
	 * With a tolerance larger than the bucket, a path that starts past the range, more than a bucket beyond the seed, still finds the
	 * portal to the room it lies in (BugHawk 966654).
	 */
	struct FNavDrivablePathTest_OnDemandFreeSpaceReachesAPortalPastOneBucket : FAITestBase
	{
		virtual bool InstantTest() override
		{
			constexpr double RangeInCells = 300.;
			constexpr double WideRoomSizeInCells = 2000.;
			constexpr double MiddleYInCells = 1000.;
			constexpr float LargeToleranceInCells = 1000.f;
			constexpr double NextRoomMaxXInCells = 2. * WideRoomSizeInCells;
			constexpr double RouteStartXInCells = WideRoomSizeInCells / 2.;
			constexpr double RouteEndXInCells = WideRoomSizeInCells - 10.;
			constexpr double PathStartXInCells = WideRoomSizeInCells + 1200.;
			constexpr double PathEndXInCells = WideRoomSizeInCells + 1800.;
			FPortalMesh Mesh;
			const int32 Seed = Mesh.Polygons.AddRectangle(0., 0., WideRoomSizeInCells, WideRoomSizeInCells, 0.);
			const int32 Next = Mesh.Polygons.AddRectangle(WideRoomSizeInCells, 0., NextRoomMaxXInCells, WideRoomSizeInCells, 0.);
			Mesh.Portals.Add({ Seed, Next, FVector2D(WideRoomSizeInCells, 0.), FVector2D(WideRoomSizeInCells, WideRoomSizeInCells) });
			const NavNodeRef Seeds[] = { static_cast<NavNodeRef>(Seed) };
			const FVector2D Route[] = { FVector2D(RouteStartXInCells, MiddleYInCells), FVector2D(RouteEndXInCells, MiddleYInCells) };
			const FNavDrivablePathPlanParams Params = MakeTolerantParams(GapTestBucketSizeInCells, LargeToleranceInCells);
			// Starts 1200 past the seed: beyond its tolerance and one bucket, past the range from the route.
			const FArcPath Path = MakeStraightPath(FVector2D(PathStartXInCells, MiddleYInCells), FVector2D(PathEndXInCells, MiddleYInCells));

			FPolygonFreeSpace Built(Params);
			AITEST_TRUE("the built free space builds", Mesh.Build(Seeds, Route, RangeInCells, Built));
			AITEST_TRUE("and holds the path", Built.IsArcPathInside(Path));
			FOnDemandPolygonFreeSpace OnDemand(Params);
			AITEST_TRUE("the on-demand free space starts", Mesh.Start(Seeds, Route, RangeInCells, OnDemand));
			AITEST_TRUE("and holds the path too", OnDemand.IsArcPathInside(Path));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_OnDemandFreeSpaceReachesAPortalPastOneBucket
		, "System.AI.NavDrivablePath.OnDemandFreeSpace.ReachesAPortalPastOneBucket");

	/**
	 * A path that crosses the portal to a sliver at a shallow angle, and leaves the seed's tolerance far from that portal, past the
	 * range, keeps the sliver (BugHawk 966652).
	 */
	struct FNavDrivablePathTest_OnDemandFreeSpaceKeepsANeighborCrossedAtAShallowAngle : FAITestBase
	{
		virtual bool InstantTest() override
		{
			constexpr double RangeInCells = 5.;
			FPortalMesh Mesh;
			const int32 Seed = Mesh.Polygons.AddRectangle(0., -100., 200., 0., 0.);
			const int32 Sliver = Mesh.Polygons.Polys.Add({ FVector(0., 0., 0.), FVector(100., 0., 0.), FVector(140., 5., 0.) });
			Mesh.Portals.Add({ Seed, Sliver, FVector2D(0., 0.), FVector2D(100., 0.) });
			const NavNodeRef Seeds[] = { static_cast<NavNodeRef>(Seed) };
			const FVector2D Route[] = { FVector2D(50., -50.), FVector2D(99., -1.) };
			const FNavDrivablePathPlanParams Params = MakeTolerantParams(GapTestBucketSizeInCells, GapTestToleranceInCells);
			// The path crosses the portal at x 99 at a shallow angle and ends inside the sliver.
			const FArcPath Path = MakeStraightPath(FVector2D(91., -1.), FVector2D(131., 4.));

			FPolygonFreeSpace Built(Params);
			AITEST_TRUE("the built free space builds", Mesh.Build(Seeds, Route, RangeInCells, Built));
			AITEST_TRUE("and holds the path", Built.IsArcPathInside(Path));
			FOnDemandPolygonFreeSpace OnDemand(Params);
			AITEST_TRUE("the on-demand free space starts", Mesh.Start(Seeds, Route, RangeInCells, OnDemand));
			AITEST_TRUE("and holds the path too", OnDemand.IsArcPathInside(Path));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_OnDemandFreeSpaceKeepsANeighborCrossedAtAShallowAngle
		, "System.AI.NavDrivablePath.OnDemandFreeSpace.KeepsANeighborCrossedAtAShallowAngle");

	/**
	 * A path through a vertex that two kept polygons share is covered with no gap. The slope radius query keeps the polygons between the
	 * two around that vertex, through which the lift of FArcNavMeshPath joins them (BugHawk 970677).
	 */
	struct FNavDrivablePathTest_OnDemandFreeSpaceKeepsThePolygonsAroundASharedVertex : FAITestBase
	{
		virtual bool InstantTest() override
		{
			// Four rooms meet at one vertex; the seeds are the two that share only that vertex.
			constexpr double FarEdgeInCells = 2. * RoomSizeInCells;
			FPortalMesh Mesh;
			const int32 SouthWest = Mesh.Polygons.AddRectangle(0., 0., RoomSizeInCells, RoomSizeInCells, 0.);
			const int32 SouthEast = Mesh.Polygons.AddRectangle(RoomSizeInCells, 0., FarEdgeInCells, RoomSizeInCells, 0.);
			const int32 NorthEast = Mesh.Polygons.AddRectangle(RoomSizeInCells, RoomSizeInCells, FarEdgeInCells, FarEdgeInCells, 0.);
			const int32 NorthWest = Mesh.Polygons.AddRectangle(0., RoomSizeInCells, RoomSizeInCells, FarEdgeInCells, 0.);
			const FVector2D SharedVertex(RoomSizeInCells, RoomSizeInCells);
			Mesh.Portals.Add({ SouthWest, SouthEast, FVector2D(RoomSizeInCells, 0.), SharedVertex });
			Mesh.Portals.Add({ SouthEast, NorthEast, SharedVertex, FVector2D(FarEdgeInCells, RoomSizeInCells) });
			Mesh.Portals.Add({ NorthEast, NorthWest, SharedVertex, FVector2D(RoomSizeInCells, FarEdgeInCells) });
			Mesh.Portals.Add({ NorthWest, SouthWest, FVector2D(0., RoomSizeInCells), SharedVertex });
			const NavNodeRef Seeds[] = { static_cast<NavNodeRef>(SouthWest), static_cast<NavNodeRef>(NorthEast) };
			// The path runs along the diagonal of the two seeds, through the shared vertex.
			const FVector2D Route[] = { FVector2D(5., 5.), FVector2D(15., 15.) };
			const FArcPath Path = MakeStraightPath(Route[0], Route[1]);
			const FNavDrivablePathPlanParams Params = MakeTolerantParams(GapTestBucketSizeInCells, GapTestToleranceInCells);

			FOnDemandPolygonFreeSpace OnDemand(Params);
			AITEST_TRUE("the on-demand free space starts", Mesh.Start(Seeds, Route, TwoRoomRangeInCells, OnDemand));
			AITEST_TRUE("the two seeds hold the path", OnDemand.IsArcPathInside(Path));
			AITEST_EQUAL("with no gap, so the cover keeps nothing", OnDemand.GetKeptPolygons().NumPolys(), 2);
			AITEST_TRUE("the slope radius is known", OnDemand.GetSlopeCorrectedRadius(Path, Params.MinTurnRadius) != UnknownSlopeRadius);
			AITEST_TRUE("and its query keeps the room south-east of the vertex"
				, OnDemand.GetKeptPolygons().FindPolyIndex(static_cast<NavNodeRef>(SouthEast)) != INDEX_NONE);
			AITEST_TRUE("and the room north-west of it"
				, OnDemand.GetKeptPolygons().FindPolyIndex(static_cast<NavNodeRef>(NorthWest)) != INDEX_NONE);
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_OnDemandFreeSpaceKeepsThePolygonsAroundASharedVertex
		, "System.AI.NavDrivablePath.OnDemandFreeSpace.KeepsThePolygonsAroundASharedVertex");

	/**
	 * A path along the edge a flat seed shares with a sloped room is covered with no gap. The slope radius query keeps the sloped room, so
	 * the radius grows by its slope as on the built free space.
	 */
	struct FNavDrivablePathTest_OnDemandFreeSpaceKeepsANeighborAlongASharedEdge : FAITestBase
	{
		virtual bool InstantTest() override
		{
			constexpr float RadiusInCells = 2.f;
			constexpr double SlopedRoomMaxYInCells = 2. * RoomSizeInCells;
			constexpr double SlopeRiseInCells = 5.;
			constexpr double PathStartXInCells = 3.;
			constexpr double PathEndXInCells = 7.;
			FPortalMesh Mesh;
			const int32 Flat = Mesh.Polygons.AddRectangle(0., 0., RoomSizeInCells, RoomSizeInCells, 0.);
			const int32 Sloped = Mesh.Polygons.Polys.Add({ FVector(0., RoomSizeInCells, 0.), FVector(RoomSizeInCells, RoomSizeInCells, 0.)
				, FVector(RoomSizeInCells, SlopedRoomMaxYInCells, SlopeRiseInCells), FVector(0., SlopedRoomMaxYInCells, SlopeRiseInCells) });
			Mesh.Portals.Add({ Flat, Sloped, FVector2D(0., RoomSizeInCells), FVector2D(RoomSizeInCells, RoomSizeInCells) });
			const NavNodeRef Seeds[] = { static_cast<NavNodeRef>(Flat) };
			const FVector2D Route[] = { SeedRouteStart, SeedRouteEnd };
			// The path runs along the shared edge and stops 3 short of each of its ends, far past the tolerance.
			const FArcPath Path = MakeStraightPath(FVector2D(PathStartXInCells, RoomSizeInCells), FVector2D(PathEndXInCells, RoomSizeInCells));
			const FNavDrivablePathPlanParams Params = MakeCellUnitParams(RadiusInCells);

			FOnDemandPolygonFreeSpace OnDemand(Params);
			AITEST_TRUE("the on-demand free space starts", Mesh.Start(Seeds, Route, TwoRoomRangeInCells, OnDemand));
			AITEST_TRUE("the seed holds the path", OnDemand.IsArcPathInside(Path));
			AITEST_EQUAL("with no gap, so the cover keeps nothing", OnDemand.GetKeptPolygons().NumPolys(), 1);
			const double SlopeRadius = OnDemand.GetSlopeCorrectedRadius(Path, RadiusInCells);
			AITEST_TRUE("the slope radius query keeps the sloped room"
				, OnDemand.GetKeptPolygons().FindPolyIndex(static_cast<NavNodeRef>(Sloped)) != INDEX_NONE);
			AITEST_TRUE("whose slope grows the radius", SlopeRadius > RadiusInCells * (1. + NegligibleRadiusGrowth));

			FPolygonFreeSpace Built(Params);
			AITEST_TRUE("the built free space builds", Mesh.Build(Seeds, Route, TwoRoomRangeInCells, Built));
			AITEST_TRUE("to the radius the built free space gives"
				, FMath::IsNearlyEqual(SlopeRadius, Built.GetSlopeCorrectedRadius(Path, RadiusInCells)));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_OnDemandFreeSpaceKeepsANeighborAlongASharedEdge
		, "System.AI.NavDrivablePath.OnDemandFreeSpace.KeepsANeighborAlongASharedEdge");

	/**
	 * Detour stores a tile-border portal in 255ths of its edge and rounds its far end down. A path that enters a sloped room within the
	 * tolerance, past that rounded end, still keeps the room (BugHawk 976354).
	 */
	struct FNavDrivablePathTest_OnDemandFreeSpaceKeepsANeighborPastARoundedPortalEnd : FAITestBase
	{
		virtual bool InstantTest() override
		{
			constexpr float RadiusInCells = 2.f;
			constexpr float ToleranceInCells = 0.01f;
			constexpr double FlatRoomSizeInCells = 20.;
			constexpr double SlopedRoomMaxXInCells = 30.;
			constexpr double SlopeRiseInCells = 5.;
			constexpr double LinkSpanSteps = 255.;
			constexpr double RoundedPortalEndYInCells = FlatRoomSizeInCells * (LinkSpanSteps - 1.) / LinkSpanSteps;
			constexpr double PathYInCells = FlatRoomSizeInCells - ToleranceInCells;
			constexpr double PathStartXInCells = 10.;
			constexpr double PathEndXInCells = FlatRoomSizeInCells + ToleranceInCells / 2.;
			FPortalMesh Mesh;
			const int32 Flat = Mesh.Polygons.AddRectangle(0., 0., FlatRoomSizeInCells, FlatRoomSizeInCells, 0.);
			const int32 Sloped = Mesh.Polygons.Polys.Add({ FVector(FlatRoomSizeInCells, 0., 0.), FVector(SlopedRoomMaxXInCells, 0., SlopeRiseInCells)
				, FVector(SlopedRoomMaxXInCells, FlatRoomSizeInCells, SlopeRiseInCells), FVector(FlatRoomSizeInCells, FlatRoomSizeInCells, 0.) });
			Mesh.Portals.Add({ Flat, Sloped, FVector2D(FlatRoomSizeInCells, 0.), FVector2D(FlatRoomSizeInCells, RoundedPortalEndYInCells) });
			const NavNodeRef Seeds[] = { static_cast<NavNodeRef>(Flat) };
			const FVector2D Route[] = { SeedRouteStart, SeedRouteEnd };
			// The path stops half a tolerance inside the sloped room, 0.07 past the portal's rounded end, which is more than the gap reach.
			const FArcPath Path = MakeStraightPath(FVector2D(PathStartXInCells, PathYInCells), FVector2D(PathEndXInCells, PathYInCells));
			const FNavDrivablePathPlanParams Params = MakeTolerantParams(RadiusInCells, ToleranceInCells);

			FOnDemandPolygonFreeSpace OnDemand(Params);
			AITEST_TRUE("the on-demand free space starts", Mesh.Start(Seeds, Route, TwoRoomRangeInCells, OnDemand));
			AITEST_TRUE("the seed holds the path", OnDemand.IsArcPathInside(Path));
			AITEST_EQUAL("with no gap, so the cover keeps nothing", OnDemand.GetKeptPolygons().NumPolys(), 1);
			const double SlopeRadius = OnDemand.GetSlopeCorrectedRadius(Path, RadiusInCells);
			AITEST_TRUE("the slope radius query keeps the sloped room"
				, OnDemand.GetKeptPolygons().FindPolyIndex(static_cast<NavNodeRef>(Sloped)) != INDEX_NONE);

			FPolygonFreeSpace Built(Params);
			AITEST_TRUE("the built free space builds", Mesh.Build(Seeds, Route, TwoRoomRangeInCells, Built));
			AITEST_TRUE("and gives the radius the built free space gives"
				, FMath::IsNearlyEqual(SlopeRadius, Built.GetSlopeCorrectedRadius(Path, RadiusInCells)));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_OnDemandFreeSpaceKeepsANeighborPastARoundedPortalEnd
		, "System.AI.NavDrivablePath.OnDemandFreeSpace.KeepsANeighborPastARoundedPortalEnd");

	/**
	 * The cover takes a gap between two rooms under its rounding slack as covered. When only the flood reaches the room past such a gap,
	 * and that room does not hold the gap point itself, the path is still held, as on the built free space (BugHawk 976355).
	 */
	struct FNavDrivablePathTest_OnDemandFreeSpaceHoldsAPathOverAGapUnderTheCoverSlack : FAITestBase
	{
		virtual bool InstantTest() override
		{
			constexpr double RangeInCells = 20000.;
			constexpr double WestMaxXInCells = 5000.;
			constexpr double GapInCells = 5e-6;
			constexpr double EastMinXInCells = WestMaxXInCells + GapInCells;
			constexpr double EastMaxXInCells = 10000.;
			constexpr double BelowMinYInCells = -RoomSizeInCells;
			constexpr double MiddleYInCells = RoomSizeInCells / 2.;
			FPortalMesh Mesh;
			const int32 West = Mesh.Polygons.AddRectangle(0., 0., WestMaxXInCells, RoomSizeInCells, 0.);
			const int32 East = Mesh.Polygons.AddRectangle(EastMinXInCells, 0., EastMaxXInCells, RoomSizeInCells, 0.);
			const int32 Below = Mesh.Polygons.AddRectangle(0., BelowMinYInCells, EastMaxXInCells, 0., 0.);
			Mesh.Portals.Add({ West, Below, FVector2D(0., 0.), FVector2D(WestMaxXInCells, 0.) });
			Mesh.Portals.Add({ Below, East, FVector2D(EastMinXInCells, 0.), FVector2D(EastMaxXInCells, 0.) });
			const NavNodeRef Seeds[] = { static_cast<NavNodeRef>(West) };
			const FVector2D Route[] = { FVector2D(10., MiddleYInCells), FVector2D(4990., MiddleYInCells) };
			// With no tolerance the east room, 0.000005 past the west one, does not hold the point where the west room's cover ends.
			const FNavDrivablePathPlanParams Params = MakeTolerantParams(GapTestBucketSizeInCells, 0.f);
			const FArcPath Path = MakeStraightPath(FVector2D(1., MiddleYInCells), FVector2D(9999., MiddleYInCells));

			FPolygonFreeSpace Built(Params);
			AITEST_TRUE("the built free space builds", Mesh.Build(Seeds, Route, RangeInCells, Built));
			AITEST_TRUE("and holds the path", Built.IsArcPathInside(Path));
			FOnDemandPolygonFreeSpace OnDemand(Params);
			AITEST_TRUE("the on-demand free space starts", Mesh.Start(Seeds, Route, RangeInCells, OnDemand));
			AITEST_TRUE("and holds the path too", OnDemand.IsArcPathInside(Path));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_OnDemandFreeSpaceHoldsAPathOverAGapUnderTheCoverSlack
		, "System.AI.NavDrivablePath.OnDemandFreeSpace.HoldsAPathOverAGapUnderTheCoverSlack");

	/**
	 * After a failed neighbor query the free space rejects every chain of the corner arcs, also the chain with no primitive between a
	 * state and itself, and the plan fails (BugHawk 976319).
	 */
	struct FNavDrivablePathTest_OnDemandFreeSpaceFailsTheCornerArcsAfterANeighborQueryFails : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FTwoRoomMesh Rooms;
			Rooms.bFailPortals = true;
			const NavNodeRef Seeds[] = { 0 };
			const FVector2D Route[] = { SeedRouteStart, SeedRouteEnd };
			const FNavDrivablePathPlanParams Params = MakeCornerArcParams(Maps::TurnRadiusInCells);
			FOnDemandPolygonFreeSpace FreeSpace(Params);
			AITEST_TRUE("the start asks no neighbor", Rooms.Start(Seeds, Route, FreeSpace));
			AITEST_FALSE("a path into the next room asks and fails", FreeSpace.IsArcPathInside(MakeStraightPath(SeedMiddle, NextRoomMiddle)));
			const FDirectedLocation2D State(SeedMiddle, 0.);
			FCornerArcPlanner Planner(FreeSpace, Params);
			FArcPath Path;
			AITEST_FALSE("the corner arcs fail from a state to itself", Planner.Plan(Route, State, State, Path));
			const FDirectedLocation2D Start(SeedWest, 0.);
			const FDirectedLocation2D Goal(SeedEast, 0.);
			AITEST_FALSE("and between two states of the seed", Planner.Plan(Route, Start, Goal, Path));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_OnDemandFreeSpaceFailsTheCornerArcsAfterANeighborQueryFails
		, "System.AI.NavDrivablePath.OnDemandFreeSpace.FailsTheCornerArcsAfterANeighborQueryFails");

	/**
	 * A corridor of forty rooms holds more kept polygons than the free space scans one by one, so it finds the polygons near a primitive
	 * through the buckets. The slope radius query still keeps the sloped room beside the path, as on the built free space (BugHawk 977192).
	 */
	struct FNavDrivablePathTest_OnDemandFreeSpaceKeepsANeighborOfALongCorridor : FAITestBase
	{
		virtual bool InstantTest() override
		{
			constexpr float RadiusInCells = 2.f;
			constexpr int32 NumRooms = 40;
			constexpr int32 RoomBesideTheSlope = 35;
			constexpr double SlopedRoomMinXInCells = RoomBesideTheSlope * RoomSizeInCells;
			constexpr double SlopedRoomMaxXInCells = SlopedRoomMinXInCells + RoomSizeInCells;
			constexpr double SlopedRoomMaxYInCells = 2. * RoomSizeInCells;
			constexpr double SlopeRiseInCells = 5.;
			constexpr double PathStartXInCells = SlopedRoomMinXInCells + 3.;
			constexpr double PathEndXInCells = SlopedRoomMaxXInCells - 3.;
			constexpr double MiddleYInCells = RoomSizeInCells / 2.;
			constexpr double RouteStartXInCells = RoomSizeInCells / 2.;
			constexpr double RouteEndXInCells = NumRooms * RoomSizeInCells - RouteStartXInCells;
			FPortalMesh Mesh;
			TArray<NavNodeRef> Seeds;
			for (int32 Room = 0; Room < NumRooms; ++Room)
			{
				const double MinX = Room * RoomSizeInCells;
				Seeds.Add(static_cast<NavNodeRef>(Mesh.Polygons.AddRectangle(MinX, 0., MinX + RoomSizeInCells, RoomSizeInCells, 0.)));
				if (Room > 0)
				{
					Mesh.Portals.Add({ Room - 1, Room, FVector2D(MinX, 0.), FVector2D(MinX, RoomSizeInCells) });
				}
			}

			const int32 Sloped = Mesh.Polygons.Polys.Add({ FVector(SlopedRoomMinXInCells, RoomSizeInCells, 0.)
				, FVector(SlopedRoomMaxXInCells, RoomSizeInCells, 0.)
				, FVector(SlopedRoomMaxXInCells, SlopedRoomMaxYInCells, SlopeRiseInCells)
				, FVector(SlopedRoomMinXInCells, SlopedRoomMaxYInCells, SlopeRiseInCells) });
			Mesh.Portals.Add({ RoomBesideTheSlope, Sloped, FVector2D(SlopedRoomMinXInCells, RoomSizeInCells)
				, FVector2D(SlopedRoomMaxXInCells, RoomSizeInCells) });
			const FVector2D Route[] = { FVector2D(RouteStartXInCells, MiddleYInCells), FVector2D(RouteEndXInCells, MiddleYInCells) };
			// The path runs along the edge that room 35 shares with the sloped room.
			const FArcPath Path = MakeStraightPath(FVector2D(PathStartXInCells, RoomSizeInCells), FVector2D(PathEndXInCells, RoomSizeInCells));
			const FNavDrivablePathPlanParams Params = MakeCellUnitParams(RadiusInCells);

			FOnDemandPolygonFreeSpace OnDemand(Params);
			AITEST_TRUE("the on-demand free space starts", Mesh.Start(Seeds, Route, TwoRoomRangeInCells, OnDemand));
			AITEST_TRUE("the corridor holds the path", OnDemand.IsArcPathInside(Path));
			AITEST_EQUAL("with no gap, so the cover keeps the forty rooms only", OnDemand.GetKeptPolygons().NumPolys(), NumRooms);
			const double SlopeRadius = OnDemand.GetSlopeCorrectedRadius(Path, RadiusInCells);
			AITEST_TRUE("the slope radius query keeps the sloped room"
				, OnDemand.GetKeptPolygons().FindPolyIndex(static_cast<NavNodeRef>(Sloped)) != INDEX_NONE);
			AITEST_EQUAL("and no other room", OnDemand.GetKeptPolygons().NumPolys(), NumRooms + 1);
			AITEST_TRUE("whose slope grows the radius", SlopeRadius > RadiusInCells * (1. + NegligibleRadiusGrowth));

			FPolygonFreeSpace Built(Params);
			AITEST_TRUE("the built free space builds", Mesh.Build(Seeds, Route, TwoRoomRangeInCells, Built));
			AITEST_TRUE("to the radius the built free space gives"
				, FMath::IsNearlyEqual(SlopeRadius, Built.GetSlopeCorrectedRadius(Path, RadiusInCells)));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_OnDemandFreeSpaceKeepsANeighborOfALongCorridor
		, "System.AI.NavDrivablePath.OnDemandFreeSpace.KeepsANeighborOfALongCorridor");

	/**
	 * Plans a preset map on the polygon-source overload, then again with the seeds and the route read from the result and the debug
	 * geometry that the second plan writes to: same stage, same path length (BugHawk 976322, 976323).
	 */
	struct FNavDrivablePathTest_OnDemandFreeSpacePlansAgainFromItsOwnResult : FAITestBase
	{
		virtual bool InstantTest() override
		{
			constexpr double LengthToleranceInCells = 1e-6;
			const FNavDrivablePathPlanParams Params = MakeCornerArcParams(Maps::TurnRadiusInCells);
			FTestScenario Scenario;
			AITEST_TRUE("the first preset map has a corridor"
				, TryBuildScenario(Maps::NamedMaps[0].Make(), Maps::AgentRadiusInCells, nullptr, Scenario));
			FPlanOutcome Outcome = PlanOnPolygonSource(Scenario, Params);
			AITEST_TRUE("the first plan succeeds", Outcome.bPlanned);
			AITEST_TRUE("and records its route", Outcome.Debug.Route.Num() >= 2);
			const ENavDrivablePathPlanStage FirstStage = Outcome.Result.Stats.Stage;
			const double FirstLength = Outcome.Result.ArcPath.GetLength();

			const FTestNavMesh& Mesh = Scenario.Mesh;
			const auto GetPolyVertices = [&Mesh](const NavNodeRef NodeRef, TArray<FVector>& OutVertices)
			{
				return GetMeshPolyVertices(Mesh, NodeRef, OutVertices);
			};

			const auto GetNeighborPortals = [&Mesh](const NavNodeRef NodeRef, TArray<FNavigationPortalEdge>& OutPortals)
			{
				return AppendMeshPolyPortals(Mesh, NodeRef, OutPortals);
			};

			const FPlanner Planner;
			const bool bPlannedAgain = Planner.Plan(FPolygonSource{ Outcome.Result.PathCorridor, GetPolyVertices, GetNeighborPortals }
				, Outcome.Debug.Route
				, ToDirectedLocation(Scenario.Start)
				, ToDirectedLocation(Scenario.Goal)
				, Params
				, Outcome.Result
				, &Outcome.Debug);
			AITEST_TRUE("the second plan succeeds", bPlannedAgain);
			AITEST_TRUE("at the same stage", Outcome.Result.Stats.Stage == FirstStage);
			AITEST_TRUE("with the same path length"
				, FMath::IsNearlyEqual(Outcome.Result.ArcPath.GetLength(), FirstLength, LengthToleranceInCells));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_OnDemandFreeSpacePlansAgainFromItsOwnResult
		, "System.AI.NavDrivablePath.OnDemandFreeSpace.PlansAgainFromItsOwnResult");

	/**
	 * Plans every preset map's own pair with the retries through the prebuilt overload, whose corner arcs run on a built free space, and
	 * through the polygon-source overload, whose corner arcs run on demand as the navmesh overload's do: same stage, same path length.
	 */
	struct FNavDrivablePathTest_OnDemandFreeSpacePlansThePresetMapsAsTheBuiltFreeSpaceDoes : FAITestBase
	{
		virtual bool InstantTest() override
		{
			constexpr double LengthToleranceInCells = 1e-6;
			const FNavDrivablePathPlanParams Params = MakeCornerArcParams(Maps::TurnRadiusInCells);
			AITEST_TRUE("the params give the corner arcs a free space of their own", Params.HasCornerArcFreeSpace());
			FFragmentParams Fragments;
			Fragments.TargetArea = PresetPairs::FragmentTargetAreaInCells;
			int32 NumByCornerArcs = 0;
			for (const Maps::FNamedMap& Map : Maps::NamedMaps)
			{
				for (const bool bOnFragments : { false, true })
				{
					const FString Name = FString::Printf(TEXT("%s on %s"), Map.Name, bOnFragments ? TEXT("fragments") : TEXT("rectangles"));
					FTestScenario Scenario;
					AITEST_TRUE(FString::Printf(TEXT("%s has a corridor"), *Name)
						, TryBuildScenario(Map.Make(), Maps::AgentRadiusInCells, bOnFragments ? &Fragments : nullptr, Scenario));
					FRetryPlanOutcome OnBuilt;
					PlanWithRetries(Scenario, Params, OnBuilt);
					FRetryPlanOutcome OnDemand;
					PlanWithRetries(Scenario, Params, [&Params](const FTestScenario& Attempt)
					{
						return PlanOnPolygonSource(Attempt, Params);
					}, OnDemand);
					const FPlanResult& BuiltResult = OnBuilt.Last.Result;
					const FPlanResult& OnDemandResult = OnDemand.Last.Result;
					AITEST_TRUE(FString::Printf(TEXT("%s: both overloads plan, or both fail"), *Name)
						, OnDemand.Last.bPlanned == OnBuilt.Last.bPlanned);
					AITEST_TRUE(FString::Printf(TEXT("%s: after as many attempts"), *Name)
						, OnDemand.AttemptResults.Num() == OnBuilt.AttemptResults.Num());
					AITEST_TRUE(FString::Printf(TEXT("%s: at the same stage"), *Name), OnDemandResult.Stats.Stage == BuiltResult.Stats.Stage);
					AITEST_TRUE(FString::Printf(TEXT("%s: with the same path length"), *Name)
						, FMath::IsNearlyEqual(OnDemandResult.ArcPath.GetLength(), BuiltResult.ArcPath.GetLength(), LengthToleranceInCells));
					NumByCornerArcs += OnDemandResult.Stats.Stage == ENavDrivablePathPlanStage::CornerArcs ? 1 : 0;
				}
			}

			AITEST_TRUE("the corner arcs planned at least one map on demand", NumByCornerArcs > 0);
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_OnDemandFreeSpacePlansThePresetMapsAsTheBuiltFreeSpaceDoes
		, "System.AI.NavDrivablePath.OnDemandFreeSpace.PlansThePresetMapsAsTheBuiltFreeSpaceDoes");
}
