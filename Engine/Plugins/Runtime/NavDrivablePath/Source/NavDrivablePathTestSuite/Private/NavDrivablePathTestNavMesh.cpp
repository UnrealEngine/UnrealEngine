// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavDrivablePathTestNavMesh.h"
#include "Algo/HeapPop.h"
#include "Algo/HeapPush.h"
#include "Algo/Reverse.h"
#include "Containers/Map.h"
#include "Math/UnrealMathUtility.h"
#include "NavDrivablePathTestGrid.h"
#include "NavDrivablePathTestsCommon.h"
#include "Templates/TypeHash.h"

namespace UE::NavDrivablePath::Test
{
	namespace
	{
		bool IsSamePoint(const FVector2D& A, const FVector2D& B)
		{
			return FVector2D::Distance(A, B) < LocatePointTolerance;
		}

		/**
		 * The search state of FindCorridor holds the portal crossed into ToPoly. The cost of leaving a polygon depends on the portal it
		 * was entered through, so two routes into one polygon through different portals both stay open. The start has no portal.
		 */
		struct FCrossing
		{
			int32 Portal = INDEX_NONE;
			int32 ToPoly = INDEX_NONE;

			bool operator==(const FCrossing& Other) const
			{
				return Portal == Other.Portal && ToPoly == Other.ToPoly;
			}
		};

		uint32 GetTypeHash(const FCrossing& Crossing)
		{
			return HashCombineFast(::GetTypeHash(Crossing.Portal), ::GetTypeHash(Crossing.ToPoly));
		}
	}

	int32 FTestNavMesh::AddPoly(const TConstArrayView<FVector2D> Vertices)
	{
		FPoly& Poly = Polys.AddDefaulted_GetRef();
		Poly.Vertices2D = Vertices;
		Planar::BuildHalfPlanes(Poly.Vertices2D, Poly.HalfPlanes);
		for (const FVector2D& Vertex : Vertices)
		{
			Poly.Bounds += Vertex;
			Poly.Center += Vertex;
		}

		Poly.Center /= FMath::Max(1, Vertices.Num());
		return Polys.Num() - 1;
	}

	int32 FTestNavMesh::AddPortal(const int32 PolyA, const int32 PolyB, const FVector2D& EndA, const FVector2D& EndB)
	{
		const int32 PortalIndex = Portals.Add(FPortal{ PolyA, PolyB, EndA, EndB });
		Polys[PolyA].Portals.Add(PortalIndex);
		Polys[PolyB].Portals.Add(PortalIndex);
		return PortalIndex;
	}

	int32 FTestNavMesh::GetOtherPoly(const int32 PortalIndex, const int32 PolyIndex) const
	{
		const FPortal& Portal = Portals[PortalIndex];
		return Portal.PolyA == PolyIndex ? Portal.PolyB : Portal.PolyA;
	}

	FTestNavMesh::FOrientedPortal FTestNavMesh::GetOrientedPortal(const int32 PortalIndex, const int32 FromPoly) const
	{
		const FPortal& Portal = Portals[PortalIndex];
		FOrientedPortal Oriented;
		Oriented.ToPoly = GetOtherPoly(PortalIndex, FromPoly);
		// The travel direction runs between the polygon centers.
		const FVector2D Travel = Polys[Oriented.ToPoly].Center - Polys[FromPoly].Center;
		const bool bEndBIsCounterClockwise = TriangleDoubleArea(FVector2D::ZeroVector, Travel, Portal.EndB - Portal.EndA) > 0.;
		Oriented.CounterClockwiseEnd = bEndBIsCounterClockwise ? Portal.EndB : Portal.EndA;
		Oriented.ClockwiseEnd = bEndBIsCounterClockwise ? Portal.EndA : Portal.EndB;
		return Oriented;
	}

	int32 FTestNavMesh::FindPolyContaining(const FVector2D& Point, const double Tolerance) const
	{
		for (int32 PolyIndex = 0; PolyIndex < Polys.Num(); ++PolyIndex)
		{
			const FPoly& Poly = Polys[PolyIndex];
			if (Poly.Bounds.ExpandBy(Tolerance).IsInside(Point) && Planar::IsPointInside(Poly.HalfPlanes, Point, Tolerance))
			{
				return PolyIndex;
			}
		}

		return INDEX_NONE;
	}

	void FTestNavMesh::GetPolyVertices3D(const int32 PolyIndex, TArray<FVector>& OutVertices) const
	{
		OutVertices.Reset();
		for (const FVector2D& Vertex : Polys[PolyIndex].Vertices2D)
		{
			OutVertices.Add(FVector(Vertex, 0.));
		}
	}

	FNavigationPortalEdge FTestNavMesh::MakePortalEdge(const int32 PortalIndex, const int32 FromPoly) const
	{
		const FOrientedPortal Oriented = GetOrientedPortal(PortalIndex, FromPoly);
		return FNavigationPortalEdge(FVector(Oriented.CounterClockwiseEnd, 0.), FVector(Oriented.ClockwiseEnd, 0.)
			, static_cast<NavNodeRef>(Oriented.ToPoly));
	}

	void BuildRectangleNavMesh(const FTestGrid& Grid, FTestNavMesh& OutMesh)
	{
		OutMesh = FTestNavMesh();
		TArray<FCellRect> Rects;
		DecomposeRectangles(Grid, Rects);
		const double Size = Grid.CellSize;
		for (const FCellRect& Rect : Rects)
		{
			const FVector2D Vertices[4] =
			{
				FVector2D(Rect.X0 * Size, Rect.Y0 * Size)
				, FVector2D(Rect.X1 * Size, Rect.Y0 * Size)
				, FVector2D(Rect.X1 * Size, Rect.Y1 * Size)
				, FVector2D(Rect.X0 * Size, Rect.Y1 * Size)
			};

			OutMesh.AddPoly(Vertices);
		}

		for (int32 First = 0; First < Rects.Num(); ++First)
		{
			const FCellRect& RectA = Rects[First];
			for (int32 Second = First + 1; Second < Rects.Num(); ++Second)
			{
				const FCellRect& RectB = Rects[Second];
				if (RectA.X1 == RectB.X0 || RectB.X1 == RectA.X0)
				{
					const int32 Y0 = FMath::Max(RectA.Y0, RectB.Y0);
					const int32 Y1 = FMath::Min(RectA.Y1, RectB.Y1);
					if (Y1 > Y0)
					{
						const int32 X = RectA.X1 == RectB.X0 ? RectA.X1 : RectB.X1;
						OutMesh.AddPortal(First, Second, FVector2D(X * Size, Y0 * Size), FVector2D(X * Size, Y1 * Size));
					}
				}
				else if (RectA.Y1 == RectB.Y0 || RectB.Y1 == RectA.Y0)
				{
					const int32 X0 = FMath::Max(RectA.X0, RectB.X0);
					const int32 X1 = FMath::Min(RectA.X1, RectB.X1);
					if (X1 > X0)
					{
						const int32 Y = RectA.Y1 == RectB.Y0 ? RectA.Y1 : RectB.Y1;
						OutMesh.AddPortal(First, Second, FVector2D(X0 * Size, Y * Size), FVector2D(X1 * Size, Y * Size));
					}
				}
			}
		}
	}

	bool FindCorridor(const FTestNavMesh& Mesh
		, const FVector2D& Start
		, const FVector2D& Goal
		, const TConstArrayView<int32> ExcludedPortals
		, FTestCorridor& OutCorridor)
	{
		OutCorridor.Polys.Reset();
		OutCorridor.Portals.Reset();
		const int32 StartPoly = Mesh.FindPolyContaining(Start, LocatePointTolerance);
		const int32 GoalPoly = Mesh.FindPolyContaining(Goal, LocatePointTolerance);
		if (StartPoly == INDEX_NONE || GoalPoly == INDEX_NONE)
		{
			return false;
		}

		if (StartPoly == GoalPoly)
		{
			OutCorridor.Polys.Add(StartPoly);
			return true;
		}

		struct FOpenEntry
		{
			double EstimatedTotal;
			double CostSoFar;
			FCrossing Crossing;
		};

		struct FReached
		{
			double CostSoFar = 0.;
			FCrossing Parent;
		};

		const auto Closer = [](const FOpenEntry& A, const FOpenEntry& B) { return A.EstimatedTotal < B.EstimatedTotal; };
		const auto GetMidpoint = [&Mesh, &Start](const FCrossing& Crossing)
		{
			return Crossing.Portal == INDEX_NONE ? Start : Mesh.Portals[Crossing.Portal].GetMidpoint();
		};

		TMap<FCrossing, FReached> Reached;
		TArray<FOpenEntry> Open;
		const FCrossing StartCrossing{ INDEX_NONE, StartPoly };
		Reached.Add(StartCrossing, FReached{});
		Open.Add(FOpenEntry{ FVector2D::Distance(Start, Goal), 0., StartCrossing });
		Algo::HeapPush(Open, Closer);
		FCrossing GoalCrossing;
		while (Open.Num() > 0)
		{
			FOpenEntry Node;
			Algo::HeapPop(Open, Closer);
			Node = Open.Pop(EAllowShrinking::No);
			if (Node.CostSoFar > Reached[Node.Crossing].CostSoFar)
			{
				continue;
			}

			if (Node.Crossing.ToPoly == GoalPoly)
			{
				GoalCrossing = Node.Crossing;
				break;
			}

			const FVector2D From = GetMidpoint(Node.Crossing);
			for (const int32 PortalIndex : Mesh.Polys[Node.Crossing.ToPoly].Portals)
			{
				if (PortalIndex == Node.Crossing.Portal || ExcludedPortals.Contains(PortalIndex))
				{
					continue;
				}

				const FCrossing Next{ PortalIndex, Mesh.GetOtherPoly(PortalIndex, Node.Crossing.ToPoly) };
				const FVector2D Midpoint = Mesh.Portals[PortalIndex].GetMidpoint();
				const double NextCost = Node.CostSoFar + FVector2D::Distance(From, Midpoint);
				const FReached* const Known = Reached.Find(Next);
				if (Known != nullptr && Known->CostSoFar <= NextCost)
				{
					continue;
				}

				Reached.Add(Next, FReached{ NextCost, Node.Crossing });
				Open.Add(FOpenEntry{ NextCost + FVector2D::Distance(Midpoint, Goal), NextCost, Next });
				Algo::HeapPush(Open, Closer);
			}
		}

		if (GoalCrossing.ToPoly == INDEX_NONE)
		{
			return false;
		}

		OutCorridor.Polys.Add(GoalCrossing.ToPoly);
		for (FCrossing Current = GoalCrossing; Current.Portal != INDEX_NONE; Current = Reached[Current].Parent)
		{
			OutCorridor.Portals.Add(Current.Portal);
			OutCorridor.Polys.Add(Reached[Current].Parent.ToPoly);
		}

		Algo::Reverse(OutCorridor.Polys);
		Algo::Reverse(OutCorridor.Portals);
		return true;
	}

	void StringPullCorridor(const FTestNavMesh& Mesh
		, const FTestCorridor& Corridor
		, const FVector2D& Start
		, const FVector2D& Goal
		, TArray<FVector2D>& OutRoute)
	{
		struct FSidePoints
		{
			FVector2D Left;
			FVector2D Right;
		};

		TArray<FSidePoints> Portals;
		Portals.Reserve(Corridor.Portals.Num() + 1);
		for (int32 Index = 0; Index < Corridor.Portals.Num(); ++Index)
		{
			const FTestNavMesh::FOrientedPortal Oriented = Mesh.GetOrientedPortal(Corridor.Portals[Index], Corridor.Polys[Index]);
			Portals.Add(FSidePoints{ Oriented.CounterClockwiseEnd, Oriented.ClockwiseEnd });
		}

		Portals.Add(FSidePoints{ Goal, Goal });

		// The funnel's left point is the end counterclockwise of travel. A positive triangle area means the third point is counterclockwise
		// of the second seen from the apex, so the funnel is the wedge from the right point counterclockwise to the left point.
		OutRoute.Reset();
		OutRoute.Add(Start);
		FVector2D Apex = Start;
		FVector2D Left = Portals[0].Left;
		FVector2D Right = Portals[0].Right;
		int32 LeftIndex = 0;
		int32 RightIndex = 0;
		for (int32 Index = 1; Index < Portals.Num(); ++Index)
		{
			const FVector2D& NextLeft = Portals[Index].Left;
			const FVector2D& NextRight = Portals[Index].Right;
			// A new right point narrows the funnel when it is counterclockwise of the current right point.
			if (TriangleDoubleArea(Apex, Right, NextRight) >= 0.)
			{
				if (IsSamePoint(Apex, Right) || TriangleDoubleArea(Apex, Left, NextRight) < 0.)
				{
					Right = NextRight;
					RightIndex = Index;
				}
				else
				{
					// Restarts from the left point: the right side crossed over it, so it is a corner of the route.
					// The route already ends at the apex, so a left point on the apex is not added again.
					if (!IsSamePoint(OutRoute.Last(), Left))
					{
						OutRoute.Add(Left);
					}

					Apex = Left;
					Left = Apex;
					Right = Apex;
					RightIndex = LeftIndex;
					Index = LeftIndex;
					continue;
				}
			}

			// A new left point narrows the funnel when it is clockwise of the current left point.
			if (TriangleDoubleArea(Apex, Left, NextLeft) <= 0.)
			{
				if (IsSamePoint(Apex, Left) || TriangleDoubleArea(Apex, Right, NextLeft) > 0.)
				{
					Left = NextLeft;
					LeftIndex = Index;
				}
				else
				{
					if (!IsSamePoint(OutRoute.Last(), Right))
					{
						OutRoute.Add(Right);
					}

					Apex = Right;
					Left = Apex;
					Right = Apex;
					LeftIndex = RightIndex;
					Index = RightIndex;
					continue;
				}
			}
		}

		if (!IsSamePoint(OutRoute.Last(), Goal))
		{
			OutRoute.Add(Goal);
		}
	}

	void MakeFreeSpaceFromPolys(const FTestNavMesh& Mesh, const TConstArrayView<int32> PolyIndices, FPolygonFreeSpace& InOutFreeSpace)
	{
		InOutFreeSpace.Reset();
		TArray<FVector> Vertices;
		for (const int32 PolyIndex : PolyIndices)
		{
			Mesh.GetPolyVertices3D(PolyIndex, Vertices);
			InOutFreeSpace.AddPoly(Vertices);
		}
	}

	void MakeFreeSpace(const FTestNavMesh& Mesh, FPolygonFreeSpace& InOutFreeSpace)
	{
		TArray<int32> All;
		for (int32 PolyIndex = 0; PolyIndex < Mesh.Polys.Num(); ++PolyIndex)
		{
			All.Add(PolyIndex);
		}

		MakeFreeSpaceFromPolys(Mesh, All, InOutFreeSpace);
	}

	bool MakeFreeSpaceAlongRoute(const FTestNavMesh& Mesh
		, const TConstArrayView<int32> Corridor
		, const TConstArrayView<FVector2D> Route
		, const double RangeInCells
		, FPolygonFreeSpace& InOutFreeSpace)
	{
		TArray<NavNodeRef> Seeds;
		for (const int32 PolyIndex : Corridor)
		{
			Seeds.Add(static_cast<NavNodeRef>(PolyIndex));
		}

		const auto GetPolyVertices = [&Mesh](const NavNodeRef NodeRef, TArray<FVector>& OutVertices)
		{
			return GetMeshPolyVertices(Mesh, NodeRef, OutVertices);
		};

		const auto GetNeighborPortals = [&Mesh](const NavNodeRef NodeRef, TArray<FNavigationPortalEdge>& OutPortals)
		{
			return AppendMeshPolyPortals(Mesh, NodeRef, OutPortals);
		};

		return InOutFreeSpace.BuildAlongRoute(Seeds, Route, RangeInCells, GetPolyVertices, GetNeighborPortals);
	}

	bool GetMeshPolyVertices(const FTestNavMesh& Mesh, const NavNodeRef NodeRef, TArray<FVector>& OutVertices)
	{
		Mesh.GetPolyVertices3D(static_cast<int32>(NodeRef), OutVertices);
		return true;
	}

	bool AppendMeshPolyPortals(const FTestNavMesh& Mesh, const NavNodeRef NodeRef, TArray<FNavigationPortalEdge>& OutPortals)
	{
		const int32 PolyIndex = static_cast<int32>(NodeRef);
		for (const int32 PortalIndex : Mesh.Polys[PolyIndex].Portals)
		{
			OutPortals.Add(Mesh.MakePortalEdge(PortalIndex, PolyIndex));
		}

		return true;
	}

	bool StartFreeSpaceAlongRoute(const FTestNavMesh& Mesh
		, const TConstArrayView<int32> Corridor
		, const TConstArrayView<FVector2D> Route
		, const double RangeInCells
		, FOnDemandPolygonFreeSpace& InOutFreeSpace)
	{
		TArray<NavNodeRef> Seeds;
		for (const int32 PolyIndex : Corridor)
		{
			Seeds.Add(static_cast<NavNodeRef>(PolyIndex));
		}

		const FTestNavMesh* const MeshPtr = &Mesh;
		return InOutFreeSpace.StartAlongRoute(Seeds, Route, RangeInCells
			, [MeshPtr](const NavNodeRef NodeRef, TArray<FVector>& OutVertices)
			{
				return GetMeshPolyVertices(*MeshPtr, NodeRef, OutVertices);
			}
			, [MeshPtr](const NavNodeRef NodeRef, TArray<FNavigationPortalEdge>& OutPortals)
			{
				return AppendMeshPolyPortals(*MeshPtr, NodeRef, OutPortals);
			});
	}

	bool IsPathInsideMesh(const FTestNavMesh& Mesh, const FArcPath& Path, const double InSampleStepInCells, const double Tolerance)
	{
		const double Length = Path.GetLength();
		// Spelled out instead of FMath::Max so static analysis sees that the divisor below is at least 1.
		const int32 NumSteps = FMath::CeilToInt32(Length / InSampleStepInCells);
		const int32 NumSamples = NumSteps > 0 ? NumSteps : 1;
		for (int32 Sample = 0; Sample <= NumSamples; ++Sample)
		{
			const FVector2D Location = Path.GetDirectedLocationAtDistance(Length * Sample / NumSamples).Location;
			if (Mesh.FindPolyContaining(Location, Tolerance) == INDEX_NONE)
			{
				return false;
			}
		}

		return true;
	}
}
