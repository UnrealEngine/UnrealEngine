// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavDrivablePathBandFreeSpace.h"
#include "Algo/BinarySearch.h"
#include "Algo/Sort.h"
#include "Containers/Array.h"
#include "Containers/BitArray.h"
#include "Math/Box2D.h"
#include "Math/IntRect.h"
#include "Math/UnrealMathUtility.h"
#include "Math/VectorRegister.h"
#include "NavDrivablePathArcPath.h"
#include "NavDrivablePathFreeSpace.h"
#include "NavDrivablePathPlanarGeometry.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Templates/UnrealTemplate.h"

namespace UE::NavDrivablePath
{
	namespace
	{
		/**
		 * A leg is also cast this far either side of a wall endpoint's projection, so a change of nearest wall there becomes a
		 * near-radial wall; a fan casts at the angle that subtends it at the range.
		 */
		constexpr double CastOffset = 1e-3;

		/** Angle between the casts of a fan where no wall endpoint asks for one, so the chord across a clipped fan stays near the circle. */
		constexpr double FanStep = UE_DOUBLE_PI / 18.;

		/** Consecutive polygon points closer than this are one point. */
		constexpr double DuplicatePointEpsilon = 1e-6;

		/**
		 * Two directions whose cross product, the sine of their angle, is below this are collinear: a polygon point turning by less is dropped,
		 * and walls meeting at less are merged or joined without a miter.
		 */
		constexpr double CollinearSine = 1e-9;

		/**
		 * A stretch of a piece's edge bounds the band when the point this far outside it lies in no other piece, so two pieces whose edges run
		 * closer than this without crossing may both keep or both lose the stretch.
		 */
		constexpr double OutsideProbeOffset = 1e-3;

		/** Buckets the wall index may hold; a loop larger than that at the polygons' bucket size gets coarser buckets. */
		constexpr int32 MaxBuckets = 1 << 18;

		/** Floats in a VectorRegister4Float: the kernels step over a block's lanes this many at a time. */
		constexpr int32 FloatsPerRegister = 4;

		FVector2D Rotate(const FVector2D& Direction, const double Angle)
		{
			const double Cosine = FMath::Cos(Angle);
			const double Sine = FMath::Sin(Angle);
			return FVector2D(Direction.X * Cosine - Direction.Y * Sine, Direction.X * Sine + Direction.Y * Cosine);
		}

		/** Casts rays against the polygons' walls. */
		struct FWallCaster
		{
			/** A hit within InNearDistance of a cast's origin is the wall the origin sits on; it must exceed the polygons' tolerance. */
			FWallCaster(const FPolygonFreeSpace& InPolygons, const double InNearDistance)
				: Polygons(InPolygons)
				, Walls(InPolygons.GetWalls())
				, NearDistance(InNearDistance)
			{
				Bounds.Reserve(Walls.Num());
				for (const FWall& Wall : Walls)
				{
					Bounds.Add(Planar::GetSegmentBounds(Wall.Start, Wall.End));
				}
			}

			/** Selects the walls whose boxes meet Box for the casts that follow. */
			void SelectNear(const FBox2D& Box)
			{
				Selected.Reset();
				for (int32 Index = 0; Index < Walls.Num(); ++Index)
				{
					if (Bounds[Index].Intersect(Box))
					{
						Selected.Add(Index);
					}
				}
			}

			/**
			 * Returns the end of a cast from Origin along the unit Direction: the nearest selected wall within Range, else Range. A hit within
			 * NearDistance of the origin is the wall the origin sits on; the polygons, asked just past it, decide whether the ray enters or leaves.
			 */
			FVector2D Cast(const FVector2D& Origin, const FVector2D& Direction, const double Range) const
			{
				const FVector2D End = Origin + Direction * Range;
				const double NearParameter = NearDistance / Range;
				double Nearest = 1.;
				double NearestBeyondOrigin = 1.;
				for (const int32 Index : Selected)
				{
					double RayParameter = 0.;
					double WallParameter = 0.;
					if (Planar::DoSegmentsIntersect(Origin, End, Walls[Index].Start, Walls[Index].End, RayParameter, WallParameter))
					{
						Nearest = FMath::Min(Nearest, RayParameter);
						if (RayParameter > NearParameter)
						{
							NearestBeyondOrigin = FMath::Min(NearestBeyondOrigin, RayParameter);
						}
					}
				}

				if (Nearest <= NearParameter)
				{
					const FVector2D Probe = Origin + Direction * (Nearest * Range + NearDistance);
					Nearest = Polygons.ContainsWithoutTolerance(Probe) ? NearestBeyondOrigin : 0.;
				}

				return FMath::Lerp(Origin, End, Nearest);
			}

			const FPolygonFreeSpace& Polygons;
			TConstArrayView<FWall> Walls;
			double NearDistance = 0.;
			TArray<FBox2D> Bounds;
			TArray<int32> Selected;
		};

		/** Holds one straight leg of the route, Direction being unit length. */
		struct FLeg
		{
			FVector2D Start = FVector2D::ZeroVector;
			FVector2D Direction = FVector2D::ZeroVector;
			double Length = 0.;
		};

		/** Appends Point unless it repeats the last point. */
		void AppendDistinctPolygonPoint(const FVector2D& Point, TArray<FVector2D>& InOutPolygon)
		{
			if (InOutPolygon.IsEmpty() || FVector2D::DistSquared(InOutPolygon.Last(), Point) > DuplicatePointEpsilon * DuplicatePointEpsilon)
			{
				InOutPolygon.Add(Point);
			}
		}

		/** Drops repeated points and points where the polygon goes straight on, around the polygon, until none is left. */
		void SimplifyPolygon(TArray<FVector2D>& InOutPolygon)
		{
			TArray<FVector2D> Kept;
			for (bool bChanged = true; bChanged && InOutPolygon.Num() >= Planar::MinPolygonVertexCount;)
			{
				bChanged = false;
				Kept.Reset(InOutPolygon.Num());
				const int32 Num = InOutPolygon.Num();
				for (int32 Index = 0; Index < Num; ++Index)
				{
					const FVector2D Incoming = InOutPolygon[Index] - InOutPolygon[(Index + Num - 1) % Num];
					const FVector2D Outgoing = InOutPolygon[(Index + 1) % Num] - InOutPolygon[Index];
					const double IncomingLength = Incoming.Size();
					const double OutgoingLength = Outgoing.Size();
					const bool bRepeated = OutgoingLength <= DuplicatePointEpsilon;
					const bool bStraight = !bRepeated && IncomingLength > DuplicatePointEpsilon && FVector2D::DotProduct(Incoming, Outgoing) > 0.
						&& FMath::Abs(FVector2D::CrossProduct(Incoming, Outgoing)) <= CollinearSine * IncomingLength * OutgoingLength;
					if (bRepeated || bStraight)
					{
						bChanged = true;
					}
					else
					{
						Kept.Add(InOutPolygon[Index]);
					}
				}

				Swap(Kept, InOutPolygon);
			}
		}

		/**
		 * Appends to InOutParameters the parameters along A-B where an edge of Polygon crosses it or a vertex of Polygon lies on it; the
		 * vertex test finds the ends of edges that run along A-B, which the crossing test leaves out as parallel.
		 */
		void AppendEdgeCrossings(const FVector2D& A
			, const FVector2D& B
			, const TConstArrayView<FVector2D> Polygon
			, Planar::FBoundaryCrossings& InOutParameters)
		{
			const FBox2D Bounds = Planar::GetSegmentBounds(A, B).ExpandBy(UE_DOUBLE_SMALL_NUMBER);
			const FVector2D Delta = B - A;
			const double LengthSquared = Delta.SizeSquared();
			for (int32 Index = 0; Index < Polygon.Num(); ++Index)
			{
				const FVector2D& C = Polygon[Index];
				const FVector2D& D = Polygon[(Index + 1) % Polygon.Num()];
				if (!Planar::GetSegmentBounds(C, D).Intersect(Bounds))
				{
					continue;
				}

				double ParameterAB = 0.;
				double ParameterCD = 0.;
				if (Planar::DoSegmentsIntersect(A, B, C, D, ParameterAB, ParameterCD))
				{
					InOutParameters.Add(ParameterAB);
				}

				// Tests this after a hit too, since an edge along A-B can clear the parallel threshold by rounding and report a noisy parameter.
				if (Planar::DistancePointToSegment(C, A, B) <= UE_DOUBLE_SMALL_NUMBER)
				{
					InOutParameters.Add(FMath::Clamp(FVector2D::DotProduct(C - A, Delta) / LengthSquared, 0., 1.));
				}
			}
		}

		/**
		 * Drops, from FirstIndex on, the later copy of a stretch two pieces traced along one polygon wall, then merges walls that meet end
		 * to start and run the same way. A wall grows in place and the walls merged into it are removed.
		 */
		void MergeCollinearWalls(const int32 FirstIndex, TArray<FWall>& InOutWalls)
		{
			// Wall indices by start, so the walls that start where one ends are a short scan after a binary search on X.
			TArray<int32> ByStart;
			ByStart.Reserve(InOutWalls.Num() - FirstIndex);
			for (int32 Index = FirstIndex; Index < InOutWalls.Num(); ++Index)
			{
				ByStart.Add(Index);
			}

			Algo::Sort(ByStart, [&InOutWalls](const int32 A, const int32 B)
			{
				const FVector2D& StartA = InOutWalls[A].Start;
				const FVector2D& StartB = InOutWalls[B].Start;
				return StartA.X != StartB.X ? StartA.X < StartB.X : StartA.Y < StartB.Y;
			});

			const auto StartX = [&InOutWalls](const int32 WallIndex) { return InOutWalls[WallIndex].Start.X; };
			TBitArray<> Merged(false, InOutWalls.Num());
			for (int32 Index = FirstIndex; Index < InOutWalls.Num(); ++Index)
			{
				const FWall& Wall = InOutWalls[Index];
				const int32 FirstCandidate = Algo::LowerBoundBy(ByStart, Wall.Start.X - DuplicatePointEpsilon, StartX);
				const double LastCandidateX = Wall.Start.X + DuplicatePointEpsilon;
				for (int32 Position = FirstCandidate; Position < ByStart.Num() && StartX(ByStart[Position]) <= LastCandidateX; ++Position)
				{
					const int32 OtherIndex = ByStart[Position];
					const FWall& Other = InOutWalls[OtherIndex];
					if (OtherIndex > Index && !Merged[Index]
						&& FVector2D::DistSquared(Wall.Start, Other.Start) <= FMath::Square(DuplicatePointEpsilon)
						&& FVector2D::DistSquared(Wall.End, Other.End) <= FMath::Square(DuplicatePointEpsilon))
					{
						Merged[OtherIndex] = true;
					}
				}
			}

			for (int32 Index = FirstIndex; Index < InOutWalls.Num(); ++Index)
			{
				if (Merged[Index])
				{
					continue;
				}

				FWall& Wall = InOutWalls[Index];
				for (bool bExtended = true; bExtended;)
				{
					bExtended = false;
					const int32 FirstCandidate = Algo::LowerBoundBy(ByStart, Wall.End.X - DuplicatePointEpsilon, StartX);
					const double LastCandidateX = Wall.End.X + DuplicatePointEpsilon;
					for (int32 Position = FirstCandidate; Position < ByStart.Num() && StartX(ByStart[Position]) <= LastCandidateX; ++Position)
					{
						const int32 NextIndex = ByStart[Position];
						const FWall& Next = InOutWalls[NextIndex];
						if (NextIndex == Index || Merged[NextIndex]
							|| FVector2D::DistSquared(Wall.End, Next.Start) > FMath::Square(DuplicatePointEpsilon))
						{
							continue;
						}

						const FVector2D Incoming = Wall.End - Wall.Start;
						const FVector2D Outgoing = Next.End - Next.Start;
						if (FVector2D::DotProduct(Incoming, Outgoing) > 0.
							&& FMath::Abs(FVector2D::CrossProduct(Incoming, Outgoing)) <= CollinearSine * Incoming.Size() * Outgoing.Size())
						{
							Wall.End = Next.End;
							Merged[NextIndex] = true;
							bExtended = true;
							break;
						}
					}
				}
			}

			int32 NumKept = FirstIndex;
			for (int32 Index = FirstIndex; Index < InOutWalls.Num(); ++Index)
			{
				if (!Merged[Index])
				{
					InOutWalls[NumKept++] = InOutWalls[Index];
				}
			}

			InOutWalls.SetNum(NumKept);
		}

		/** A join farther than this many tolerances from its corner, at a sharp corner, is bridged instead of mitered. */
		constexpr double MaxMiterInTolerances = 4.;

		/** A wall at most this long is dropped before the shift: its neighbors' ends then lie within DuplicatePointEpsilon and join each other. */
		constexpr double MinWallLengthToShift = DuplicatePointEpsilon;

		/**
		 * Shifts every wall left by Tolerance, out of the band, and joins walls that meet end to start where their shifted lines cross. An end
		 * no wall continues is extended by Tolerance; a corner whose crossing lies past MaxMiterInTolerances, or a hairpin, gets a bridging wall.
		 */
		void ShiftWallsOutward(const double Tolerance, TArray<FWall>& InOutWalls)
		{
			InOutWalls.RemoveAll([](const FWall& Wall)
			{
				return FVector2D::DistSquared(Wall.Start, Wall.End) <= FMath::Square(MinWallLengthToShift);
			});

			const int32 NumWalls = InOutWalls.Num();
			TArray<FVector2D> Directions;
			TArray<FWall> Shifted;
			Directions.Reserve(NumWalls);
			Shifted.Reserve(NumWalls);
			for (const FWall& Wall : InOutWalls)
			{
				// Every wall left is longer than MinWallLengthToShift, so its direction is never zero and each of its joins is mitered or bridged.
				const FVector2D Delta = Wall.End - Wall.Start;
				const FVector2D Direction = Delta / Delta.Size();
				const FVector2D Shift = Planar::LeftOf(Direction) * Tolerance;
				Directions.Add(Direction);
				Shifted.Add(FWall{ Wall.Start + Shift - Direction * Tolerance, Wall.End + Shift + Direction * Tolerance });
			}

			TArray<int32> ByStart;
			ByStart.Reserve(NumWalls);
			for (int32 Index = 0; Index < NumWalls; ++Index)
			{
				ByStart.Add(Index);
			}

			Algo::Sort(ByStart, [&InOutWalls](const int32 A, const int32 B)
			{
				const FVector2D& StartA = InOutWalls[A].Start;
				const FVector2D& StartB = InOutWalls[B].Start;
				return StartA.X != StartB.X ? StartA.X < StartB.X : StartA.Y < StartB.Y;
			});

			const auto StartX = [&InOutWalls](const int32 WallIndex) { return InOutWalls[WallIndex].Start.X; };
			TBitArray<> Joined(false, NumWalls);
			TArray<FWall> Bridges;
			for (int32 Index = 0; Index < NumWalls; ++Index)
			{
				const FWall& Wall = InOutWalls[Index];
				const int32 FirstCandidate = Algo::LowerBoundBy(ByStart, Wall.End.X - DuplicatePointEpsilon, StartX);
				const double LastCandidateX = Wall.End.X + DuplicatePointEpsilon;
				for (int32 Position = FirstCandidate; Position < ByStart.Num() && StartX(ByStart[Position]) <= LastCandidateX; ++Position)
				{
					const int32 NextIndex = ByStart[Position];
					if (NextIndex == Index || Joined[NextIndex]
						|| FVector2D::DistSquared(Wall.End, InOutWalls[NextIndex].Start) > FMath::Square(DuplicatePointEpsilon))
					{
						continue;
					}

					// Along is the distance from this wall's shifted start to where the shifted lines cross; parallel lines are a hairpin or a
					// continuation the merge missed.
					const FVector2D& Direction = Directions[Index];
					const FVector2D& NextDirection = Directions[NextIndex];
					const double Determinant = FVector2D::CrossProduct(Direction, NextDirection);
					const bool bParallel = FMath::Abs(Determinant) <= CollinearSine;
					const FVector2D ShiftedStart = Wall.Start + Planar::LeftOf(Direction) * Tolerance;
					const FVector2D NextShiftedStart = InOutWalls[NextIndex].Start + Planar::LeftOf(NextDirection) * Tolerance;
					const double Along = bParallel ? 0. : FVector2D::CrossProduct(NextShiftedStart - ShiftedStart, NextDirection) / Determinant;
					const FVector2D Corner = ShiftedStart + Direction * Along;
					const FVector2D ShiftedEnd = Wall.End + Planar::LeftOf(Direction) * Tolerance;
					if (!bParallel && FVector2D::DistSquared(Corner, ShiftedEnd) <= FMath::Square(MaxMiterInTolerances * Tolerance))
					{
						Shifted[Index].End = Corner;
						Shifted[NextIndex].Start = Corner;
					}
					else if (!bParallel || FVector2D::DotProduct(Direction, NextDirection) < 0.)
					{
						Bridges.Add(FWall{ Shifted[Index].End, Shifted[NextIndex].Start });
					}

					Joined[NextIndex] = true;
					break;
				}
			}

			// Drops a wall that the joins at both ends shortened past its start, since it bounds nothing.
			InOutWalls.Reset(NumWalls + Bridges.Num());
			for (int32 Index = 0; Index < NumWalls; ++Index)
			{
				if (FVector2D::DotProduct(Shifted[Index].End - Shifted[Index].Start, Directions[Index]) > DuplicatePointEpsilon)
				{
					InOutWalls.Add(Shifted[Index]);
				}
			}

			InOutWalls.Append(Bridges);
		}

		/**
		 * The free space one run of casts sweeps: the polygon of the casts' origin, their ends in cast order and, for a leg's side, the leg's
		 * far end. The cast ends advance along the leg or turn about the fan's vertex, so the polygon does not cross itself.
		 */
		struct FCastPiece
		{
			TArray<FVector2D> Polygon;
			FBox2D Bounds = FBox2D(ForceInit);

			/** Drops repeated and collinear vertices and sets Bounds, once every cast is in. */
			void Simplify()
			{
				SimplifyPolygon(Polygon);
				Bounds = FBox2D(ForceInit);
				for (const FVector2D& Vertex : Polygon)
				{
					Bounds += Vertex;
				}
			}

			/** True when Point lies inside, by the parity of the edges a ray from it crosses; a point on an edge is judged either way. */
			bool Contains(const FVector2D& Point) const
			{
				bool bInside = false;
				int32 Previous = Polygon.Num() - 1;
				for (int32 Index = 0; Index < Polygon.Num(); Previous = Index++)
				{
					const FVector2D& A = Polygon[Previous];
					const FVector2D& B = Polygon[Index];
					if ((B.Y > Point.Y) != (A.Y > Point.Y) && Point.X < A.X + (Point.Y - A.Y) * (B.X - A.X) / (B.Y - A.Y))
					{
						bInside = !bInside;
					}
				}

				return bInside;
			}
		};

		/**
		 * Casts the band's pieces from the route, one FCastPiece per run of casts, and bounds their union: a piece's edge bounds the band
		 * only where no other piece covers the space just outside it.
		 */
		struct FBandPieces
		{
			FBandPieces(const FPolygonFreeSpace& Polygons, const double NearDistance, const double InRange)
				: Caster(Polygons, NearDistance)
				, Range(InRange)
			{
			}

			/**
			 * Casts along one side of a leg, SideNormal being that side's unit normal: at both ends and around the projection of every selected
			 * wall endpoint and range-line crossing within Range, so that between two casts the nearest hit is one wall or the range.
			 */
			void CastAlongLeg(const FLeg& Leg, const FVector2D& SideNormal)
			{
				FCastPiece& Piece = Pieces.AddDefaulted_GetRef();
				TArray<FVector2D>& Polygon = Piece.Polygon;
				Polygon.Add(Leg.Start);
				const FVector2D End = Leg.Start + Leg.Direction * Leg.Length;
				FBox2D Slab = Planar::GetSegmentBounds(Leg.Start, End);
				Slab += Leg.Start + SideNormal * Range;
				Slab += End + SideNormal * Range;
				Caster.SelectNear(Slab.ExpandBy(CastOffset));
				TArray<double, TInlineAllocator<64>> CastDistances;
				for (const int32 WallIndex : Caster.Selected)
				{
					const FWall& Wall = Caster.Walls[WallIndex];
					const FVector2D Endpoints[2] = { Wall.Start, Wall.End };
					double EndAlong[2] = { 0., 0. };
					double EndAcross[2] = { 0., 0. };
					for (int32 EndIndex = 0; EndIndex < 2; ++EndIndex)
					{
						const FVector2D Offset = Endpoints[EndIndex] - Leg.Start;
						EndAlong[EndIndex] = FVector2D::DotProduct(Offset, Leg.Direction);
						EndAcross[EndIndex] = FVector2D::DotProduct(Offset, SideNormal);
						const bool bAlongTheLeg = EndAlong[EndIndex] > CastOffset && EndAlong[EndIndex] < Leg.Length - CastOffset;
						const bool bWithinRange = EndAcross[EndIndex] >= -CastOffset && EndAcross[EndIndex] <= Range + CastOffset;
						if (bAlongTheLeg && bWithinRange)
						{
							CastDistances.Add(EndAlong[EndIndex]);
						}
					}

					// Where a wall crosses the range line the nearest hit steps between the wall and the range, so the crossing is sampled too.
					if ((EndAcross[0] > Range) != (EndAcross[1] > Range))
					{
						const double Along = FMath::Lerp(EndAlong[0], EndAlong[1], (Range - EndAcross[0]) / (EndAcross[1] - EndAcross[0]));
						if (Along > CastOffset && Along < Leg.Length - CastOffset)
						{
							CastDistances.Add(Along);
						}
					}
				}

				Algo::Sort(CastDistances);
				AppendDistinctPolygonPoint(Caster.Cast(Leg.Start, SideNormal, Range), Polygon);
				const double Offsets[3] = { -CastOffset, 0., CastOffset };
				// The start cast has no side casts, so the first distance is never within them.
				double Previous = -2. * CastOffset;
				for (const double CastDistance : CastDistances)
				{
					// A distance within the three casts around the previous one would send its own casts backward along the leg.
					if (CastDistance - Previous <= 2. * CastOffset)
					{
						continue;
					}

					Previous = CastDistance;
					for (const double Offset : Offsets)
					{
						AppendDistinctPolygonPoint(Caster.Cast(Leg.Start + Leg.Direction * (CastDistance + Offset), SideNormal, Range), Polygon);
					}
				}

				AppendDistinctPolygonPoint(Caster.Cast(End, SideNormal, Range), Polygon);
				AppendDistinctPolygonPoint(End, Polygon);
				Piece.Simplify();
			}

			/**
			 * Casts from Vertex over the directions from the unit From rotating by SignedSweep: at both ends, and just before, at and
			 * just after every FanStep and the direction of every selected wall endpoint within Range.
			 */
			void CastFan(const FVector2D& Vertex, const FVector2D& From, const double SignedSweep)
			{
				FCastPiece& Piece = Pieces.AddDefaulted_GetRef();
				TArray<FVector2D>& Polygon = Piece.Polygon;
				Polygon.Add(Vertex);
				Caster.SelectNear(FBox2D(Vertex, Vertex).ExpandBy(Range + CastOffset));
				const double Sweep = FMath::Abs(SignedSweep);
				const double Sign = SignedSweep >= 0. ? 1. : -1.;
				const double FromAngle = FMath::Atan2(From.Y, From.X);
				const double AngleOffset = CastOffset / Range;
				TArray<double, TInlineAllocator<64>> CastAngles;
				for (double Angle = FanStep; Angle < Sweep - AngleOffset; Angle += FanStep)
				{
					CastAngles.Add(Angle);
				}

				for (const int32 WallIndex : Caster.Selected)
				{
					const FWall& Wall = Caster.Walls[WallIndex];
					const FVector2D Endpoints[2] = { Wall.Start, Wall.End };
					for (const FVector2D& Endpoint : Endpoints)
					{
						const FVector2D Offset = Endpoint - Vertex;
						if (Offset.SizeSquared() > FMath::Square(Range + CastOffset))
						{
							continue;
						}

						const double Relative = Planar::WrapToTwoPi(Sign * (FMath::Atan2(Offset.Y, Offset.X) - FromAngle));
						if (Relative > AngleOffset && Relative < Sweep - AngleOffset)
						{
							CastAngles.Add(Relative);
						}
					}
				}

				Algo::Sort(CastAngles);
				AppendDistinctPolygonPoint(Caster.Cast(Vertex, From, Range), Polygon);
				const double Offsets[3] = { -AngleOffset, 0., AngleOffset };
				// The start cast has no side casts, so the first angle is never within them.
				double Previous = -2. * AngleOffset;
				for (const double CastAngle : CastAngles)
				{
					// An angle within the three casts around the previous one would send its own casts backward around the fan.
					if (CastAngle - Previous <= 2. * AngleOffset)
					{
						continue;
					}

					Previous = CastAngle;
					for (const double Offset : Offsets)
					{
						AppendDistinctPolygonPoint(Caster.Cast(Vertex, Rotate(From, Sign * (CastAngle + Offset)), Range), Polygon);
					}
				}

				AppendDistinctPolygonPoint(Caster.Cast(Vertex, Rotate(From, SignedSweep), Range), Polygon);
				Piece.Simplify();
			}

			/**
			 * Appends the walls bounding the union of the pieces, each with the band on its right: every stretch of a piece's edge between its
			 * crossings with the other pieces' edges, unless the point OutsideProbeOffset outside it lies in another piece. A stretch another
			 * piece covers stays when the point a tolerance farther out lies outside the polygons: that piece slipped past a wall cut short
			 * at a tile border.
			 */
			void BuildBoundary(TArray<FWall>& OutWalls) const
			{
				const int32 FirstWall = OutWalls.Num();
				TArray<int32, TInlineAllocator<16>> Overlapping;
				Planar::FBoundaryCrossings Splits;
				for (int32 PieceIndex = 0; PieceIndex < Pieces.Num(); ++PieceIndex)
				{
					// A side cast against a wall the leg runs along collapses to the route: two points, no area, nothing to bound.
					const FCastPiece& Piece = Pieces[PieceIndex];
					if (Piece.Polygon.Num() < Planar::MinPolygonVertexCount)
					{
						continue;
					}

					const FBox2D NearBounds = Piece.Bounds.ExpandBy(OutsideProbeOffset);
					Overlapping.Reset();
					for (int32 OtherIndex = 0; OtherIndex < Pieces.Num(); ++OtherIndex)
					{
						if (OtherIndex != PieceIndex && Pieces[OtherIndex].Polygon.Num() >= Planar::MinPolygonVertexCount
							&& Pieces[OtherIndex].Bounds.Intersect(NearBounds))
						{
							Overlapping.Add(OtherIndex);
						}
					}

					// A polygon with a negative area winds the other way, so its edges are emitted reversed to keep the band on the right.
					const double Side = Planar::SignedDoubleArea(Piece.Polygon) >= 0. ? 1. : -1.;
					const int32 NumVertices = Piece.Polygon.Num();
					for (int32 Index = 0; Index < NumVertices; ++Index)
					{
						const FVector2D& A = Piece.Polygon[Index];
						const FVector2D& B = Piece.Polygon[(Index + 1) % NumVertices];
						const FVector2D Delta = B - A;
						const double Length = Delta.Size();
						checkSlow(Length > DuplicatePointEpsilon);
						const FVector2D Outward = Planar::LeftOf(Delta / Length) * Side;
						const FBox2D EdgeBounds = Planar::GetSegmentBounds(A, B).ExpandBy(OutsideProbeOffset);
						Splits.Reset();
						Splits.Add(0.);
						Splits.Add(1.);
						for (const int32 OtherIndex : Overlapping)
						{
							if (Pieces[OtherIndex].Bounds.Intersect(EdgeBounds))
							{
								AppendEdgeCrossings(A, B, Pieces[OtherIndex].Polygon, Splits);
							}
						}

						Algo::Sort(Splits);
						double Previous = 0.;
						for (int32 SplitIndex = 1; SplitIndex < Splits.Num(); ++SplitIndex)
						{
							const double Next = Splits[SplitIndex];
							if (Next - Previous <= Planar::DuplicateCrossingEpsilon)
							{
								continue;
							}

							const FVector2D Middle = FMath::Lerp(A, B, 0.5 * (Previous + Next));
							const FVector2D Outside = Middle + Outward * OutsideProbeOffset;
							// The polygons hold a point within their tolerance of a wall, so their probe steps that much farther out.
							const FVector2D PolygonProbe = Middle + Outward * (Caster.Polygons.GetTolerance() + OutsideProbeOffset);
							if (!IsInsideAnyPiece(Outside, Overlapping) || !Caster.Polygons.Contains(PolygonProbe))
							{
								const FVector2D StretchStart = FMath::Lerp(A, B, Previous);
								const FVector2D StretchEnd = FMath::Lerp(A, B, Next);
								OutWalls.Add(Side > 0. ? FWall{ StretchStart, StretchEnd } : FWall{ StretchEnd, StretchStart });
							}

							Previous = Next;
						}
					}
				}

				MergeCollinearWalls(FirstWall, OutWalls);
			}

			FWallCaster Caster;
			double Range = 0.;
			TArray<FCastPiece> Pieces;

			bool IsInsideAnyPiece(const FVector2D& Point, const TConstArrayView<int32> PieceIndices) const
			{
				for (const int32 PieceIndex : PieceIndices)
				{
					const FCastPiece& Piece = Pieces[PieceIndex];
					if (Piece.Bounds.IsInside(Point) && Piece.Contains(Point))
					{
						return true;
					}
				}

				return false;
			}
		};
	}

	FBandFreeSpace::FBandFreeSpace(const FPolygonFreeSpace& InPolygons)
		: Polygons(InPolygons)
		, Tolerance(InPolygons.GetTolerance())
	{
	}

	void FBandFreeSpace::Reset()
	{
		Walls.Reset();
		WallBounds.Reset();
		Stamps.Reset();
		FirstBucket = FIntPoint::ZeroValue;
		NumBucketColumns = 0;
		NumBucketRows = 0;
		Origin = FVector2D::ZeroVector;
		WallBlocks.Reset();
		BlockBucketOffsets.Reset();
		BlockWallIndices.Reset();
		StampValue = 0;
	}

	bool FBandFreeSpace::Build(const TConstArrayView<FVector2D> Route, const double RangeFromRoute)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(NavDrivablePath::BuildBand);
		Reset();
		if (Polygons.GetWalls().IsEmpty() || Route.Num() < MinRoutePointCount || RangeFromRoute <= 0.)
		{
			return false;
		}

		TArray<FLeg, TInlineAllocator<16>> Legs;
		for (int32 Index = 0; Index + 1 < Route.Num(); ++Index)
		{
			const FVector2D Delta = Route[Index + 1] - Route[Index];
			const double Length = Delta.Size();
			if (Length > UE_DOUBLE_SMALL_NUMBER)
			{
				Legs.Add(FLeg{ Route[Index], Delta / Length, Length });
			}
		}

		if (Legs.IsEmpty())
		{
			return false;
		}

		// A route point sits within the tolerance of the wall it was pulled around; a wall farther than that from a cast's origin is a real one.
		FBandPieces Pieces(Polygons, Tolerance + CastOffset, RangeFromRoute);
		const FLeg& First = Legs[0];
		Pieces.CastFan(First.Start, -Planar::LeftOf(First.Direction), UE_DOUBLE_PI);
		for (int32 Index = 0; Index < Legs.Num(); ++Index)
		{
			const FLeg& Leg = Legs[Index];
			const FVector2D LeftSide = Planar::LeftOf(Leg.Direction);
			Pieces.CastAlongLeg(Leg, LeftSide);
			Pieces.CastAlongLeg(Leg, -LeftSide);
			if (Index + 1 < Legs.Num())
			{
				// The two legs' normals on the outside of the turn differ by the turn, so a fan from one reaches the other; a right
				// turn, which increases the heading, has its outside on the left.
				const FVector2D& Next = Legs[Index + 1].Direction;
				const double Turn = FMath::Atan2(FVector2D::CrossProduct(Leg.Direction, Next), FVector2D::DotProduct(Leg.Direction, Next));
				if (Turn > 0.)
				{
					Pieces.CastFan(Legs[Index + 1].Start, LeftSide, Turn);
				}
				else if (Turn < 0.)
				{
					Pieces.CastFan(Legs[Index + 1].Start, -LeftSide, Turn);
				}
			}
		}

		const FLeg& Last = Legs.Last();
		Pieces.CastFan(Last.Start + Last.Direction * Last.Length, Planar::LeftOf(Last.Direction), UE_DOUBLE_PI);
		TArray<FWall> Boundary;
		Pieces.BuildBoundary(Boundary);
		if (Boundary.Num() < Planar::MinPolygonVertexCount)
		{
			Reset();
			return false;
		}

		ShiftWallsOutward(Tolerance, Boundary);
		for (const FWall& Wall : Boundary)
		{
			AddWall(Wall.Start, Wall.End);
		}

		// The shift and AddWall drop walls shorter than rounding, so the boundary is counted again.
		if (Walls.Num() < Planar::MinPolygonVertexCount)
		{
			Reset();
			return false;
		}

		BuildBucketIndex();
		return true;
	}

	void FBandFreeSpace::AddWall(const FVector2D& Start, const FVector2D& End)
	{
		if (FVector2D::DistSquared(Start, End) <= FMath::Square(DuplicatePointEpsilon))
		{
			return;
		}

		Walls.Add(FWall{ Start, End });
		WallBounds.Add(Planar::GetSegmentBounds(Start, End));
		Stamps.Add(0);
	}

	FIntPoint FBandFreeSpace::GetBucketCoordinate(const FVector2D& Point) const
	{
		return FIntPoint(FMath::FloorToInt32(Point.X * InverseBucketSize), FMath::FloorToInt32(Point.Y * InverseBucketSize));
	}

	template <typename VisitorType>
	void FBandFreeSpace::ForEachBucketOf(const FBox2D& Bounds, const VisitorType& Visit) const
	{
		const FIntPoint Min = GetBucketCoordinate(Bounds.Min) - FirstBucket;
		const FIntPoint Max = GetBucketCoordinate(Bounds.Max) - FirstBucket;
		for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
		{
			for (int32 X = Min.X; X <= Max.X; ++X)
			{
				Visit(Y * NumBucketColumns + X);
			}
		}
	}

	void FBandFreeSpace::BuildBucketIndex()
	{
		FBox2D LoopBounds(ForceInit);
		for (const FBox2D& Bounds : WallBounds)
		{
			LoopBounds += Bounds;
		}

		Origin = LoopBounds.GetCenter();
		InverseBucketSize = 1. / Polygons.GetBucketSize();
		for (;;)
		{
			FirstBucket = GetBucketCoordinate(LoopBounds.Min);
			const FIntPoint LastBucket = GetBucketCoordinate(LoopBounds.Max);
			NumBucketColumns = LastBucket.X - FirstBucket.X + 1;
			NumBucketRows = LastBucket.Y - FirstBucket.Y + 1;
			if (static_cast<int64>(NumBucketColumns) * NumBucketRows <= MaxBuckets)
			{
				break;
			}

			InverseBucketSize *= 0.5;
		}

		// Count the walls per bucket, turn the counts into block offsets, fill the lanes, then pad each bucket's last block with its last wall.
		const int32 NumBuckets = NumBucketColumns * NumBucketRows;
		TArray<int32> BucketWallCounts;
		BucketWallCounts.SetNumZeroed(NumBuckets);
		for (const FBox2D& Bounds : WallBounds)
		{
			ForEachBucketOf(Bounds, [&BucketWallCounts](const int32 Bucket) { ++BucketWallCounts[Bucket]; });
		}

		BlockBucketOffsets.SetNumUninitialized(NumBuckets + 1);
		BlockBucketOffsets[0] = 0;
		for (int32 Bucket = 0; Bucket < NumBuckets; ++Bucket)
		{
			BlockBucketOffsets[Bucket + 1] = BlockBucketOffsets[Bucket] + FMath::DivideAndRoundUp(BucketWallCounts[Bucket], WallsPerBlock);
		}

		const int32 NumBlocks = BlockBucketOffsets[NumBuckets];
		WallBlocks.SetNumUninitialized(NumBlocks);
		BlockWallIndices.SetNumUninitialized(NumBlocks * WallsPerBlock);
		TArray<int32> LaneCursors;
		LaneCursors.SetNumZeroed(NumBuckets);
		for (int32 WallIndex = 0; WallIndex < WallBounds.Num(); ++WallIndex)
		{
			ForEachBucketOf(WallBounds[WallIndex], [this, &LaneCursors, WallIndex](const int32 Bucket)
			{
				SetLane(Bucket, LaneCursors[Bucket]++, WallIndex);
			});
		}

		for (int32 Bucket = 0; Bucket < NumBuckets; ++Bucket)
		{
			const int32 NumLanes = (BlockBucketOffsets[Bucket + 1] - BlockBucketOffsets[Bucket]) * WallsPerBlock;
			for (int32 Lane = BucketWallCounts[Bucket]; Lane < NumLanes; ++Lane)
			{
				SetLane(Bucket, Lane, BlockWallIndices[BlockBucketOffsets[Bucket] * WallsPerBlock + BucketWallCounts[Bucket] - 1]);
			}
		}
	}

	void FBandFreeSpace::SetLane(const int32 Bucket, const int32 Lane, const int32 WallIndex)
	{
		const int32 Block = BlockBucketOffsets[Bucket] + Lane / WallsPerBlock;
		const int32 Slot = Lane % WallsPerBlock;
		const FWall& Wall = Walls[WallIndex];
		const FVector2f Start(Wall.Start - Origin);
		const FVector2f Delta(Wall.End - Wall.Start);
		FWallBlock& WallBlock = WallBlocks[Block];
		WallBlock.StartX[Slot] = Start.X;
		WallBlock.StartY[Slot] = Start.Y;
		WallBlock.DeltaX[Slot] = Delta.X;
		WallBlock.DeltaY[Slot] = Delta.Y;
		// From the float delta, so the kernels' tests against it agree with the lanes they read.
		WallBlock.LengthSquared[Slot] = Delta.X * Delta.X + Delta.Y * Delta.Y;
		BlockWallIndices[Block * WallsPerBlock + Slot] = WallIndex;
	}

	FIntRect FBandFreeSpace::GetBucketsOverlapping(const FBox2D& Box) const
	{
		// Buckets beyond the grid hold no wall, so the range is clamped to it; a box past the grid on either axis, or an unbuilt band
		// whose grid is empty, meets no bucket.
		const FIntPoint Min = GetBucketCoordinate(Box.Min) - FirstBucket;
		const FIntPoint Max = GetBucketCoordinate(Box.Max) - FirstBucket;
		return FIntRect(FMath::Max(Min.X, 0), FMath::Max(Min.Y, 0), FMath::Min(Max.X + 1, NumBucketColumns), FMath::Min(Max.Y + 1, NumBucketRows));
	}

	void FBandFreeSpace::GatherWallsOverlapping(const FBox2D& Box, FWallIndices& OutIndices) const
	{
		OutIndices.Reset();
		const FIntRect Buckets = GetBucketsOverlapping(Box);
		if (++StampValue == 0)
		{
			// Clears every stamp after a wrap, so none can equal the new value by chance.
			for (uint32& Stamp : Stamps)
			{
				Stamp = 0;
			}

			StampValue = 1;
		}

		for (int32 Y = Buckets.Min.Y; Y < Buckets.Max.Y; ++Y)
		{
			for (int32 X = Buckets.Min.X; X < Buckets.Max.X; ++X)
			{
				const int32 Bucket = Y * NumBucketColumns + X;
				const int32 FirstLane = BlockBucketOffsets[Bucket] * WallsPerBlock;
				const int32 EndLane = BlockBucketOffsets[Bucket + 1] * WallsPerBlock;
				for (int32 Lane = FirstLane; Lane < EndLane; ++Lane)
				{
					const int32 WallIndex = BlockWallIndices[Lane];
					if (Stamps[WallIndex] != StampValue && WallBounds[WallIndex].Intersect(Box))
					{
						Stamps[WallIndex] = StampValue;
						OutIndices.Add(WallIndex);
					}
				}
			}
		}
	}

	template <typename HitsBlockType>
	bool FBandFreeSpace::IsAnyWallBlockHit(const FIntRect& Buckets, const HitsBlockType& HitsBlock) const
	{
		for (int32 Y = Buckets.Min.Y; Y < Buckets.Max.Y; ++Y)
		{
			for (int32 X = Buckets.Min.X; X < Buckets.Max.X; ++X)
			{
				const int32 Bucket = Y * NumBucketColumns + X;
				for (int32 Block = BlockBucketOffsets[Bucket]; Block < BlockBucketOffsets[Bucket + 1]; ++Block)
				{
					if (HitsBlock(WallBlocks[Block]))
					{
						return true;
					}
				}
			}
		}

		return false;
	}

	/**
	 * Holds the arc as its circle cut by the closed half-plane of its chord, in float from the band's Origin: a circle point P is on the arc
	 * when Dot(ChordNormal, P - Center) <= ChordOffset, FHalfPlane's convention; a full turn stores a zero normal and offset.
	 */
	struct FArcHalfPlaneForm
	{
		FArcHalfPlaneForm(const FArc& Arc, const FVector2D& Origin)
			: Center(Arc.Center - Origin)
			, RadiusSquared(static_cast<float>(Arc.Radius * Arc.Radius))
			, Start(Arc.Start - Arc.Center)
			, End(Arc.End - Arc.Center)
		{
			// The chord's line comes from the longer of the ends' bisector and the chord; the bisector is ill conditioned near a half turn.
			// The arc lies beyond the bisector's midpoint under a half turn and short of it past one. It lies right of the chord run in the
			// sweep's direction, so left of it for a negative sweep.
			const FVector2D StartOffset = Arc.Start - Arc.Center;
			const FVector2D EndOffset = Arc.End - Arc.Center;
			const FVector2D Bisector = StartOffset + EndOffset;
			const FVector2D Chord = EndOffset - StartOffset;
			const double Sweep = FMath::Abs(Arc.SweepAngle);
			FVector2D Normal = FVector2D::ZeroVector;
			double Offset = 0.;
			if (Sweep >= UE_DOUBLE_TWO_PI)
			{
				// A full turn keeps the zero normal and offset, which hold every point of the circle.
			}
			else if (Bisector.SizeSquared() >= Chord.SizeSquared())
			{
				const double Side = Sweep <= UE_DOUBLE_PI ? -1. : 1.;
				Normal = Side * Bisector;
				Offset = Side * 0.5 * Bisector.SizeSquared();
			}
			else
			{
				const double Sign = Arc.SweepAngle >= 0. ? 1. : -1.;
				Normal = Sign * FVector2D(-Chord.Y, Chord.X);
				Offset = FVector2D::DotProduct(Normal, StartOffset);
			}

			ChordNormal = FVector2f(Normal);
			ChordOffset = static_cast<float>(Offset);
		}

		FVector2f Center;
		float RadiusSquared;
		FVector2f ChordNormal;
		float ChordOffset = 0.f;
		/** The arc's ends relative to Center, so every product in the test involves offsets of a few radii. */
		FVector2f Start;
		FVector2f End;
	};

	bool FBandFreeSpace::DoesArcCrossAnyWall(const FArcHalfPlaneForm& Arc, const FWallBlock& Block)
	{
		const VectorRegister4Float Zero = VectorZeroFloat();
		const VectorRegister4Float AllBits = VectorCompareEQ(Zero, Zero);
		const VectorRegister4Float CenterX = VectorSetFloat1(Arc.Center.X);
		const VectorRegister4Float CenterY = VectorSetFloat1(Arc.Center.Y);
		const VectorRegister4Float RadiusSquared = VectorSetFloat1(Arc.RadiusSquared);
		const VectorRegister4Float NormalX = VectorSetFloat1(Arc.ChordNormal.X);
		const VectorRegister4Float NormalY = VectorSetFloat1(Arc.ChordNormal.Y);
		const VectorRegister4Float Offset = VectorSetFloat1(Arc.ChordOffset);
		const VectorRegister4Float StartX = VectorSetFloat1(Arc.Start.X);
		const VectorRegister4Float StartY = VectorSetFloat1(Arc.Start.Y);
		const VectorRegister4Float EndX = VectorSetFloat1(Arc.End.X);
		const VectorRegister4Float EndY = VectorSetFloat1(Arc.End.Y);
		static_assert(WallsPerBlock % FloatsPerRegister == 0, "The kernels read a block's lanes a whole register at a time.");
		for (int32 FirstLane = 0; FirstLane < WallsPerBlock; FirstLane += FloatsPerRegister)
		{
			// A wall with both ends in the disc cannot cross the circle. One with one end in it crosses once, on the inside end's side of
			// the chord unless it crosses the chord between them. One with no end in it crosses twice when the center's foot lies on it
			// within the radius, and hits the arc when either crossing is in the half-plane.
			const VectorRegister4Float WallDeltaX = VectorLoadAligned(Block.DeltaX + FirstLane);
			const VectorRegister4Float WallDeltaY = VectorLoadAligned(Block.DeltaY + FirstLane);
			const VectorRegister4Float LengthSquared = VectorLoadAligned(Block.LengthSquared + FirstLane);
			const VectorRegister4Float WallStartX = VectorSubtract(VectorLoadAligned(Block.StartX + FirstLane), CenterX);
			const VectorRegister4Float WallStartY = VectorSubtract(VectorLoadAligned(Block.StartY + FirstLane), CenterY);
			const VectorRegister4Float WallEndX = VectorAdd(WallStartX, WallDeltaX);
			const VectorRegister4Float WallEndY = VectorAdd(WallStartY, WallDeltaY);
			const VectorRegister4Float AInDisc = VectorCompareLE(VectorMultiplyAdd(WallStartX, WallStartX, VectorMultiply(WallStartY, WallStartY))
				, RadiusSquared);
			const VectorRegister4Float BInDisc = VectorCompareLE(VectorMultiplyAdd(WallEndX, WallEndX, VectorMultiply(WallEndY, WallEndY))
				, RadiusSquared);
			const VectorRegister4Float HeightA = VectorSubtract(VectorMultiplyAdd(NormalX, WallStartX, VectorMultiply(NormalY, WallStartY)), Offset);
			const VectorRegister4Float HeightAlongWall = VectorMultiplyAdd(NormalX, WallDeltaX, VectorMultiply(NormalY, WallDeltaY));
			const VectorRegister4Float HeightB = VectorAdd(HeightA, HeightAlongWall);
			const VectorRegister4Float AInHalfPlane = VectorCompareLE(HeightA, Zero);
			const VectorRegister4Float BInHalfPlane = VectorCompareLE(HeightB, Zero);
			const VectorRegister4Float CrossStart = VectorSubtract(VectorMultiply(WallDeltaX, VectorSubtract(StartY, WallStartY))
				, VectorMultiply(WallDeltaY, VectorSubtract(StartX, WallStartX)));
			const VectorRegister4Float CrossEnd = VectorSubtract(VectorMultiply(WallDeltaX, VectorSubtract(EndY, WallStartY))
				, VectorMultiply(WallDeltaY, VectorSubtract(EndX, WallStartX)));
			const VectorRegister4Float ChordCrossed = VectorBitwiseXor(VectorCompareLE(CrossStart, Zero), VectorCompareLE(CrossEnd, Zero));
			const VectorRegister4Float HalfB = VectorMultiplyAdd(WallStartX, WallDeltaX, VectorMultiply(WallStartY, WallDeltaY));
			const VectorRegister4Float FootOnWall = VectorBitwiseAnd(VectorCompareLE(HalfB, Zero)
				, VectorCompareGE(HalfB, VectorNegate(LengthSquared)));
			const VectorRegister4Float CrossOrigin = VectorSubtract(VectorMultiply(WallDeltaX, WallStartY), VectorMultiply(WallDeltaY, WallStartX));
			const VectorRegister4Float LineReachesCircle = VectorCompareLE(VectorMultiply(CrossOrigin, CrossOrigin)
				, VectorMultiply(RadiusSquared, LengthSquared));
			const VectorRegister4Float FootInHalfPlane = VectorCompareLE(VectorSubtract(VectorMultiply(LengthSquared, HeightA)
				, VectorMultiply(HalfB, HeightAlongWall)), Zero);
			const VectorRegister4Float SameSide = VectorBitwiseXor(VectorBitwiseXor(AInHalfPlane, BInHalfPlane), AllBits);
			const VectorRegister4Float InsideEndInHalfPlane = VectorSelect(AInDisc, AInHalfPlane, BInHalfPlane);
			const VectorRegister4Float HitWithOneInside = VectorSelect(SameSide, AInHalfPlane, VectorBitwiseXor(InsideEndInHalfPlane, ChordCrossed));
			const VectorRegister4Float HitWithNoneInside = VectorBitwiseAnd(VectorBitwiseAnd(FootOnWall, LineReachesCircle)
				, VectorSelect(SameSide, AInHalfPlane, VectorBitwiseOr(ChordCrossed, FootInHalfPlane)));
			const VectorRegister4Float OneInside = VectorBitwiseXor(AInDisc, BInDisc);
			const VectorRegister4Float NoneInside = VectorBitwiseXor(VectorBitwiseOr(AInDisc, BInDisc), AllBits);
			const VectorRegister4Float Hit = VectorBitwiseOr(VectorBitwiseAnd(OneInside, HitWithOneInside)
				, VectorBitwiseAnd(NoneInside, HitWithNoneInside));
			if (VectorMaskBits(Hit) != 0)
			{
				return true;
			}
		}

		return false;
	}

	bool FBandFreeSpace::DoesStraightCrossAnyWall(const FVector2f& Start, const FVector2f& Delta, const FWallBlock& Block)
	{
		const VectorRegister4Float Zero = VectorZeroFloat();
		const VectorRegister4Float AllBits = VectorCompareEQ(Zero, Zero);
		const VectorRegister4Float StartX = VectorSetFloat1(Start.X);
		const VectorRegister4Float StartY = VectorSetFloat1(Start.Y);
		const VectorRegister4Float DeltaX = VectorSetFloat1(Delta.X);
		const VectorRegister4Float DeltaY = VectorSetFloat1(Delta.Y);
		const auto Straddles = [&Zero](const VectorRegister4Float& First, const VectorRegister4Float& Second)
		{
			// Opposite signs, or a zero: an end on the other segment's line counts as touching.
			return VectorBitwiseOr(VectorBitwiseXor(VectorCompareLE(First, Zero), VectorCompareLE(Second, Zero))
				, VectorBitwiseOr(VectorCompareEQ(First, Zero), VectorCompareEQ(Second, Zero)));
		};

		for (int32 FirstLane = 0; FirstLane < WallsPerBlock; FirstLane += FloatsPerRegister)
		{
			// WallStart is the wall's A measured from the straight's start. The straight's ends straddle the wall's line, and the wall's ends
			// straddle the straight's line, by the signs of four cross products. Two ends on one line make the lines one, which crosses nothing,
			// as the double test rejects a parallel pair.
			const VectorRegister4Float WallDeltaX = VectorLoadAligned(Block.DeltaX + FirstLane);
			const VectorRegister4Float WallDeltaY = VectorLoadAligned(Block.DeltaY + FirstLane);
			const VectorRegister4Float WallStartX = VectorSubtract(VectorLoadAligned(Block.StartX + FirstLane), StartX);
			const VectorRegister4Float WallStartY = VectorSubtract(VectorLoadAligned(Block.StartY + FirstLane), StartY);
			const VectorRegister4Float CrossWallToStart = VectorSubtract(VectorMultiply(WallDeltaY, WallStartX)
				, VectorMultiply(WallDeltaX, WallStartY));
			const VectorRegister4Float CrossWallToEnd = VectorSubtract(VectorMultiply(WallDeltaX, VectorSubtract(DeltaY, WallStartY))
				, VectorMultiply(WallDeltaY, VectorSubtract(DeltaX, WallStartX)));
			const VectorRegister4Float CrossStraightToA = VectorSubtract(VectorMultiply(DeltaX, WallStartY), VectorMultiply(DeltaY, WallStartX));
			const VectorRegister4Float CrossStraightToB = VectorSubtract(VectorMultiply(DeltaX, VectorAdd(WallStartY, WallDeltaY))
				, VectorMultiply(DeltaY, VectorAdd(WallStartX, WallDeltaX)));
			const VectorRegister4Float Collinear = VectorBitwiseOr(
				VectorBitwiseAnd(VectorCompareEQ(CrossWallToStart, Zero), VectorCompareEQ(CrossWallToEnd, Zero))
				, VectorBitwiseAnd(VectorCompareEQ(CrossStraightToA, Zero), VectorCompareEQ(CrossStraightToB, Zero)));
			const VectorRegister4Float Hit = VectorBitwiseAnd(
				VectorBitwiseAnd(Straddles(CrossWallToStart, CrossWallToEnd), Straddles(CrossStraightToA, CrossStraightToB))
				, VectorBitwiseXor(Collinear, AllBits));
			if (VectorMaskBits(Hit) != 0)
			{
				return true;
			}
		}

		return false;
	}

	bool FBandFreeSpace::IsArcPathInside(const FArcPath& Path) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(NavDrivablePath::IsArcPathInsideBand);
		FDirectedLocation2D State = Path.Start;
		for (const FArcPath::FPrimitive& Primitive : Path.Primitives)
		{
			const FArcPath::FPrimitiveGeometry Geometry(State, Primitive);
			const FIntRect Buckets = GetBucketsOverlapping(Geometry.Bounds);
			if (Geometry.bIsStraight)
			{
				const FVector2f Start(Geometry.Start - Origin);
				const FVector2f Delta(Geometry.End.Location - Geometry.Start);
				if (IsAnyWallBlockHit(Buckets, [&Start, &Delta](const FWallBlock& Block) { return DoesStraightCrossAnyWall(Start, Delta, Block); }))
				{
					return false;
				}
			}
			else
			{
				const FArcHalfPlaneForm Arc(Geometry.Arc, Origin);
				if (IsAnyWallBlockHit(Buckets, [&Arc](const FWallBlock& Block) { return DoesArcCrossAnyWall(Arc, Block); }))
				{
					return false;
				}
			}

			State = Geometry.End;
		}

		return true;
	}

	FProbeResult FBandFreeSpace::Probe(const FVector2D& Point, const FVector2D& Direction, const double MaxDistance) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(NavDrivablePath::BandProbe);
		FProbeResult Result;
		if (MaxDistance <= 0.)
		{
			return Result;
		}

		const FVector2D End = Point + Direction * MaxDistance;
		FWallIndices Candidates;
		GatherWallsOverlapping(Planar::GetSegmentBounds(Point, End), Candidates);
		double BestParameter = 1.;
		int32 BestWall = INDEX_NONE;
		bool bThroughVertex = false;
		for (const int32 WallIndex : Candidates)
		{
			double RayParameter = 0.;
			double WallParameter = 0.;
			if (!Planar::DoSegmentsIntersect(Point, End, Walls[WallIndex].Start, Walls[WallIndex].End, RayParameter, WallParameter))
			{
				continue;
			}

			if (BestWall == INDEX_NONE || RayParameter < BestParameter - Planar::DuplicateCrossingEpsilon)
			{
				BestParameter = RayParameter;
				BestWall = WallIndex;
				bThroughVertex = false;
			}
			else if (FMath::Abs(RayParameter - BestParameter) <= Planar::DuplicateCrossingEpsilon)
			{
				bThroughVertex = true;
			}
		}

		if (BestWall == INDEX_NONE)
		{
			Result.Distance = MaxDistance;
			return Result;
		}

		Result.Distance = BestParameter * MaxDistance;
		if (!bThroughVertex)
		{
			Result.WallNormal = Planar::GetEdgeNormalAgainst(Walls[BestWall].Start, Walls[BestWall].End, Direction);
		}

		return Result;
	}

	double FBandFreeSpace::GetSlopeCorrectedRadius(const FArcPath& Path, const double MinTurnRadius) const
	{
		return Polygons.GetSlopeCorrectedRadius(Path, MinTurnRadius);
	}
}
