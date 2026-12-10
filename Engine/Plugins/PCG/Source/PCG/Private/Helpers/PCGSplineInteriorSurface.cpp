// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Helpers/PCGSplineInteriorSurface.h"

#include "PCGModule.h"

#include "Async/ParallelFor.h"
#include "Math/VectorRegister.h"
#include "Misc/EnumClassFlags.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGSplineInteriorSurface)

namespace PCGSplineInteriorSurface
{
	/** Squared distance to a border point under which a location takes the height of that point. Matches the inverse distance weighting behavior. */
	constexpr double VertexToleranceSquared = UE_DOUBLE_SMALL_NUMBER;

	/** A location is on a border edge when the tangent of half the angle it spans from the location exceeds the inverse of this value. Keeps the weights finite. */
	constexpr double EdgeTolerance = 1.0e-12;

	/** The mean value weights only cancel out to this fraction of their magnitude when the polygon is degenerate, or too far away to be resolved by double precision. */
	constexpr double WeightSumTolerance = 1.0e-9;

	/** Number of border vertices which the mean value weights are computed for at a time, four vertices per instruction. */
	constexpr int32 MeanValueChunkSize = 128;
	static_assert(MeanValueChunkSize % 4 == 0, "The mean value weights are computed four vertices at a time, so a chunk must be a whole number of fours.");

	/** Mean value coordinates are evaluated at many grid nodes when building the minimal surface, in parallel batches of at least this many nodes. */
	constexpr int32 GridMinNodesPerBatch = 32;

	/** Number of cells kept around the bounds of the border, so that the grid covers the cells in which the minimal surface fades out outside of the border. */
	constexpr int32 GridPadding = 10;

	/** Fraction of the entries dropped by the incomplete factorization of the linear system which is moved onto its diagonal. Slightly under one keeps the pivots safely positive. */
	constexpr double SolverDroppedFillFraction = 0.97;

	/** A node closer to the border than this fraction of a cell is treated as being at that distance, to keep the linear systems well conditioned. */
	constexpr double SolverMinBorderFraction = 1.0e-6;

	/**
	 * Levels count nodes away from the cells crossed by the border, towards the inside. Rings count nodes away from the inside nodes, towards the outside.
	 *
	 * Away from the border, the surface is interpolated from the grid alone. Up to the start level, it is mean value coordinates plus a correction which
	 * vanishes on the border, so that the surface follows the border exactly. Both agree at the nodes, and are blended in between.
	 */
	constexpr int32 GridBlendStartLevel = 1;
	constexpr int32 GridBlendEndLevel = 2;
	static_assert(GridBlendStartLevel < GridBlendEndLevel, "The blend divides by the number of levels it spans.");

	/**
	 * Outside of the border, the correction keeps the slope of the minimal surface across the border, then fades out with the smooth distance to the border.
	 * The smooth distance can be much shorter than the actual distance in the hollows of a border, so the correction also fades out between these rings.
	 */
	constexpr int32 CorrectionFadeStartRing = 3;
	constexpr int32 CorrectionFadeEndRing = 6;
	static_assert(CorrectionFadeStartRing < CorrectionFadeEndRing, "The fade divides by the number of rings it spans.");

	/** A location is interpolated from the four by four nodes around its cell, which reach this many nodes away from the nodes of a neighboring cell. */
	constexpr int32 InterpolationReach = 3;
	static_assert(GridPadding >= CorrectionFadeEndRing + InterpolationReach, "The padding of the grid must cover every ring of nodes which the correction reaches outside of the border.");

	/** Nodes closer to the border than this fraction of a cell take the correction slope of their neighbors, as theirs is a ratio of two small numbers. */
	constexpr double MinSlopeDistanceFraction = 0.5;

	/** The smooth distance to the border is clamped to this many cells, as a safety against borders which cross themselves. */
	constexpr double MaxCorrectionDistanceCells = 16.0;

	/** Flags of a node of a solver level. */
	enum class ENodeFlags : uint8
	{
		None = 0,

		/** The border is closer than the neighboring node in that direction. */
		BorderEast = 1 << 0,
		BorderWest = 1 << 1,
		BorderNorth = 1 << 2,
		BorderSouth = 1 << 3,

		/** The node is inside of the border. */
		Inside = 1 << 4
	};
	ENUM_CLASS_FLAGS(ENodeFlags);

	/** Border flag of a direction. Directions are numbered east, west, north then south, like the neighbors of a node. */
	constexpr ENodeFlags GetBorderFlag(int32 Direction)
	{
		return static_cast<ENodeFlags>(static_cast<uint8>(ENodeFlags::BorderEast) << Direction);
	}

	static_assert(GetBorderFlag(1) == ENodeFlags::BorderWest && GetBorderFlag(2) == ENodeFlags::BorderNorth && GetBorderFlag(3) == ENodeFlags::BorderSouth, "The border flags must be in the order of the directions.");

	/** How a location within a grid cell is evaluated. */
	enum class ECellMode : uint8
	{
		/** Mean value coordinates alone. */
		MeanValue,

		/** Mean value coordinates plus the correction, blended with the heights interpolated from the grid. */
		Correction,

		/** Heights interpolated from the grid alone. */
		Grid
	};

	/** Marks grid nodes which have not been assigned a level yet. */
	constexpr uint8 UnsetLevel = 255;

	/** Where the border crosses a grid line. */
	struct FBorderCrossing
	{
		double Position = 0.0;
		double Height = 0.0;

		bool operator<(const FBorderCrossing& Other) const { return Position < Other.Position; }
	};

	/** Border seen from an inside node, when it is closer than the neighboring node in a direction. */
	struct FBorderLink
	{
		int32 Node = 0;
		uint8 Direction = 0;

		/** Inverse of the distance to the border, as a fraction of the cell size. */
		double InvFraction = 1.0;
		double Height = 0.0;

		bool operator<(const FBorderLink& Other) const { return Node != Other.Node ? Node < Other.Node : Direction < Other.Direction; }
	};

	/** One resolution of the grid on which the minimal surface is solved. */
	struct FSolverLevel
	{
		int32 NumX = 0;
		int32 NumY = 0;
		double CellSize = 0.0;
		int32 NumInside = 0;

		TArray<ENodeFlags> NodeFlags;

		/** Border links of the inside nodes, sorted by node then by direction. */
		TArray<FBorderLink> BorderLinks;

		TArray<double> Heights;
	};

	/** Minimal surface stored on a regular grid over the footprint of the border. */
	struct FHeightGrid
	{
		double OriginX = 0.0;
		double OriginY = 0.0;
		double CellSize = 0.0;
		double InvCellSize = 0.0;
		int32 NumX = 0;
		int32 NumY = 0;

		/** Height of the minimal surface at every node inside of the border, extended smoothly to the nodes just outside of it. */
		TArray<double> Heights;

		/**
		 * Difference between the minimal surface and mean value coordinates, divided by the smooth distance to the border, at every node near the border.
		 * Unlike the difference itself, this varies slowly across the border, so it can be interpolated and multiplied back by the distance at any location.
		 */
		TArray<double> CorrectionSlopes;

		/** Weight of the interpolated heights at every node, against mean value coordinates plus the correction. */
		TArray<float> GridWeights;

		/** Weight of the correction at every node. Fades out away from the border on the outside. */
		TArray<float> CorrectionWeights;

		/** How locations are evaluated in every cell. */
		TArray<ECellMode> CellModes;
	};

	/**
	 * Assigns to every unset node its distance to the nearest node at level zero, counted in nodes with diagonals allowed, up to MaxLevel.
	 * Nodes further than that stay unset.
	 */
	void SpreadLevels(TArray<uint8>& Levels, int32 NumX, int32 NumY, int32 MaxLevel)
	{
		for (int32 Level = 0; Level < MaxLevel; ++Level)
		{
			for (int32 Y = 0; Y < NumY; ++Y)
			{
				for (int32 X = 0; X < NumX; ++X)
				{
					if (Levels[Y * NumX + X] != UnsetLevel)
					{
						continue;
					}

					bool bFound = false;
					for (int32 NeighborY = FMath::Max(Y - 1, 0); NeighborY <= FMath::Min(Y + 1, NumY - 1) && !bFound; ++NeighborY)
					{
						for (int32 NeighborX = FMath::Max(X - 1, 0); NeighborX <= FMath::Min(X + 1, NumX - 1); ++NeighborX)
						{
							if (Levels[NeighborY * NumX + NeighborX] == Level)
							{
								bFound = true;
								break;
							}
						}
					}

					if (bFound)
					{
						Levels[Y * NumX + X] = static_cast<uint8>(Level + 1);
					}
				}
			}
		}
	}

	/** Catmull-Rom weights of four consecutive nodes, for a location between the two middle ones. The interpolation goes through the nodes, with continuous slopes. */
	void GetInterpolationWeights(double Alpha, double OutWeights[4])
	{
		const double AlphaSquared = Alpha * Alpha;
		const double AlphaCubed = AlphaSquared * Alpha;
		OutWeights[0] = -0.5 * AlphaCubed + AlphaSquared - 0.5 * Alpha;
		OutWeights[1] = 1.5 * AlphaCubed - 2.5 * AlphaSquared + 1.0;
		OutWeights[2] = -1.5 * AlphaCubed + 2.0 * AlphaSquared + 0.5 * Alpha;
		OutWeights[3] = 0.5 * AlphaCubed - 0.5 * AlphaSquared;
	}

	/** Cubic B-spline weights of four consecutive nodes. The result stays between the values of the nodes, with continuous slopes and curvature. */
	void GetSmoothingWeights(double Alpha, double OutWeights[4])
	{
		const double AlphaSquared = Alpha * Alpha;
		const double AlphaCubed = AlphaSquared * Alpha;
		OutWeights[0] = (1.0 - 3.0 * Alpha + 3.0 * AlphaSquared - AlphaCubed) / 6.0;
		OutWeights[1] = (4.0 - 6.0 * AlphaSquared + 3.0 * AlphaCubed) / 6.0;
		OutWeights[2] = (1.0 + 3.0 * Alpha + 3.0 * AlphaSquared - 3.0 * AlphaCubed) / 6.0;
		OutWeights[3] = AlphaCubed / 6.0;
	}

	/** Weighted sum of the four by four nodes which start at FirstNode. */
	template <typename ValueType>
	double InterpolateNodes(const TArray<ValueType>& Values, int32 FirstNode, int32 NumX, const double WeightsX[4], const double WeightsY[4])
	{
		double Result = 0.0;
		for (int32 Y = 0; Y < 4; ++Y)
		{
			const ValueType* Row = &Values[FirstNode + Y * NumX];
			Result += WeightsY[Y] * (WeightsX[0] * Row[0] + WeightsX[1] * Row[1] + WeightsX[2] * Row[2] + WeightsX[3] * Row[3]);
		}

		return Result;
	}
}

struct FPCGSplineInteriorSurface::FState
{
	EPCGSplineInteriorSurfaceProjectionMethod Method = EPCGSplineInteriorSurfaceProjectionMethod::MeanValueCoordinates;

	/** Border points as given, for inverse distance weighting. */
	TArray<FVector> BorderPoints;

	/**
	 * Border polygon without duplicate points, as a structure of arrays. Every array has an extra entry at the end which repeats the first one,
	 * so that the edge starting at a vertex can always read the next vertex.
	 */
	int32 NumVertices = 0;
	TArray<double> VertexX;
	TArray<double> VertexY;
	TArray<double> VertexZ;

	/** Vector from each vertex to the next one. Using it instead of the difference of two vertex offsets keeps the weights accurate far away from the polygon. */
	TArray<double> EdgeX;
	TArray<double> EdgeY;

	/** Heights relative to MeanHeight, to keep precision when the border is far from the origin vertically. */
	TArray<double> RelativeZ;

	/** Mean height of the border, weighted by edge length. Used where the mean value coordinates are not defined. */
	double MeanHeight = 0.0;

	/** Height range of the border. */
	double MinHeight = 0.0;
	double MaxHeight = 0.0;

	/** Length of the border and area it encloses, top-down. */
	double Perimeter = 0.0;
	double Area = 0.0;

	/** 1 if the border is counterclockwise, -1 if it is clockwise. */
	double WindingSign = 1.0;

	/** Minimal surface grid. Only valid if the method is the minimal surface. */
	PCGSplineInteriorSurface::FHeightGrid Grid;

	void BuildPolygon(TConstArrayView<FVector> InBorderPoints);
	double GetInverseDistanceWeightedHeight(const FVector& InLocation) const;
	double GetMeanValueHeight(double LocationX, double LocationY, double* OutSmoothDistance = nullptr) const;
	double GetMeanValueHeightOneByOne(double LocationX, double LocationY, double* OutSmoothDistance) const;
	double GetMinimalSurfaceHeight(double LocationX, double LocationY) const;
	double LimitHeight(double Height) const;

	bool SolveMinimalSurface();
	void GatherBorderCrossings(double Line, const TArray<double>& AlongLine, const TArray<double>& AcrossLine, TArray<PCGSplineInteriorSurface::FBorderCrossing>& OutCrossings) const;
	void SetupSolverLevel(PCGSplineInteriorSurface::FSolverLevel& Level, double OriginX, double OriginY, TArray<uint8>* OutBorderLevels) const;
	void InitializeSolverLevel(PCGSplineInteriorSurface::FSolverLevel& Level, double OriginX, double OriginY, const PCGSplineInteriorSurface::FSolverLevel* CoarserLevel) const;
	bool SolveSolverLevel(PCGSplineInteriorSurface::FSolverLevel& Level) const;
};

void FPCGSplineInteriorSurface::FState::BuildPolygon(TConstArrayView<FVector> InBorderPoints)
{
	using namespace PCGSplineInteriorSurface;

	const int32 NumPoints = InBorderPoints.Num();
	VertexX.Reserve(NumPoints + 1);
	VertexY.Reserve(NumPoints + 1);
	VertexZ.Reserve(NumPoints + 1);

	// Merge runs of points which overlap top-down into a single vertex at their average height. They would otherwise form edges without a direction.
	int32 NumMerged = 0;
	for (int32 PointIndex = 0; PointIndex < NumPoints; ++PointIndex)
	{
		const FVector& Point = InBorderPoints[PointIndex];

		if (NumVertices > 0 && FMath::Square(Point.X - VertexX.Last()) + FMath::Square(Point.Y - VertexY.Last()) <= VertexToleranceSquared)
		{
			++NumMerged;
			VertexZ.Last() += (Point.Z - VertexZ.Last()) / (NumMerged + 1);
		}
		else
		{
			NumMerged = 0;
			VertexX.Add(Point.X);
			VertexY.Add(Point.Y);
			VertexZ.Add(Point.Z);
			++NumVertices;
		}
	}

	// The polygon is closed, so the last vertex can also overlap the first one.
	if (NumVertices > 1 && FMath::Square(VertexX.Last() - VertexX[0]) + FMath::Square(VertexY.Last() - VertexY[0]) <= VertexToleranceSquared)
	{
		VertexZ[0] = 0.5 * (VertexZ[0] + VertexZ.Last());
		VertexX.Pop();
		VertexY.Pop();
		VertexZ.Pop();
		--NumVertices;
	}

	if (NumVertices == 0)
	{
		return;
	}

	const FVector FirstVertex(VertexX[0], VertexY[0], VertexZ[0]);
	VertexX.Add(FirstVertex.X);
	VertexY.Add(FirstVertex.Y);
	VertexZ.Add(FirstVertex.Z);

	EdgeX.SetNumUninitialized(NumVertices + 1);
	EdgeY.SetNumUninitialized(NumVertices + 1);

	double SumLengths = 0.0;
	double SumHeights = 0.0;
	double SignedArea = 0.0;
	for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
	{
		EdgeX[VertexIndex] = VertexX[VertexIndex + 1] - VertexX[VertexIndex];
		EdgeY[VertexIndex] = VertexY[VertexIndex + 1] - VertexY[VertexIndex];
		SignedArea += (VertexX[VertexIndex] - FirstVertex.X) * EdgeY[VertexIndex] - (VertexY[VertexIndex] - FirstVertex.Y) * EdgeX[VertexIndex];

		const double EdgeLength = FMath::Sqrt(FMath::Square(EdgeX[VertexIndex]) + FMath::Square(EdgeY[VertexIndex]));
		SumLengths += EdgeLength;
		SumHeights += EdgeLength * 0.5 * (VertexZ[VertexIndex] + VertexZ[VertexIndex + 1]);
	}

	EdgeX[NumVertices] = EdgeX[0];
	EdgeY[NumVertices] = EdgeY[0];

	MeanHeight = SumLengths > 0.0 ? SumHeights / SumLengths : VertexZ[0];
	Perimeter = SumLengths;
	Area = 0.5 * FMath::Abs(SignedArea);
	WindingSign = SignedArea < 0.0 ? -1.0 : 1.0;

	MinHeight = VertexZ[0];
	MaxHeight = VertexZ[0];
	RelativeZ.SetNumUninitialized(NumVertices + 1);
	for (int32 VertexIndex = 0; VertexIndex <= NumVertices; ++VertexIndex)
	{
		MinHeight = FMath::Min(MinHeight, VertexZ[VertexIndex]);
		MaxHeight = FMath::Max(MaxHeight, VertexZ[VertexIndex]);
		RelativeZ[VertexIndex] = VertexZ[VertexIndex] - MeanHeight;
	}
}

double FPCGSplineInteriorSurface::FState::GetInverseDistanceWeightedHeight(const FVector& InLocation) const
{
	// Existing graphs depend on these exact heights, down to the order of the operations.
	double SumZ = 0.0;
	double SumWeights = 0.0;

	for (const FVector& Point : BorderPoints)
	{
		const double DistanceSquared = FVector::DistSquaredXY(InLocation, Point);

		if (FMath::IsNearlyZero(DistanceSquared))
		{
			return Point.Z;
		}

		const double Weight = 1.0 / DistanceSquared;

		SumWeights += Weight;
		SumZ += Point.Z * Weight;
	}

	// The weights only sum to zero without any border point, or extremely far away from all of them.
	return FMath::IsNearlyZero(SumWeights) ? 0.0 : SumZ / SumWeights;
}

double FPCGSplineInteriorSurface::FState::LimitHeight(double Height) const
{
	// A surface under tension never leaves the height range of its border. Mean value coordinates do: outside of the border they keep extrapolating
	// its slope, steeply so in the hollows of a concave border, and they can overshoot slightly inside of strongly concave borders.
	// Heights are left untouched within the range of the border, and level off smoothly within half that range beyond it.
	const double Margin = 0.5 * (MaxHeight - MinHeight);
	if (Height > MaxHeight)
	{
		return Margin > 0.0 ? MaxHeight + Margin * FMath::Tanh((Height - MaxHeight) / Margin) : MaxHeight;
	}
	else if (Height < MinHeight)
	{
		return Margin > 0.0 ? MinHeight - Margin * FMath::Tanh((MinHeight - Height) / Margin) : MinHeight;
	}

	return Height;
}

double FPCGSplineInteriorSurface::FState::GetMeanValueHeight(double LocationX, double LocationY, double* OutSmoothDistance) const
{
	using namespace PCGSplineInteriorSurface;

	// Same computation as GetMeanValueHeightOneByOne, four vertices at a time. That one explains the math, and is the one which handles
	// locations on the border: this one hands over to it as soon as it finds the location on a vertex or on an edge.
	if (NumVertices < 3)
	{
		return GetMeanValueHeightOneByOne(LocationX, LocationY, OutSmoothDistance);
	}

	const VectorRegister4Double LocationXs = VectorSetFloat1(LocationX);
	const VectorRegister4Double LocationYs = VectorSetFloat1(LocationY);
	const VectorRegister4Double Zeros = VectorZeroDouble();
	const VectorRegister4Double Ones = VectorSetFloat1(1.0);
	const VectorRegister4Double VertexTolerances = VectorSetFloat1(VertexToleranceSquared);
	const VectorRegister4Double EdgeTolerances = VectorSetFloat1(EdgeTolerance);

	VectorRegister4Double SumWeights = Zeros;
	VectorRegister4Double SumAbsWeights = Zeros;
	VectorRegister4Double SumHeights = Zeros;

	// One extra entry for the vertex at the end of the last edge of the chunk, and one in front for the half tangent of the edge before the chunk.
	double OffsetsX[MeanValueChunkSize + 1];
	double OffsetsY[MeanValueChunkSize + 1];
	double DistancesSquared[MeanValueChunkSize + 1];
	double Distances[MeanValueChunkSize + 1];
	double InvDistances[MeanValueChunkSize];
	double HalfTans[MeanValueChunkSize + 1];

	double FirstHalfTan = 0.0;
	double FirstInvDistance = 0.0;
	HalfTans[0] = 0.0;

	for (int32 ChunkStart = 0; ChunkStart < NumVertices; ChunkStart += MeanValueChunkSize)
	{
		const int32 NumEdges = FMath::Min(MeanValueChunkSize, NumVertices - ChunkStart);
		const int32 NumEdgesByFour = NumEdges & ~3;

		// A chunk always has an edge. Static analysis cannot tell, and would see the arrays filled per edge as read before being written.
		CA_ASSUME(NumEdges > 0);
		const double* ChunkVertexX = &VertexX[ChunkStart];
		const double* ChunkVertexY = &VertexY[ChunkStart];
		const double* ChunkEdgeX = &EdgeX[ChunkStart];
		const double* ChunkEdgeY = &EdgeY[ChunkStart];
		const double* ChunkRelativeZ = &RelativeZ[ChunkStart];

		// Offset and distance to every vertex of the chunk, including the one which ends its last edge.
		VectorRegister4Double OnBorderMask = Zeros;
		int32 Index = 0;
		for (; Index + 4 <= NumEdges + 1; Index += 4)
		{
			const VectorRegister4Double OffsetX = VectorSubtract(VectorLoad(ChunkVertexX + Index), LocationXs);
			const VectorRegister4Double OffsetY = VectorSubtract(VectorLoad(ChunkVertexY + Index), LocationYs);
			const VectorRegister4Double DistanceSquared = VectorAdd(VectorMultiply(OffsetX, OffsetX), VectorMultiply(OffsetY, OffsetY));
			OnBorderMask = VectorBitwiseOr(OnBorderMask, VectorCompareLE(DistanceSquared, VertexTolerances));
			VectorStore(OffsetX, OffsetsX + Index);
			VectorStore(OffsetY, OffsetsY + Index);
			VectorStore(DistanceSquared, DistancesSquared + Index);
			VectorStore(VectorSqrt(DistanceSquared), Distances + Index);
		}

		bool bOnBorderTail = false;
		for (; Index <= NumEdges; ++Index)
		{
			OffsetsX[Index] = ChunkVertexX[Index] - LocationX;
			OffsetsY[Index] = ChunkVertexY[Index] - LocationY;
			DistancesSquared[Index] = OffsetsX[Index] * OffsetsX[Index] + OffsetsY[Index] * OffsetsY[Index];
			Distances[Index] = FMath::Sqrt(DistancesSquared[Index]);
			bOnBorderTail |= DistancesSquared[Index] <= VertexToleranceSquared;
		}

		if (bOnBorderTail || VectorMaskBits(OnBorderMask) != 0)
		{
			return GetMeanValueHeightOneByOne(LocationX, LocationY, OutSmoothDistance);
		}

		// Half tangent of the angle spanned by every edge, and inverse distance to its first vertex, from a single division.
		for (Index = 0; Index < NumEdgesByFour; Index += 4)
		{
			const VectorRegister4Double OffsetX = VectorLoad(OffsetsX + Index);
			const VectorRegister4Double OffsetY = VectorLoad(OffsetsY + Index);
			const VectorRegister4Double EdgeVectorX = VectorLoad(ChunkEdgeX + Index);
			const VectorRegister4Double EdgeVectorY = VectorLoad(ChunkEdgeY + Index);
			const VectorRegister4Double Distance = VectorLoad(Distances + Index);

			const VectorRegister4Double Cross = VectorSubtract(VectorMultiply(OffsetX, EdgeVectorY), VectorMultiply(OffsetY, EdgeVectorX));
			const VectorRegister4Double Dot = VectorAdd(VectorLoad(DistancesSquared + Index), VectorAdd(VectorMultiply(OffsetX, EdgeVectorX), VectorMultiply(OffsetY, EdgeVectorY)));
			const VectorRegister4Double DistanceProduct = VectorMultiply(Distance, VectorLoad(Distances + Index + 1));

			const VectorRegister4Double AcuteMask = VectorCompareGE(Dot, Zeros);
			const VectorRegister4Double Numerator = VectorSelect(AcuteMask, Cross, VectorSubtract(DistanceProduct, Dot));
			const VectorRegister4Double Denominator = VectorSelect(AcuteMask, VectorAdd(DistanceProduct, Dot), Cross);

			// Only an edge seen under an obtuse angle can span half a turn. The comparison is false for acute angles since their denominator is larger than their numerator.
			OnBorderMask = VectorBitwiseOr(OnBorderMask, VectorCompareLE(VectorAbs(Denominator), VectorMultiply(EdgeTolerances, VectorSelect(AcuteMask, Zeros, Numerator))));

			const VectorRegister4Double Inverse = VectorDivide(Ones, VectorMultiply(Distance, Denominator));
			VectorStore(VectorMultiply(Denominator, Inverse), InvDistances + Index);
			VectorStore(VectorMultiply(VectorMultiply(Numerator, Distance), Inverse), HalfTans + Index + 1);
		}

		for (; Index < NumEdges; ++Index)
		{
			const double Cross = OffsetsX[Index] * ChunkEdgeY[Index] - OffsetsY[Index] * ChunkEdgeX[Index];
			const double Dot = DistancesSquared[Index] + OffsetsX[Index] * ChunkEdgeX[Index] + OffsetsY[Index] * ChunkEdgeY[Index];
			const double DistanceProduct = Distances[Index] * Distances[Index + 1];
			const bool bAcute = Dot >= 0.0;
			const double Numerator = bAcute ? Cross : (DistanceProduct - Dot);
			const double Denominator = bAcute ? (DistanceProduct + Dot) : Cross;
			bOnBorderTail |= !bAcute && FMath::Abs(Denominator) <= EdgeTolerance * Numerator;

			const double Inverse = 1.0 / (Distances[Index] * Denominator);
			InvDistances[Index] = Denominator * Inverse;
			HalfTans[Index + 1] = Numerator * Distances[Index] * Inverse;
		}

		if (bOnBorderTail || VectorMaskBits(OnBorderMask) != 0)
		{
			return GetMeanValueHeightOneByOne(LocationX, LocationY, OutSmoothDistance);
		}

		// The weight of a vertex needs the edge before it. The first vertex of the polygon is left for the end, when its edge is known.
		if (ChunkStart == 0)
		{
			FirstHalfTan = HalfTans[1];
			FirstInvDistance = InvDistances[0];
			InvDistances[0] = 0.0;
		}

		for (Index = 0; Index < NumEdgesByFour; Index += 4)
		{
			const VectorRegister4Double Weight = VectorMultiply(VectorAdd(VectorLoad(HalfTans + Index), VectorLoad(HalfTans + Index + 1)), VectorLoad(InvDistances + Index));
			SumWeights = VectorAdd(SumWeights, Weight);
			SumAbsWeights = VectorAdd(SumAbsWeights, VectorAbs(Weight));
			SumHeights = VectorAdd(SumHeights, VectorMultiply(Weight, VectorLoad(ChunkRelativeZ + Index)));
		}

		double TailWeights = 0.0;
		double TailAbsWeights = 0.0;
		double TailHeights = 0.0;
		for (; Index < NumEdges; ++Index)
		{
			const double Weight = (HalfTans[Index] + HalfTans[Index + 1]) * InvDistances[Index];
			TailWeights += Weight;
			TailAbsWeights += FMath::Abs(Weight);
			TailHeights += Weight * ChunkRelativeZ[Index];
		}

		SumWeights = VectorAdd(SumWeights, VectorSetFloat1(0.25 * TailWeights));
		SumAbsWeights = VectorAdd(SumAbsWeights, VectorSetFloat1(0.25 * TailAbsWeights));
		SumHeights = VectorAdd(SumHeights, VectorSetFloat1(0.25 * TailHeights));

		HalfTans[0] = HalfTans[NumEdges];
	}

	double Sums[4];
	VectorStore(SumWeights, Sums);
	const double FirstWeight = (HalfTans[0] + FirstHalfTan) * FirstInvDistance;
	const double TotalWeights = Sums[0] + Sums[1] + Sums[2] + Sums[3] + FirstWeight;
	VectorStore(SumAbsWeights, Sums);
	const double TotalAbsWeights = Sums[0] + Sums[1] + Sums[2] + Sums[3] + FMath::Abs(FirstWeight);
	VectorStore(SumHeights, Sums);
	const double TotalHeights = Sums[0] + Sums[1] + Sums[2] + Sums[3] + FirstWeight * RelativeZ[0];

	if (OutSmoothDistance)
	{
		*OutSmoothDistance = 0.0;
	}

	if (!(FMath::Abs(TotalWeights) > WeightSumTolerance * TotalAbsWeights))
	{
		return MeanHeight;
	}

	if (OutSmoothDistance)
	{
		*OutSmoothDistance = 2.0 * WindingSign / TotalWeights;
	}

	return MeanHeight + TotalHeights / TotalWeights;
}

double FPCGSplineInteriorSurface::FState::GetMeanValueHeightOneByOne(double LocationX, double LocationY, double* OutSmoothDistance) const
{
	using namespace PCGSplineInteriorSurface;

	// The sum of the mean value weights is the integral, over all directions, of the inverse of the distance to the border in that direction.
	// Twice its inverse is a smooth stand-in for the distance to the border: it is positive inside, negative outside, zero on the border,
	// and close to the actual distance near the border. It comes for free with the weights.
	if (OutSmoothDistance)
	{
		*OutSmoothDistance = 0.0;
	}

	// Mean value coordinates, in the formulation of Hormann and Floater which is valid for any simple polygon, convex or not, and on both sides of it.
	// The weight of vertex i is (tan(A[i-1] / 2) + tan(A[i] / 2)) / R[i], where R[i] is the distance from the location to the vertex and A[i] is the
	// signed angle spanned by the edge from vertex i to vertex i+1, as seen from the location. The sign of every angle flips with the winding of the
	// polygon, and so do all the weights, which leaves the normalized result unchanged.
	if (NumVertices < 3)
	{
		return MeanHeight;
	}

	double OffsetX = VertexX[0] - LocationX;
	double OffsetY = VertexY[0] - LocationY;
	double DistanceSquared = OffsetX * OffsetX + OffsetY * OffsetY;

	if (DistanceSquared <= VertexToleranceSquared)
	{
		return VertexZ[0];
	}

	double Distance = FMath::Sqrt(DistanceSquared);

	double SumWeights = 0.0;
	double SumAbsWeights = 0.0;
	double SumHeights = 0.0;

	double FirstInvDistance = 0.0;
	double FirstHalfTan = 0.0;
	double PreviousHalfTan = 0.0;

	for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
	{
		const double NextOffsetX = VertexX[VertexIndex + 1] - LocationX;
		const double NextOffsetY = VertexY[VertexIndex + 1] - LocationY;
		const double NextDistanceSquared = NextOffsetX * NextOffsetX + NextOffsetY * NextOffsetY;

		if (NextDistanceSquared <= VertexToleranceSquared)
		{
			return VertexZ[VertexIndex + 1];
		}

		const double NextDistance = FMath::Sqrt(NextDistanceSquared);

		// Sine and cosine of the angle spanned by the edge, scaled by both distances.
		const double Cross = OffsetX * EdgeY[VertexIndex] - OffsetY * EdgeX[VertexIndex];
		const double Dot = DistanceSquared + OffsetX * EdgeX[VertexIndex] + OffsetY * EdgeY[VertexIndex];
		const double DistanceProduct = Distance * NextDistance;

		// tan(A / 2) is sin(A) / (1 + cos(A)), or (1 - cos(A)) / sin(A). Use the form which does not subtract nearly equal numbers.
		double Numerator;
		double Denominator;
		if (Dot >= 0.0)
		{
			Numerator = Cross;
			Denominator = DistanceProduct + Dot;
		}
		else
		{
			Numerator = DistanceProduct - Dot;
			Denominator = Cross;

			// The edge spans half a turn, so the location is on it.
			if (FMath::Abs(Denominator) <= EdgeTolerance * Numerator)
			{
				return (NextDistance * VertexZ[VertexIndex] + Distance * VertexZ[VertexIndex + 1]) / (Distance + NextDistance);
			}
		}

		// One division gives both 1 / Distance and Numerator / Denominator.
		const double Inverse = 1.0 / (Distance * Denominator);
		const double InvDistance = Denominator * Inverse;
		const double HalfTan = Numerator * Distance * Inverse;

		if (VertexIndex == 0)
		{
			FirstInvDistance = InvDistance;
			FirstHalfTan = HalfTan;
		}
		else
		{
			const double Weight = (PreviousHalfTan + HalfTan) * InvDistance;
			SumWeights += Weight;
			SumAbsWeights += FMath::Abs(Weight);
			SumHeights += Weight * RelativeZ[VertexIndex];
		}

		PreviousHalfTan = HalfTan;
		OffsetX = NextOffsetX;
		OffsetY = NextOffsetY;
		DistanceSquared = NextDistanceSquared;
		Distance = NextDistance;
	}

	// The first vertex needs the last edge.
	const double FirstWeight = (PreviousHalfTan + FirstHalfTan) * FirstInvDistance;
	SumWeights += FirstWeight;
	SumAbsWeights += FMath::Abs(FirstWeight);
	SumHeights += FirstWeight * RelativeZ[0];

	if (!(FMath::Abs(SumWeights) > WeightSumTolerance * SumAbsWeights))
	{
		return MeanHeight;
	}

	if (OutSmoothDistance)
	{
		*OutSmoothDistance = 2.0 * WindingSign / SumWeights;
	}

	return MeanHeight + SumHeights / SumWeights;
}

void FPCGSplineInteriorSurface::FState::GatherBorderCrossings(double Line, const TArray<double>& AlongLine, const TArray<double>& AcrossLine, TArray<PCGSplineInteriorSurface::FBorderCrossing>& OutCrossings) const
{
	OutCrossings.Reset();

	for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
	{
		const double Start = AcrossLine[VertexIndex];
		const double End = AcrossLine[VertexIndex + 1];

		// An edge is crossed when its ends are on different sides of the line. A vertex on the line belongs to the lower side, so it is counted once.
		if ((Start > Line) != (End > Line))
		{
			const double Alpha = (Line - Start) / (End - Start);
			PCGSplineInteriorSurface::FBorderCrossing& Crossing = OutCrossings.Emplace_GetRef();
			Crossing.Position = AlongLine[VertexIndex] + Alpha * (AlongLine[VertexIndex + 1] - AlongLine[VertexIndex]);
			Crossing.Height = VertexZ[VertexIndex] + Alpha * (VertexZ[VertexIndex + 1] - VertexZ[VertexIndex]);
		}
	}

	OutCrossings.Sort();
}

void FPCGSplineInteriorSurface::FState::SetupSolverLevel(PCGSplineInteriorSurface::FSolverLevel& Level, double OriginX, double OriginY, TArray<uint8>* OutBorderLevels) const
{
	using namespace PCGSplineInteriorSurface;

	const int32 NumX = Level.NumX;
	const int32 NumY = Level.NumY;
	const double CellSize = Level.CellSize;
	const double InvCellSize = 1.0 / CellSize;

	Level.NodeFlags.Init(ENodeFlags::None, NumX * NumY);
	Level.BorderLinks.Reset();
	Level.NumInside = 0;

	if (OutBorderLevels)
	{
		OutBorderLevels->Init(UnsetLevel, NumX * NumY);
	}

	TArray<FBorderCrossing> Crossings;

	// A node is inside of the border when an odd number of crossings are before it on its grid line.
	// A link between two neighboring nodes is cut by the border when there is a crossing from the first node included, to the second node excluded.
	// Both rules use the same comparisons, so that the two nodes of a link always agree on whether it is cut.
	for (int32 Y = 0; Y < NumY; ++Y)
	{
		GatherBorderCrossings(OriginY + Y * CellSize, VertexX, VertexY, Crossings);

		int32 NumBefore = 0;
		for (int32 X = 0; X < NumX; ++X)
		{
			const double NodeX = OriginX + X * CellSize;
			while (NumBefore < Crossings.Num() && Crossings[NumBefore].Position < NodeX)
			{
				++NumBefore;
			}

			if (NumBefore % 2 == 0)
			{
				continue;
			}

			const int32 Node = Y * NumX + X;
			Level.NodeFlags[Node] |= ENodeFlags::Inside;
			++Level.NumInside;

			if (NumBefore < Crossings.Num() && Crossings[NumBefore].Position < OriginX + (X + 1) * CellSize)
			{
				Level.NodeFlags[Node] |= ENodeFlags::BorderEast;
				FBorderLink& Link = Level.BorderLinks.Emplace_GetRef();
				Link.Node = Node;
				Link.Direction = 0;
				Link.InvFraction = 1.0 / FMath::Max((Crossings[NumBefore].Position - NodeX) * InvCellSize, SolverMinBorderFraction);
				Link.Height = Crossings[NumBefore].Height;
			}

			if (Crossings[NumBefore - 1].Position >= OriginX + (X - 1) * CellSize)
			{
				Level.NodeFlags[Node] |= ENodeFlags::BorderWest;
				FBorderLink& Link = Level.BorderLinks.Emplace_GetRef();
				Link.Node = Node;
				Link.Direction = 1;
				Link.InvFraction = 1.0 / FMath::Max((NodeX - Crossings[NumBefore - 1].Position) * InvCellSize, SolverMinBorderFraction);
				Link.Height = Crossings[NumBefore - 1].Height;
			}
		}

		// The border goes through the cells on both sides of the grid line at every crossing. The corners of these cells are at level zero.
		if (OutBorderLevels)
		{
			for (const FBorderCrossing& Crossing : Crossings)
			{
				const int32 CellX = FMath::FloorToInt32((Crossing.Position - OriginX) * InvCellSize);
				for (int32 CornerY = FMath::Max(Y - 1, 0); CornerY <= FMath::Min(Y + 1, NumY - 1); ++CornerY)
				{
					for (int32 CornerX = FMath::Max(CellX, 0); CornerX <= FMath::Min(CellX + 1, NumX - 1); ++CornerX)
					{
						(*OutBorderLevels)[CornerY * NumX + CornerX] = 0;
					}
				}
			}
		}
	}

	for (int32 X = 0; X < NumX; ++X)
	{
		GatherBorderCrossings(OriginX + X * CellSize, VertexY, VertexX, Crossings);

		int32 NumBefore = 0;
		for (int32 Y = 0; Y < NumY; ++Y)
		{
			const double NodeY = OriginY + Y * CellSize;
			while (NumBefore < Crossings.Num() && Crossings[NumBefore].Position < NodeY)
			{
				++NumBefore;
			}

			const int32 Node = Y * NumX + X;
			if (!EnumHasAnyFlags(Level.NodeFlags[Node], ENodeFlags::Inside))
			{
				continue;
			}

			if (NumBefore < Crossings.Num() && Crossings[NumBefore].Position < OriginY + (Y + 1) * CellSize)
			{
				Level.NodeFlags[Node] |= ENodeFlags::BorderNorth;
				FBorderLink& Link = Level.BorderLinks.Emplace_GetRef();
				Link.Node = Node;
				Link.Direction = 2;
				Link.InvFraction = 1.0 / FMath::Max((Crossings[NumBefore].Position - NodeY) * InvCellSize, SolverMinBorderFraction);
				Link.Height = Crossings[NumBefore].Height;
			}

			if (NumBefore > 0 && Crossings[NumBefore - 1].Position >= OriginY + (Y - 1) * CellSize)
			{
				Level.NodeFlags[Node] |= ENodeFlags::BorderSouth;
				FBorderLink& Link = Level.BorderLinks.Emplace_GetRef();
				Link.Node = Node;
				Link.Direction = 3;
				Link.InvFraction = 1.0 / FMath::Max((NodeY - Crossings[NumBefore - 1].Position) * InvCellSize, SolverMinBorderFraction);
				Link.Height = Crossings[NumBefore - 1].Height;
			}
		}

		if (OutBorderLevels)
		{
			for (const FBorderCrossing& Crossing : Crossings)
			{
				const int32 CellY = FMath::FloorToInt32((Crossing.Position - OriginY) * InvCellSize);
				for (int32 CornerY = FMath::Max(CellY, 0); CornerY <= FMath::Min(CellY + 1, NumY - 1); ++CornerY)
				{
					for (int32 CornerX = FMath::Max(X - 1, 0); CornerX <= FMath::Min(X + 1, NumX - 1); ++CornerX)
					{
						(*OutBorderLevels)[CornerY * NumX + CornerX] = 0;
					}
				}
			}
		}
	}

	// Rows and columns are classified independently, and can disagree for a node which is exactly on the border.
	// Any link which leads to a node outside of the border without being cut becomes a link to the surface at that node.
	const int32 NeighborOffsets[4] = { 1, -1, NumX, -NumX };
	for (int32 Node = 0; Node < NumX * NumY; ++Node)
	{
		if (!EnumHasAnyFlags(Level.NodeFlags[Node], ENodeFlags::Inside))
		{
			continue;
		}

		for (int32 Direction = 0; Direction < 4; ++Direction)
		{
			const int32 Neighbor = Node + NeighborOffsets[Direction];
			if (!EnumHasAnyFlags(Level.NodeFlags[Node], GetBorderFlag(Direction)) && !EnumHasAnyFlags(Level.NodeFlags[Neighbor], ENodeFlags::Inside))
			{
				Level.NodeFlags[Node] |= GetBorderFlag(Direction);
				FBorderLink& Link = Level.BorderLinks.Emplace_GetRef();
				Link.Node = Node;
				Link.Direction = static_cast<uint8>(Direction);
				Link.InvFraction = 1.0;
				Link.Height = GetMeanValueHeight(OriginX + (Neighbor % NumX) * CellSize, OriginY + (Neighbor / NumX) * CellSize);

				// No crossing accounts for this link, so the node was not marked as the corner of a cell which the border goes through.
				if (OutBorderLevels)
				{
					(*OutBorderLevels)[Node] = 0;
				}
			}
		}
	}

	Level.BorderLinks.Sort();

	if (OutBorderLevels)
	{
		for (int32 Node = 0; Node < NumX * NumY; ++Node)
		{
			if (!EnumHasAnyFlags(Level.NodeFlags[Node], ENodeFlags::Inside))
			{
				(*OutBorderLevels)[Node] = 0;
			}
		}

	}
}

void FPCGSplineInteriorSurface::FState::InitializeSolverLevel(PCGSplineInteriorSurface::FSolverLevel& Level, double OriginX, double OriginY, const PCGSplineInteriorSurface::FSolverLevel* CoarserLevel) const
{
	using namespace PCGSplineInteriorSurface;

	const int32 NumX = Level.NumX;
	const int32 NumY = Level.NumY;

	Level.Heights.Init(MeanHeight, NumX * NumY);

	TArray<int32> MeanValueNodes;

	for (int32 Y = 0; Y < NumY; ++Y)
	{
		for (int32 X = 0; X < NumX; ++X)
		{
			const int32 Node = Y * NumX + X;
			if (!EnumHasAnyFlags(Level.NodeFlags[Node], ENodeFlags::Inside))
			{
				continue;
			}

			// Start from the solution of the coarser level where its nodes surround this node, and from mean value coordinates elsewhere.
			bool bInterpolated = false;
			if (CoarserLevel)
			{
				const int32 CoarseX = X / 2;
				const int32 CoarseY = Y / 2;
				const int32 CoarseEndX = CoarseX + (X % 2);
				const int32 CoarseEndY = CoarseY + (Y % 2);

				if (CoarseEndX < CoarserLevel->NumX && CoarseEndY < CoarserLevel->NumY)
				{
					const int32 Corners[4] =
					{
						CoarseY * CoarserLevel->NumX + CoarseX,
						CoarseY * CoarserLevel->NumX + CoarseEndX,
						CoarseEndY * CoarserLevel->NumX + CoarseX,
						CoarseEndY * CoarserLevel->NumX + CoarseEndX
					};

					bInterpolated = true;
					double SumHeights = 0.0;
					for (int32 Corner : Corners)
					{
						bInterpolated &= EnumHasAnyFlags(CoarserLevel->NodeFlags[Corner], ENodeFlags::Inside);
						SumHeights += CoarserLevel->Heights[Corner];
					}

					Level.Heights[Node] = 0.25 * SumHeights;
				}
			}

			if (!bInterpolated)
			{
				MeanValueNodes.Add(Node);
			}
		}
	}

	ParallelFor(TEXT("PCGSplineInteriorSurface.InitializeSolverLevel"), MeanValueNodes.Num(), GridMinNodesPerBatch, [this, &Level, &MeanValueNodes, OriginX, OriginY, NumX](int32 Index)
	{
		const int32 Node = MeanValueNodes[Index];
		Level.Heights[Node] = GetMeanValueHeight(OriginX + (Node % NumX) * Level.CellSize, OriginY + (Node / NumX) * Level.CellSize);
	});
}

bool FPCGSplineInteriorSurface::FState::SolveSolverLevel(PCGSplineInteriorSurface::FSolverLevel& Level) const
{
	using namespace PCGSplineInteriorSurface;

	// A surface z(x, y) has minimal area when div(grad(z) / sqrt(1 + |grad(z)|^2)) = 0. With the stretch factor 1 / sqrt(1 + |grad(z)|^2) frozen,
	// this is a linear system with a symmetric five point stencil. Its weights are averaged from the four quadrants around each node,
	// where the gradient comes from the two links which bound the quadrant.
	// The border is accounted for where it actually crosses the grid: a link cut by the border uses the height of the border at the crossing,
	// and the distance to it, instead of the neighboring node.
	// The equations are solved with Newton iterations, which also account for how the stretch factors change with the heights. That part is
	// applied quadrant by quadrant on top of the five point stencil, and is what keeps the iterations fast where the surface is steep.
	const int32 NumX = Level.NumX;
	const int32 NumY = Level.NumY;
	const int32 NumNodes = NumX * NumY;
	const double InvCellSizeSquared = 1.0 / FMath::Square(Level.CellSize);

	// The solve stops when an iteration changes the heights by less than this fraction of the height range of the border,
	// or by less than the smallest change worth iterating for when that range is very small.
	constexpr double SolverTolerance = 1.0e-5;
	constexpr double SolverMinTolerance = 1.0e-6;
	const double Tolerance = FMath::Max(SolverTolerance * (MaxHeight - MinHeight), SolverMinTolerance);

	const int32 NeighborOffsets[4] = { 1, -1, NumX, -NumX };
	const int32 OppositeDirections[4] = { 1, 0, 3, 2 };

	TArray<double>& Heights = Level.Heights;

	// Per node: sum of the two quadrant factors on each side of each link, and how fast each quadrant factor changes with its slope.
	// Quadrants are ordered north east, south east, north west, south west.
	TArray<double> HalfWeights[4];
	TArray<double> QuadrantRates[4];
	for (int32 Index = 0; Index < 4; ++Index)
	{
		HalfWeights[Index].SetNumZeroed(NumNodes);
		QuadrantRates[Index].SetNumZeroed(NumNodes);
	}

	TArray<double> WeightEast;
	TArray<double> WeightNorth;
	TArray<double> Diagonal;
	TArray<double> InvPivots;
	TArray<double> Residual;
	TArray<double> TrialHeights;
	TArray<double> Step;
	WeightEast.SetNumZeroed(NumNodes);
	WeightNorth.SetNumZeroed(NumNodes);
	Diagonal.Init(1.0, NumNodes);
	InvPivots.Init(1.0, NumNodes);
	Residual.SetNumZeroed(NumNodes);
	TrialHeights.SetNumZeroed(NumNodes);
	Step.SetNumZeroed(NumNodes);

	// Work vectors of the linear solver.
	TArray<double> LinearResidual;
	TArray<double> ShadowResidual;
	TArray<double> SearchDirection;
	TArray<double> SearchProduct;
	TArray<double> Preconditioned;
	TArray<double> PreconditionedProduct;
	LinearResidual.SetNumZeroed(NumNodes);
	ShadowResidual.SetNumZeroed(NumNodes);
	SearchDirection.SetNumZeroed(NumNodes);
	SearchProduct.SetNumZeroed(NumNodes);
	Preconditioned.SetNumZeroed(NumNodes);
	PreconditionedProduct.SetNumZeroed(NumNodes);

	// Height difference along each of the four links of an inside node. Consumes the border links of the node, which are sorted by node and direction.
	// A link cut by the border gives its difference scaled to a full link, and a non zero scale.
	// OutSlopeSources gives the link from which the stretch factor of the quadrants along each link takes its slope. This is the opposite link
	// when the link is cut to less than half its length, and shorter than the opposite link: dividing a height difference by a short distance
	// makes the stretch factor swing wildly with the height of the node, when the slope on the other side of the node is nearly as good an estimate.
	auto GetDifferences = [&Level, NumX, &OppositeDirections](const TArray<double>& InHeights, int32 Node, int32& InOutLinkIndex, double OutDifferences[4], double OutScales[4], int32 OutSlopeSources[4])
	{
		const ENodeFlags Flags = Level.NodeFlags[Node];
		const double Height = InHeights[Node];
		OutDifferences[0] = InHeights[Node + 1] - Height;
		OutDifferences[1] = InHeights[Node - 1] - Height;
		OutDifferences[2] = InHeights[Node + NumX] - Height;
		OutDifferences[3] = InHeights[Node - NumX] - Height;

		for (int32 Direction = 0; Direction < 4; ++Direction)
		{
			OutScales[Direction] = 0.0;
			if (EnumHasAnyFlags(Flags, GetBorderFlag(Direction)))
			{
				const FBorderLink& Link = Level.BorderLinks[InOutLinkIndex++];
				OutDifferences[Direction] = (Link.Height - Height) * Link.InvFraction;
				OutScales[Direction] = Link.InvFraction;
			}
		}

		// Largest scale applied to the height difference along a link cut by the border, when it is used to estimate the slope of the surface.
		constexpr double SolverMaxSlopeScale = 2.0;

		for (int32 Direction = 0; Direction < 4; ++Direction)
		{
			const int32 Opposite = OppositeDirections[Direction];
			OutSlopeSources[Direction] = (OutScales[Direction] > FMath::Max(OutScales[Opposite], SolverMaxSlopeScale)) ? Opposite : Direction;
		}
	};

	// Residual of the equations for the given heights, along with the stencil weights and quadrant rates at these heights.
	// Returns the squared norm of the residual, relative to the diagonal.
	auto Assemble = [&](const TArray<double>& InHeights)
	{
		int32 LinkIndex = 0;
		for (int32 Y = 1; Y < NumY - 1; ++Y)
		{
			for (int32 X = 1; X < NumX - 1; ++X)
			{
				const int32 Node = Y * NumX + X;
				if (!EnumHasAnyFlags(Level.NodeFlags[Node], ENodeFlags::Inside))
				{
					continue;
				}

				double Differences[4];
				double Scales[4];
				int32 SlopeSources[4];
				GetDifferences(InHeights, Node, LinkIndex, Differences, Scales, SlopeSources);

				double Factors[4];
				for (int32 Quadrant = 0; Quadrant < 4; ++Quadrant)
				{
					const double SlopeSquared = (FMath::Square(Differences[SlopeSources[Quadrant / 2]]) + FMath::Square(Differences[SlopeSources[2 + Quadrant % 2]])) * InvCellSizeSquared;
					const double Stretch = FMath::Sqrt(1.0 + SlopeSquared);
					Factors[Quadrant] = 0.25 / Stretch;
					QuadrantRates[Quadrant][Node] = Factors[Quadrant] * InvCellSizeSquared / (1.0 + SlopeSquared);
				}

				HalfWeights[0][Node] = Factors[0] + Factors[1];
				HalfWeights[1][Node] = Factors[2] + Factors[3];
				HalfWeights[2][Node] = Factors[0] + Factors[2];
				HalfWeights[3][Node] = Factors[1] + Factors[3];
			}
		}

		double ResidualNorm = 0.0;
		LinkIndex = 0;
		for (int32 Y = 1; Y < NumY - 1; ++Y)
		{
			for (int32 X = 1; X < NumX - 1; ++X)
			{
				const int32 Node = Y * NumX + X;
				const ENodeFlags Flags = Level.NodeFlags[Node];
				if (!EnumHasAnyFlags(Flags, ENodeFlags::Inside))
				{
					continue;
				}

				const double Height = InHeights[Node];
				double SumWeights = 0.0;
				double SumResidual = 0.0;
				double InsideWeights[4] = { 0.0, 0.0, 0.0, 0.0 };

				for (int32 Direction = 0; Direction < 4; ++Direction)
				{
					if (EnumHasAnyFlags(Flags, GetBorderFlag(Direction)))
					{
						const FBorderLink& Link = Level.BorderLinks[LinkIndex++];
						const double Weight = 2.0 * HalfWeights[Direction][Node] * Link.InvFraction;
						SumWeights += Weight;
						SumResidual += Weight * (Link.Height - Height);
					}
					else
					{
						const int32 Neighbor = Node + NeighborOffsets[Direction];
						const double Weight = HalfWeights[Direction][Node] + HalfWeights[OppositeDirections[Direction]][Neighbor];
						InsideWeights[Direction] = Weight;
						SumWeights += Weight;
						SumResidual += Weight * (InHeights[Neighbor] - Height);
					}
				}

				WeightEast[Node] = InsideWeights[0];
				WeightNorth[Node] = InsideWeights[2];
				Diagonal[Node] = SumWeights;
				Residual[Node] = SumResidual;
				ResidualNorm += SumResidual * SumResidual / SumWeights;
			}
		}

		return ResidualNorm;
	};

	// Product of the Jacobian of the equations, at the heights last assembled, with a vector which is zero outside of the border.
	auto ApplyJacobian = [&](const TArray<double>& Vector, TArray<double>& OutProduct)
	{
		for (int32 Y = 1; Y < NumY - 1; ++Y)
		{
			const int32 RowStart = Y * NumX;
			for (int32 Node = RowStart + 1; Node < RowStart + NumX - 1; ++Node)
			{
				OutProduct[Node] = Diagonal[Node] * Vector[Node]
					- WeightEast[Node] * Vector[Node + 1] - WeightEast[Node - 1] * Vector[Node - 1]
					- WeightNorth[Node] * Vector[Node + NumX] - WeightNorth[Node - NumX] * Vector[Node - NumX];
			}
		}

		int32 LinkIndex = 0;
		for (int32 Y = 1; Y < NumY - 1; ++Y)
		{
			for (int32 X = 1; X < NumX - 1; ++X)
			{
				const int32 Node = Y * NumX + X;
				if (!EnumHasAnyFlags(Level.NodeFlags[Node], ENodeFlags::Inside))
				{
					continue;
				}

				double Differences[4];
				double Scales[4];
				int32 SlopeSources[4];
				GetDifferences(Heights, Node, LinkIndex, Differences, Scales, SlopeSources);

				// Change of each difference. A link cut by the border only depends on this node.
				const double Value = Vector[Node];
				double Changes[4];
				for (int32 Direction = 0; Direction < 4; ++Direction)
				{
					Changes[Direction] = (Scales[Direction] > 0.0) ? (-Value * Scales[Direction]) : (Vector[Node + NeighborOffsets[Direction]] - Value);
				}

				for (int32 Quadrant = 0; Quadrant < 4; ++Quadrant)
				{
					const int32 DirectionX = Quadrant / 2;
					const int32 DirectionY = 2 + Quadrant % 2;
					const double DifferenceX = Differences[DirectionX];
					const double DifferenceY = Differences[DirectionY];

					// The factor of the quadrant decreases when its slope increases, which changes the pull of both of its links.
					const int32 SlopeX = SlopeSources[DirectionX];
					const int32 SlopeY = SlopeSources[DirectionY];
					const double FactorChange = -QuadrantRates[Quadrant][Node] * (Differences[SlopeX] * Changes[SlopeX] + Differences[SlopeY] * Changes[SlopeY]);
					const bool bCutX = Scales[DirectionX] > 0.0;
					const bool bCutY = Scales[DirectionY] > 0.0;

					OutProduct[Node] -= FactorChange * ((bCutX ? 2.0 : 1.0) * DifferenceX + (bCutY ? 2.0 : 1.0) * DifferenceY);

					if (!bCutX)
					{
						OutProduct[Node + NeighborOffsets[DirectionX]] += FactorChange * DifferenceX;
					}

					if (!bCutY)
					{
						OutProduct[Node + NeighborOffsets[DirectionY]] += FactorChange * DifferenceY;
					}
				}
			}
		}
	};

	// Incomplete factorization of the five point stencil, which moves most of what it drops onto the diagonal. As a preconditioner it resolves
	// the long range part of the solution far better than the diagonal alone, at the cost of two sweeps over the grid.
	auto ApplyPreconditioner = [&WeightEast, &WeightNorth, &InvPivots, NumX, NumY](const TArray<double>& Vector, TArray<double>& OutResult)
	{
		for (int32 Y = 1; Y < NumY - 1; ++Y)
		{
			const int32 RowStart = Y * NumX;
			for (int32 Node = RowStart + 1; Node < RowStart + NumX - 1; ++Node)
			{
				OutResult[Node] = (Vector[Node] + WeightEast[Node - 1] * OutResult[Node - 1] + WeightNorth[Node - NumX] * OutResult[Node - NumX]) * InvPivots[Node];
			}
		}

		for (int32 Y = NumY - 2; Y >= 1; --Y)
		{
			const int32 RowStart = Y * NumX;
			for (int32 Node = RowStart + NumX - 2; Node > RowStart; --Node)
			{
				OutResult[Node] += (WeightEast[Node] * OutResult[Node + 1] + WeightNorth[Node] * OutResult[Node + NumX]) * InvPivots[Node];
			}
		}
	};

	auto DotProduct = [NumNodes](const TArray<double>& A, const TArray<double>& B)
	{
		double Sum = 0.0;
		for (int32 Node = 0; Node < NumNodes; ++Node)
		{
			Sum += A[Node] * B[Node];
		}

		return Sum;
	};

	double ResidualNorm = Assemble(Heights);

	// The solve fails if it has not converged after this many iterations.
	constexpr int32 SolverMaxIterations = 25;

	for (int32 Iteration = 0; Iteration < SolverMaxIterations; ++Iteration)
	{
		for (int32 Y = 1; Y < NumY - 1; ++Y)
		{
			const int32 RowStart = Y * NumX;
			for (int32 Node = RowStart + 1; Node < RowStart + NumX - 1; ++Node)
			{
				const double West = WeightEast[Node - 1];
				const double South = WeightNorth[Node - NumX];
				const double Pivot = Diagonal[Node]
					- West * (West + SolverDroppedFillFraction * WeightNorth[Node - 1]) * InvPivots[Node - 1]
					- South * (South + SolverDroppedFillFraction * WeightEast[Node - NumX]) * InvPivots[Node - NumX];
				InvPivots[Node] = 1.0 / Pivot;
			}
		}

		// Stabilized biconjugate gradients for the Newton step, since the Jacobian is not symmetric next to the border.
		// Nodes outside of the border have no weights and no residual, so they never change.
		for (int32 Node = 0; Node < NumNodes; ++Node)
		{
			Step[Node] = 0.0;
			LinearResidual[Node] = Residual[Node];
			ShadowResidual[Node] = Residual[Node];
			SearchDirection[Node] = 0.0;
			SearchProduct[Node] = 0.0;
		}

		// The linear system of an iteration is only solved down to this fraction of its initial residual, in at most this many iterations.
		constexpr double SolverLinearTolerance = 1.0e-1;
		constexpr int32 SolverMaxLinearIterations = 100;

		const double InitialNorm = DotProduct(LinearResidual, LinearResidual);
		const double TargetNorm = FMath::Square(SolverLinearTolerance) * InitialNorm;
		double Projection = 1.0;
		double StepAlongDirection = 1.0;
		double StepAlongResidual = 1.0;
		double LinearNorm = InitialNorm;

		for (int32 LinearIteration = 0; LinearIteration < SolverMaxLinearIterations && LinearNorm > TargetNorm; ++LinearIteration)
		{
			const double NewProjection = DotProduct(ShadowResidual, LinearResidual);
			if (NewProjection == 0.0 || StepAlongResidual == 0.0)
			{
				break;
			}

			const double DirectionScale = (NewProjection / Projection) * (StepAlongDirection / StepAlongResidual);
			Projection = NewProjection;
			for (int32 Node = 0; Node < NumNodes; ++Node)
			{
				SearchDirection[Node] = LinearResidual[Node] + DirectionScale * (SearchDirection[Node] - StepAlongResidual * SearchProduct[Node]);
			}

			ApplyPreconditioner(SearchDirection, Preconditioned);
			ApplyJacobian(Preconditioned, SearchProduct);

			const double ShadowProduct = DotProduct(ShadowResidual, SearchProduct);
			if (ShadowProduct == 0.0)
			{
				break;
			}

			StepAlongDirection = Projection / ShadowProduct;
			for (int32 Node = 0; Node < NumNodes; ++Node)
			{
				Step[Node] += StepAlongDirection * Preconditioned[Node];
				LinearResidual[Node] -= StepAlongDirection * SearchProduct[Node];
			}

			ApplyPreconditioner(LinearResidual, Preconditioned);
			ApplyJacobian(Preconditioned, PreconditionedProduct);

			const double ProductNorm = DotProduct(PreconditionedProduct, PreconditionedProduct);
			StepAlongResidual = ProductNorm > 0.0 ? DotProduct(PreconditionedProduct, LinearResidual) / ProductNorm : 0.0;
			for (int32 Node = 0; Node < NumNodes; ++Node)
			{
				Step[Node] += StepAlongResidual * Preconditioned[Node];
				LinearResidual[Node] -= StepAlongResidual * PreconditionedProduct[Node];
			}

			LinearNorm = DotProduct(LinearResidual, LinearResidual);
		}

		double MaxStep = 0.0;
		for (int32 Node = 0; Node < NumNodes; ++Node)
		{
			MaxStep = FMath::Max(MaxStep, FMath::Abs(Step[Node]));
		}

		if (!FMath::IsFinite(MaxStep))
		{
			return false;
		}

		// Shorten the step until the residual decreases. The full step is accepted near the solution, which is what makes the iterations converge fast.
		// A step is halved until it decreases the residual by at least this fraction of the step taken, at most this many times.
		constexpr double SolverSufficientDecrease = 1.0e-4;
		constexpr int32 SolverMaxStepHalvings = 8;

		double StepScale = 1.0;
		bool bAccepted = false;
		for (int32 Halving = 0; Halving < SolverMaxStepHalvings && !bAccepted; ++Halving)
		{
			for (int32 Node = 0; Node < NumNodes; ++Node)
			{
				TrialHeights[Node] = Heights[Node] + StepScale * Step[Node];
			}

			const double TrialNorm = Assemble(TrialHeights);

			// A step below the tolerance is accepted as is, since rounding hides the decrease of a residual which is already negligible.
			if (TrialNorm <= FMath::Square(1.0 - SolverSufficientDecrease * StepScale) * ResidualNorm || MaxStep <= Tolerance)
			{
				ResidualNorm = TrialNorm;
				bAccepted = true;
			}
			else
			{
				StepScale *= 0.5;
			}
		}

		if (!bAccepted)
		{
			return false;
		}

		Swap(Heights, TrialHeights);

		// The full step is what tells how far the heights are from the solution. A shortened step is small without being close to it.
		if (MaxStep <= Tolerance)
		{
			return true;
		}
	}

	return false;
}

bool FPCGSplineInteriorSurface::FState::SolveMinimalSurface()
{
	using namespace PCGSplineInteriorSurface;

	if (NumVertices < 3)
	{
		return false;
	}

	double MinX = VertexX[0];
	double MaxX = VertexX[0];
	double MinY = VertexY[0];
	double MaxY = VertexY[0];
	for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
	{
		MinX = FMath::Min(MinX, VertexX[VertexIndex]);
		MaxX = FMath::Max(MaxX, VertexX[VertexIndex]);
		MinY = FMath::Min(MinY, VertexY[VertexIndex]);
		MaxY = FMath::Max(MaxY, VertexY[VertexIndex]);
	}

	const double SizeX = MaxX - MinX;
	const double SizeY = MaxY - MinY;
	const double MaxSize = FMath::Max(SizeX, SizeY);
	if (!(Area > 0.0) || !(Perimeter > 0.0))
	{
		return false;
	}

	// The grid has about one cell per border edge, within these numbers of cells along the largest dimension of the border.
	constexpr int32 GridMinCellsAcrossBounds = 64;
	constexpr int32 GridMaxCellsAcrossBounds = 160;

	// Minimum number of cells across the mean width of the border polygon, so that thin shapes are resolved across their width.
	constexpr int32 GridCellsAcrossWidth = 12;

	// Limits on the size of the grid, which bound the cost of the solve and the memory used by the surface.
	constexpr int32 GridMaxInsideNodes = 65536;
	constexpr int32 GridMaxNodes = 1 << 18;
	constexpr int32 GridMaxCellsPerSide = 4096;

	// Cell size from the spacing of the border points and the size of the border: about one cell per border edge, fine enough for the overall shape
	// and for its width, within the limits on the size of the grid.
	const double MeanWidth = 2.0 * Area / Perimeter;
	const double MeanEdgeLength = Perimeter / NumVertices;
	double CellSize = FMath::Clamp(MeanEdgeLength, MaxSize / GridMaxCellsAcrossBounds, MaxSize / GridMinCellsAcrossBounds);
	CellSize = FMath::Min(CellSize, MeanWidth / GridCellsAcrossWidth);
	CellSize = FMath::Max3(CellSize, FMath::Sqrt(Area / GridMaxInsideNodes), MaxSize / GridMaxCellsPerSide);

	// The solver starts on a coarser grid whose cells are at most this fraction of the mean width of the border polygon, and refines it up to this many times.
	constexpr double SolverCoarsestCellFraction = 0.25;
	constexpr int32 SolverMaxCoarsenings = 6;

	// The solver refines a coarser grid, so the number of cells is a multiple of the coarsest cell.
	const int32 NumCoarsenings = FMath::Clamp(FMath::FloorToInt32(FMath::Log2(SolverCoarsestCellFraction * MeanWidth / CellSize)), 0, SolverMaxCoarsenings);
	const int32 CoarsestScale = 1 << NumCoarsenings;

	int32 NumX = 0;
	int32 NumY = 0;
	while (true)
	{
		NumX = FMath::DivideAndRoundUp(FMath::CeilToInt32(SizeX / CellSize) + 2 * GridPadding, CoarsestScale) * CoarsestScale + 1;
		NumY = FMath::DivideAndRoundUp(FMath::CeilToInt32(SizeY / CellSize) + 2 * GridPadding, CoarsestScale) * CoarsestScale + 1;
		if (static_cast<int64>(NumX) * NumY <= GridMaxNodes)
		{
			break;
		}

		CellSize *= 1.1;
	}

	// Center the grid on the border. The padding keeps the rim of the grid outside of the border.
	const double OriginX = 0.5 * (MinX + MaxX) - 0.5 * (NumX - 1) * CellSize;
	const double OriginY = 0.5 * (MinY + MaxY) - 0.5 * (NumY - 1) * CellSize;

	// Solve from the coarsest level to the finest one. Each level starts from the solution of the previous one.
	FSolverLevel Levels[2];
	FSolverLevel* CoarserLevel = nullptr;
	FSolverLevel* FinestLevel = nullptr;
	TArray<uint8> BorderLevels;
	bool bConverged = false;

	for (int32 Coarsening = NumCoarsenings; Coarsening >= 0; --Coarsening)
	{
		const int32 Scale = 1 << Coarsening;
		FSolverLevel& Level = Levels[Coarsening % 2];
		Level.NumX = (NumX - 1) / Scale + 1;
		Level.NumY = (NumY - 1) / Scale + 1;
		Level.CellSize = CellSize * Scale;

		SetupSolverLevel(Level, OriginX, OriginY, Coarsening == 0 ? &BorderLevels : nullptr);

		if (Level.NumInside == 0)
		{
			CoarserLevel = nullptr;
			continue;
		}

		InitializeSolverLevel(Level, OriginX, OriginY, CoarserLevel);
		bConverged = SolveSolverLevel(Level);
		UE_LOGF(LogPCG, Verbose, "Minimal surface of a spline interior: %d x %d grid with %d nodes inside of the border, %ls.", Level.NumX, Level.NumY, Level.NumInside, bConverged ? TEXT("converged") : TEXT("not converged"));
		CoarserLevel = &Level;
		FinestLevel = (Coarsening == 0) ? &Level : nullptr;
	}

	if (!FinestLevel || !bConverged)
	{
		return false;
	}

	const int32 NumNodes = NumX * NumY;

	Grid.OriginX = OriginX;
	Grid.OriginY = OriginY;
	Grid.CellSize = CellSize;
	Grid.InvCellSize = 1.0 / CellSize;
	Grid.NumX = NumX;
	Grid.NumY = NumY;
	Grid.Heights = MoveTemp(FinestLevel->Heights);

	// How many nodes away from the border every node is, on both sides.
	TArray<uint8> OutsideRings;
	OutsideRings.Init(UnsetLevel, NumNodes);
	for (int32 Node = 0; Node < NumNodes; ++Node)
	{
		if (EnumHasAnyFlags(FinestLevel->NodeFlags[Node], ENodeFlags::Inside))
		{
			OutsideRings[Node] = 0;
		}
	}

	const int32 MaxCorrectionLevel = GridBlendEndLevel + InterpolationReach;
	const int32 MaxCorrectionRing = CorrectionFadeEndRing + InterpolationReach;
	SpreadLevels(BorderLevels, NumX, NumY, MaxCorrectionLevel);
	SpreadLevels(OutsideRings, NumX, NumY, MaxCorrectionRing);

	// Near the border, the surface is mean value coordinates plus a correction, which is the smooth distance to the border times a slope.
	// At the nodes, the slope is the difference between the solved height and mean value coordinates, divided by the distance.
	Grid.CorrectionSlopes.SetNumZeroed(NumNodes);

	TArray<double> MeanValueHeights;
	TArray<double> SmoothDistances;
	TArray<bool> NodesWithSlope;
	MeanValueHeights.SetNumZeroed(NumNodes);
	SmoothDistances.SetNumZeroed(NumNodes);
	NodesWithSlope.SetNumZeroed(NumNodes);

	const double MaxDistance = MaxCorrectionDistanceCells * CellSize;
	int32 NumNodesWithSlope = 0;

	// The heights are only interpolated up to two rings outside of the border, further nodes only need a slope.
	TArray<int32> MeanValueNodes;
	TArray<int32> CorrectionNodes;
	for (int32 Node = 0; Node < NumNodes; ++Node)
	{
		const bool bInside = EnumHasAnyFlags(FinestLevel->NodeFlags[Node], ENodeFlags::Inside);
		if (bInside ? (BorderLevels[Node] != UnsetLevel) : (OutsideRings[Node] != UnsetLevel))
		{
			CorrectionNodes.Add(Node);

			if (bInside || OutsideRings[Node] <= 2)
			{
				MeanValueNodes.Add(Node);
			}
		}
	}

	ParallelFor(TEXT("PCGSplineInteriorSurface.SolveMinimalSurface"), MeanValueNodes.Num(), GridMinNodesPerBatch, [this, &MeanValueNodes, &MeanValueHeights, &SmoothDistances, OriginX, OriginY, CellSize, NumX, MaxDistance](int32 Index)
	{
		const int32 Node = MeanValueNodes[Index];
		MeanValueHeights[Node] = GetMeanValueHeight(OriginX + (Node % NumX) * CellSize, OriginY + (Node / NumX) * CellSize, &SmoothDistances[Node]);
		SmoothDistances[Node] = FMath::Clamp(SmoothDistances[Node], -MaxDistance, MaxDistance);
	});

	TArray<int32> NodesToFill;
	for (int32 Node : CorrectionNodes)
	{
		if (EnumHasAnyFlags(FinestLevel->NodeFlags[Node], ENodeFlags::Inside) && SmoothDistances[Node] >= MinSlopeDistanceFraction * CellSize)
		{
			Grid.CorrectionSlopes[Node] = (Grid.Heights[Node] - MeanValueHeights[Node]) / SmoothDistances[Node];
			NodesWithSlope[Node] = true;
			++NumNodesWithSlope;
		}
		else
		{
			NodesToFill.Add(Node);
		}
	}

	// The other nodes take the average slope of their neighbors, starting with the ones next to nodes which have a slope.
	TArray<int32> FilledNodes;
	TArray<double> FilledSlopes;
	while (!NodesToFill.IsEmpty())
	{
		FilledNodes.Reset();
		FilledSlopes.Reset();
		int32 NumRemaining = 0;

		for (int32 FillIndex = 0; FillIndex < NodesToFill.Num(); ++FillIndex)
		{
			const int32 Node = NodesToFill[FillIndex];
			const int32 X = Node % NumX;
			const int32 Y = Node / NumX;

			double SumSlopes = 0.0;
			int32 NumSlopes = 0;
			for (int32 NeighborY = FMath::Max(Y - 1, 0); NeighborY <= FMath::Min(Y + 1, NumY - 1); ++NeighborY)
			{
				for (int32 NeighborX = FMath::Max(X - 1, 0); NeighborX <= FMath::Min(X + 1, NumX - 1); ++NeighborX)
				{
					if (NodesWithSlope[NeighborY * NumX + NeighborX])
					{
						SumSlopes += Grid.CorrectionSlopes[NeighborY * NumX + NeighborX];
						++NumSlopes;
					}
				}
			}

			if (NumSlopes > 0)
			{
				FilledNodes.Add(Node);
				FilledSlopes.Add(SumSlopes / NumSlopes);
			}
			else
			{
				NodesToFill[NumRemaining++] = Node;
			}
		}

		// Nothing left to spread from.
		if (FilledNodes.IsEmpty())
		{
			break;
		}

		// Apply after the pass, so that the slopes filled in a pass do not depend on the order the nodes are visited in.
		for (int32 FilledIndex = 0; FilledIndex < FilledNodes.Num(); ++FilledIndex)
		{
			Grid.CorrectionSlopes[FilledNodes[FilledIndex]] = FilledSlopes[FilledIndex];
			NodesWithSlope[FilledNodes[FilledIndex]] = true;
		}

		NodesToFill.SetNum(NumRemaining, EAllowShrinking::No);
	}

	Grid.GridWeights.SetNumUninitialized(NumNodes);
	Grid.CorrectionWeights.SetNumUninitialized(NumNodes);
	for (int32 Node = 0; Node < NumNodes; ++Node)
	{
		const bool bInside = EnumHasAnyFlags(FinestLevel->NodeFlags[Node], ENodeFlags::Inside);

		// Where the slope was taken from neighbors, and just outside of the border, the height becomes mean value coordinates plus the correction.
		// The interpolated heights and the correction then agree at every node.
		if (bInside ? (BorderLevels[Node] != UnsetLevel && SmoothDistances[Node] < MinSlopeDistanceFraction * CellSize) : (OutsideRings[Node] <= 2))
		{
			Grid.Heights[Node] = MeanValueHeights[Node] + SmoothDistances[Node] * Grid.CorrectionSlopes[Node];
		}

		const double GridAlpha = bInside ? FMath::Clamp(static_cast<double>(FMath::Min<int32>(BorderLevels[Node], GridBlendEndLevel) - GridBlendStartLevel) / (GridBlendEndLevel - GridBlendStartLevel), 0.0, 1.0) : 0.0;
		const double FadeAlpha = bInside ? 0.0 : FMath::Clamp(static_cast<double>(FMath::Min<int32>(OutsideRings[Node], CorrectionFadeEndRing) - CorrectionFadeStartRing) / (CorrectionFadeEndRing - CorrectionFadeStartRing), 0.0, 1.0);
		Grid.GridWeights[Node] = static_cast<float>(GridAlpha * GridAlpha * (3.0 - 2.0 * GridAlpha));
		Grid.CorrectionWeights[Node] = static_cast<float>(1.0 - FadeAlpha * FadeAlpha * (3.0 - 2.0 * FadeAlpha));
	}

	// A location is interpolated from the four by four nodes around its cell. Cells for which these all have the same weights take a shortcut.
	Grid.CellModes.Init(ECellMode::MeanValue, (NumX - 1) * (NumY - 1));
	for (int32 CellY = 1; CellY < NumY - 2; ++CellY)
	{
		for (int32 CellX = 1; CellX < NumX - 2; ++CellX)
		{
			float MinGridWeight = 1.0f;
			float MaxCorrectionWeight = 0.0f;
			for (int32 Y = CellY - 1; Y <= CellY + 2; ++Y)
			{
				for (int32 X = CellX - 1; X <= CellX + 2; ++X)
				{
					MinGridWeight = FMath::Min(MinGridWeight, Grid.GridWeights[Y * NumX + X]);
					MaxCorrectionWeight = FMath::Max(MaxCorrectionWeight, Grid.CorrectionWeights[Y * NumX + X]);
				}
			}

			if (MinGridWeight >= 1.0f)
			{
				Grid.CellModes[CellY * (NumX - 1) + CellX] = ECellMode::Grid;
			}
			else if (MaxCorrectionWeight > 0.0f)
			{
				Grid.CellModes[CellY * (NumX - 1) + CellX] = ECellMode::Correction;
			}
		}
	}

	// Without any node far enough from the border to have a correction slope, the grid is too coarse for the border and the surface would only be mean value coordinates.
	return NumNodesWithSlope > 0;
}

double FPCGSplineInteriorSurface::FState::GetMinimalSurfaceHeight(double LocationX, double LocationY) const
{
	using namespace PCGSplineInteriorSurface;

	const double GridX = (LocationX - Grid.OriginX) * Grid.InvCellSize;
	const double GridY = (LocationY - Grid.OriginY) * Grid.InvCellSize;

	// Also rejects locations which are not finite.
	if (!(GridX >= 1.0 && GridY >= 1.0 && GridX < Grid.NumX - 2 && GridY < Grid.NumY - 2))
	{
		return GetMeanValueHeight(LocationX, LocationY);
	}

	const int32 CellX = static_cast<int32>(GridX);
	const int32 CellY = static_cast<int32>(GridY);
	const ECellMode CellMode = Grid.CellModes[CellY * (Grid.NumX - 1) + CellX];
	if (CellMode == ECellMode::MeanValue)
	{
		return GetMeanValueHeight(LocationX, LocationY);
	}

	const int32 FirstNode = (CellY - 1) * Grid.NumX + CellX - 1;

	double WeightsX[4];
	double WeightsY[4];
	GetInterpolationWeights(GridX - CellX, WeightsX);
	GetInterpolationWeights(GridY - CellY, WeightsY);

	// A minimal surface never leaves the height range of its border. Interpolating between nodes can overshoot it slightly next to a very steep border.
	if (CellMode == ECellMode::Grid)
	{
		return FMath::Clamp(InterpolateNodes(Grid.Heights, FirstNode, Grid.NumX, WeightsX, WeightsY), MinHeight, MaxHeight);
	}

	// Mean value coordinates follow the border exactly, and the correction vanishes on the border along with the smooth distance.
	double SmoothDistance = 0.0;
	const double MeanValueHeight = GetMeanValueHeight(LocationX, LocationY, &SmoothDistance);
	SmoothDistance = FMath::Clamp(SmoothDistance, -MaxCorrectionDistanceCells * Grid.CellSize, MaxCorrectionDistanceCells * Grid.CellSize);

	const double GridHeight = InterpolateNodes(Grid.Heights, FirstNode, Grid.NumX, WeightsX, WeightsY);
	const double CorrectionSlope = InterpolateNodes(Grid.CorrectionSlopes, FirstNode, Grid.NumX, WeightsX, WeightsY);

	GetSmoothingWeights(GridX - CellX, WeightsX);
	GetSmoothingWeights(GridY - CellY, WeightsY);
	double CorrectionWeight = InterpolateNodes(Grid.CorrectionWeights, FirstNode, Grid.NumX, WeightsX, WeightsY);
	const double GridWeight = InterpolateNodes(Grid.GridWeights, FirstNode, Grid.NumX, WeightsX, WeightsY);

	// Outside of the border, fade the correction out. The fade starts with no slope, so the surface keeps its slope across the border.
	if (SmoothDistance < 0.0)
	{
		// Number of cells of smooth distance over which the correction fades out.
		constexpr double CorrectionFadeCells = 2.0;
		const double Fade = FMath::Clamp(1.0 + SmoothDistance / (CorrectionFadeCells * Grid.CellSize), 0.0, 1.0);
		CorrectionWeight *= Fade * Fade * (3.0 - 2.0 * Fade);
	}

	const double CorrectedHeight = MeanValueHeight + CorrectionWeight * SmoothDistance * CorrectionSlope;
	const double Height = CorrectedHeight + GridWeight * (GridHeight - CorrectedHeight);

	// The height range only applies inside of the border. Outside, the surface is an extension which follows the slope of the border.
	return (SmoothDistance > 0.0) ? FMath::Clamp(Height, MinHeight, MaxHeight) : Height;
}

void FPCGSplineInteriorSurface::Initialize(TConstArrayView<FVector> InBorderPoints, EPCGSplineInteriorSurfaceProjectionMethod InMethod)
{
	TSharedPtr<FState> NewState = MakeShared<FState>();
	NewState->Method = InMethod;

	if (InMethod == EPCGSplineInteriorSurfaceProjectionMethod::InverseDistanceWeighting)
	{
		NewState->BorderPoints = InBorderPoints;
	}
	else
	{
		NewState->BuildPolygon(InBorderPoints);

		if (InMethod == EPCGSplineInteriorSurfaceProjectionMethod::MinimalSurface && !NewState->SolveMinimalSurface())
		{
			NewState->Method = EPCGSplineInteriorSurfaceProjectionMethod::MeanValueCoordinates;
			NewState->Grid = PCGSplineInteriorSurface::FHeightGrid();
		}
	}

	State = MoveTemp(NewState);
}

FVector::FReal FPCGSplineInteriorSurface::GetHeight(const FVector& InLocation) const
{
	check(State.IsValid());

	if (State->Method == EPCGSplineInteriorSurfaceProjectionMethod::InverseDistanceWeighting)
	{
		return State->GetInverseDistanceWeightedHeight(InLocation);
	}

	return State->LimitHeight((State->Method == EPCGSplineInteriorSurfaceProjectionMethod::MinimalSurface) ? State->GetMinimalSurfaceHeight(InLocation.X, InLocation.Y) : State->GetMeanValueHeight(InLocation.X, InLocation.Y));
}

EPCGSplineInteriorSurfaceProjectionMethod FPCGSplineInteriorSurface::GetMethod() const
{
	check(State.IsValid());
	return State->Method;
}
