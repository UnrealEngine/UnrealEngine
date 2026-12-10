// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Generators/LoftGenerator.h"

#include "BoxTypes.h"
#include "CompGeom/PolygonTriangulation.h"
#include "Curve/CurveUtil.h"
#include "FrameTypes.h"
#include "MathUtil.h"
#include "VectorUtil.h"

using namespace UE::Geometry;

namespace UE::Geometry::LoftGeneratorLocals
{
	/** Parameter one past the end of segment SegmentIdx. The closing segment of a closed curve ends at 1. */
	static double GetSegmentEndParameter(TConstArrayView<double> CurveParameters, int32 SegmentIdx)
	{
		return CurveParameters.IsValidIndex(SegmentIdx + 1) ? CurveParameters[SegmentIdx + 1] : 1.0;
	}

	/**
	 * Arclength along a sequence of points, scaled to run from 0 to 1. 
	 * Note: Indices wrap if NumValues > Points.Num(). Falls back to even spacing if arclength is ~0.
	 */
	static void ComputeNormalizedArcLengths(TConstArrayView<FVector3d> Points, int32 NumValues, TArray<float>& OutArcLengths)
	{
		// Running the total up in double keeps the error out of the stored values, however many points there are
		double RunningArcLength = 0;
		OutArcLengths.Reset(NumValues);
		OutArcLengths.Add(0);
		for (int32 ValueIdx = 1; ValueIdx < NumValues; ++ValueIdx)
		{
			const FVector3d& Previous = Points[(ValueIdx - 1) % Points.Num()];
			const FVector3d& Current = Points[ValueIdx % Points.Num()];
			RunningArcLength += Distance(Previous, Current);
			OutArcLengths.Add((float)RunningArcLength);
		}

		const float EvenSpacing = 1.0f / (float)FMath::Max(NumValues - 1, 1);
		for (int32 ValueIdx = 0; ValueIdx < NumValues; ++ValueIdx)
		{
			OutArcLengths[ValueIdx] = (RunningArcLength > FMathd::ZeroTolerance)
				? (float)(OutArcLengths[ValueIdx] / RunningArcLength)
				: (float)ValueIdx * EvenSpacing;
		}
	}

	/** Reversed so that a texture lands the same way round on a loft as it does on a swept surface */
	static void ReverseTexCoords(TArray<float>& TexCoord)
	{
		for (float& Value : TexCoord)
		{
			Value = 1.0f - Value;
		}
	}

	/** Compute consistent U coordinate across curves, as an averaged arclength */
	static void ComputeCurveTexCoord(const TArray<TArray<FVector3d>>& Curves, int32 NumTexCoords, TArray<float>& OutTexCoord)
	{
		OutTexCoord.Init(0, NumTexCoords);
		TArray<float> CurveArcLengths;
		for (const TArray<FVector3d>& Curve : Curves)
		{
			ComputeNormalizedArcLengths(Curve, NumTexCoords, CurveArcLengths);
			for (int32 TexCoordIdx = 0; TexCoordIdx < NumTexCoords; ++TexCoordIdx)
			{
				OutTexCoord[TexCoordIdx] += CurveArcLengths[TexCoordIdx] / (float)Curves.Num();
			}
		}
		ReverseTexCoords(OutTexCoord);
	}

	/** V along the loft, following centroid-to-centroid distance, so evenly spaced curves get evenly spaced UVs however their vertices are spread */
	static void ComputeLoftTexCoord(TConstArrayView<FVector3d> Centroids, int32 NumTexCoords, TArray<float>& OutTexCoord)
	{
		ComputeNormalizedArcLengths(Centroids, NumTexCoords, OutTexCoord);
		ReverseTexCoords(OutTexCoord);
	}

	/** Take up a supplied coordinate array, which is left empty to have the coordinates worked out instead */
	static bool UseSuppliedTexCoord(const TArray<float>& Supplied, int32 Num, TArray<float>& OutTexCoord)
	{
		if (Supplied.IsEmpty())
		{
			return false;
		}
		if (!ensureMsgf(Supplied.Num() == Num, TEXT("FLoftGenerator was given %d texture coordinates where it needs %d; working them out instead"),
			Supplied.Num(), Num))
		{
			return false;
		}
		OutTexCoord = Supplied;
		return true;
	}
}

int32 FLoftGenerator::GetNumCurveTexCoords() const
{
	return Curves.IsEmpty() ? 0 : (bLoftCurvesAreClosed ? Curves[0].Num() + 1 : Curves[0].Num());
}

int32 FLoftGenerator::GetNumLoftTexCoords() const
{
	return Curves.IsEmpty() ? 0 : (bLoopAlongLoft ? Curves.Num() + 1 : Curves.Num());
}

void FLoftGenerator::SetTexCoordsFromArcLengths()
{
	using namespace UE::Geometry::LoftGeneratorLocals;

	CurveTexCoord.Reset();
	LoftTexCoord.Reset();
	if (ValidateCurves())
	{
		TArray<FVector3d> Centroids;
		Centroids.Reserve(Curves.Num());
		for (const TArray<FVector3d>& Curve : Curves)
		{
			Centroids.Add(CurveUtil::VertexCentroid<double, FVector3d>(Curve));
		}
		ComputeCurveTexCoord(Curves, GetNumCurveTexCoords(), CurveTexCoord);
		ComputeLoftTexCoord(Centroids, GetNumLoftTexCoords(), LoftTexCoord);
	}
}

void UE::Geometry::BuildCorrespondingCurveParameters(
	TConstArrayView<TArray<double>> CurveParameters,
	double Tolerance,
	TArray<TArray<double>>& OutCorrespondedParameters)
{
	const int32 NumCurves = CurveParameters.Num();
	OutCorrespondedParameters.Reset();
	OutCorrespondedParameters.SetNum(NumCurves);

	int32 TotalNum = 0;
	for (const TArray<double>& Parameters : CurveParameters)
	{
		TotalNum += Parameters.Num();
	}
	if (TotalNum == 0)
	{
		return;
	}

	TArray<TPair<double, int32>> SortedParameters;
	SortedParameters.Reserve(TotalNum);
	for (int32 CurveIdx = 0; CurveIdx < NumCurves; ++CurveIdx)
	{
		OutCorrespondedParameters[CurveIdx].Reserve(TotalNum);
		for (double Parameter : CurveParameters[CurveIdx])
		{
			SortedParameters.Emplace(Parameter, CurveIdx);
		}
	}
	SortedParameters.Sort([](const TPair<double, int32>& A, const TPair<double, int32>& B) { return A.Key < B.Key; });

	// Each curve keeps its own sample if it contributed one to this column, and otherwise gets the average of the samples that did
	TArray<TPair<double, int32>> ColumnSamples;
	ColumnSamples.Reserve(NumCurves);
	auto EmitColumn = [&OutCorrespondedParameters, &ColumnSamples, NumCurves]()
	{
		double Sum = 0;
		for (const TPair<double, int32>& Sample : ColumnSamples)
		{
			Sum += Sample.Key;
		}
		const double Average = Sum / (double)ColumnSamples.Num();
		for (int32 CurveIdx = 0; CurveIdx < NumCurves; ++CurveIdx)
		{
			OutCorrespondedParameters[CurveIdx].Add(Average);
		}
		for (const TPair<double, int32>& Sample : ColumnSamples)
		{
			OutCorrespondedParameters[Sample.Value].Last() = Sample.Key;
		}
		ColumnSamples.Reset();
	};

	// Sharing a column only reconciles curves that sampled the same place differently, so a column takes at most one sample per curve
	Tolerance = FMath::Max(Tolerance, 0.0);
	TArray<int32> CurveColumnIdx;
	CurveColumnIdx.Init(INDEX_NONE, NumCurves);
	int32 ColumnIdx = 0;
	double ColumnStart = SortedParameters[0].Key;
	for (const TPair<double, int32>& Sample : SortedParameters)
	{
		const bool bStartNewColumn = (ColumnSamples.Num() > 0)
			&& (Sample.Key > ColumnStart + Tolerance || CurveColumnIdx[Sample.Value] == ColumnIdx);
		if (bStartNewColumn)
		{
			EmitColumn();
			++ColumnIdx;
			ColumnStart = Sample.Key;
		}
		CurveColumnIdx[Sample.Value] = ColumnIdx;
		ColumnSamples.Add(Sample);
	}
	EmitColumn();
}

void UE::Geometry::ResampleCurveAtParameters(
	TConstArrayView<FVector3d> Curve,
	TConstArrayView<double> CurveParameters,
	TConstArrayView<double> AtParameters,
	bool bCurveIsClosed,
	TArray<FVector3d>& OutCurve)
{
	using namespace UE::Geometry::LoftGeneratorLocals;

	OutCurve.Reset(AtParameters.Num());
	if (Curve.IsEmpty() || CurveParameters.Num() != Curve.Num())
	{
		return;
	}
	if (Curve.Num() == 1)
	{
		OutCurve.Init(Curve[0], AtParameters.Num());
		return;
	}

	const int32 NumSegments = bCurveIsClosed ? Curve.Num() : Curve.Num() - 1;

	// AtParameters is sorted, so the segment search only ever moves forwards
	int32 SegmentIdx = 0;
	for (double Parameter : AtParameters)
	{
		while (SegmentIdx + 1 < NumSegments && Parameter > GetSegmentEndParameter(CurveParameters, SegmentIdx))
		{
			++SegmentIdx;
		}

		const double StartParameter = CurveParameters[SegmentIdx];
		const double EndParameter = GetSegmentEndParameter(CurveParameters, SegmentIdx);
		const double ParameterSpan = EndParameter - StartParameter;
		const double Alpha = (ParameterSpan > 0) ? FMath::Clamp((Parameter - StartParameter) / ParameterSpan, 0.0, 1.0) : 0.0;

		const FVector3d& SegmentStart = Curve[SegmentIdx];
		const FVector3d& SegmentEnd = Curve[(SegmentIdx + 1) % Curve.Num()];
		OutCurve.Add(Lerp(SegmentStart, SegmentEnd, Alpha));
	}
}

bool FLoftGenerator::ValidateCurves() const
{
	// Looping through only two curves would connect the same pair twice, leaving every rung edge with three triangles on it
	const int32 MinCurves = bLoopAlongLoft ? 3 : 2;
	if (Curves.Num() < MinCurves)
	{
		return false;
	}

	const int32 MinCurveVertices = bLoftCurvesAreClosed ? 3 : 2;
	const int32 NumCurveVertices = Curves[0].Num();
	if (NumCurveVertices < MinCurveVertices)
	{
		return false;
	}
	for (const TArray<FVector3d>& Curve : Curves)
	{
		if (Curve.Num() != NumCurveVertices)
		{
			return false;
		}
	}
	return true;
}

FMeshShapeGenerator& FLoftGenerator::Generate()
{
	using namespace UE::Geometry::LoftGeneratorLocals;

	Reset();
	if (!ValidateCurves())
	{
		return *this;
	}

	const int32 NumCurves = Curves.Num();
	const int32 NumCurveVertices = Curves[0].Num();
	const int32 NumColumns = bLoftCurvesAreClosed ? NumCurveVertices : NumCurveVertices - 1;
	const int32 NumLoftSegments = bLoopAlongLoft ? NumCurves : NumCurves - 1;

	// A seam needs one texture coordinate past the last vertex, and one past the last curve, since those repeat the first of each
	const int32 NumCurveTexCoords = GetNumCurveTexCoords();
	const int32 NumLoftTexCoords = GetNumLoftTexCoords();

	// Caps only make sense on the two open ends of a tube
	const bool bCanCap = bLoftCurvesAreClosed && !bLoopAlongLoft;
	ECapType UseCaps[2] =
	{
		bCanCap ? Caps[0] : ECapType::None,
		bCanCap ? Caps[1] : ECapType::None
	};

	// Triangulate up front: a curve the triangulation cannot handle yields fewer triangles than a full fan, and the buffers must fit
	const int32 CapCurveIndices[2] = { 0, NumCurves - 1 };
	TArray<FIndex3i> CapTriangulations[2];
	for (int32 CapIdx = 0; CapIdx < 2; ++CapIdx)
	{
		if (UseCaps[CapIdx] == ECapType::FlatTriangulation)
		{
			PolygonTriangulation::TriangulateSimplePolygon<double>(Curves[CapCurveIndices[CapIdx]], CapTriangulations[CapIdx], false);
			if (CapTriangulations[CapIdx].IsEmpty())
			{
				UseCaps[CapIdx] = ECapType::None;
			}
		}
	}

	int32 NumVertices = NumCurves * NumCurveVertices;
	int32 NumTriangles = NumLoftSegments * NumColumns * 2;
	int32 NumUVs = NumLoftTexCoords * NumCurveTexCoords;
	int32 NumNormals = NumCurves * NumCurveVertices;
	int32 NumPolygons = bPolygroupPerQuad ? NumLoftSegments * NumColumns : 1;

	const int32 NumBodyTriangles = NumTriangles;
	const int32 NumBodyVertices = NumVertices;

	int32 CapVertexStart[2], CapUVStart[2], CapNormalStart[2], CapTriangleStart[2], CapPolygonStart[2];
	for (int32 CapIdx = 0; CapIdx < 2; ++CapIdx)
	{
		CapVertexStart[CapIdx] = NumVertices;
		CapUVStart[CapIdx] = NumUVs;
		CapNormalStart[CapIdx] = NumNormals;
		CapTriangleStart[CapIdx] = NumTriangles;
		CapPolygonStart[CapIdx] = NumPolygons;

		if (UseCaps[CapIdx] == ECapType::FlatTriangulation)
		{
			NumTriangles += CapTriangulations[CapIdx].Num();
			NumUVs += NumCurveVertices;
			NumNormals += NumCurveVertices;
			NumPolygons++;
		}
		else if (UseCaps[CapIdx] == ECapType::FlatMidpointFan)
		{
			NumVertices += 1;
			NumTriangles += NumCurveVertices;
			NumUVs += NumCurveVertices + 1;
			NumNormals += NumCurveVertices + 1;
			NumPolygons++;
		}
	}

	SetBufferSizes(NumVertices, NumTriangles, NumUVs, NumNormals);

	auto VertexIndex = [NumCurveVertices](int32 CurveIdx, int32 ColumnIdx)
	{
		return CurveIdx * NumCurveVertices + (ColumnIdx % NumCurveVertices);
	};
	auto UVIndex = [NumCurveTexCoords](int32 RowIdx, int32 ColumnIdx)
	{
		return RowIdx * NumCurveTexCoords + ColumnIdx;
	};

	// Vertices
	for (int32 CurveIdx = 0; CurveIdx < NumCurves; ++CurveIdx)
	{
		for (int32 ColumnIdx = 0; ColumnIdx < NumCurveVertices; ++ColumnIdx)
		{
			SetVertex(VertexIndex(CurveIdx, ColumnIdx), Curves[CurveIdx][ColumnIdx]);
		}
	}

	// The centroids stand in for a path through the loft, both for the V coordinates and for working out which way the curves wind
	TArray<FVector3d> Centroids;
	Centroids.Reserve(Curves.Num());
	for (const TArray<FVector3d>& Curve : Curves)
	{
		Centroids.Add(CurveUtil::VertexCentroid<double, FVector3d>(Curve));
	}

	// Supplied texture coordinates win; otherwise they follow distance along the curves and between them
	TArray<float> UseCurveTexCoord, UseLoftTexCoord;
	if (UseSuppliedTexCoord(CurveTexCoord, NumCurveTexCoords, UseCurveTexCoord) == false)
	{
		ComputeCurveTexCoord(Curves, NumCurveTexCoords, UseCurveTexCoord);
	}
	if (UseSuppliedTexCoord(LoftTexCoord, NumLoftTexCoords, UseLoftTexCoord) == false)
	{
		ComputeLoftTexCoord(Centroids, NumLoftTexCoords, UseLoftTexCoord);
	}

	for (int32 RowIdx = 0; RowIdx < NumLoftTexCoords; ++RowIdx)
	{
		for (int32 ColumnIdx = 0; ColumnIdx < NumCurveTexCoords; ++ColumnIdx)
		{
			SetUV(UVIndex(RowIdx, ColumnIdx),
				FVector2f(UseCurveTexCoord[ColumnIdx], UseLoftTexCoord[RowIdx]),
				VertexIndex(RowIdx % NumCurves, ColumnIdx));
		}
	}

	// For closed curves, compute plane normals per curve to define a winding consistent w/ loft direction and matching any end caps.
	// Note: Open curves do not have a defined normal and use the winding directly from the curves instead.
	TArray<FVector3d> CurvePlaneNormals, CurvePlanePoints;
	TArray<double> CurveAreas;
	bool bFlipQuads = false;
	if (bLoftCurvesAreClosed)
	{
		CurvePlaneNormals.SetNum(NumCurves);
		CurvePlanePoints.SetNum(NumCurves);
		CurveAreas.SetNum(NumCurves);
		for (int32 CurveIdx = 0; CurveIdx < NumCurves; ++CurveIdx)
		{
			CurveAreas[CurveIdx] = PolygonTriangulation::ComputePolygonPlane<double>(Curves[CurveIdx], CurvePlaneNormals[CurveIdx], CurvePlanePoints[CurveIdx]);
		}

		// Each segment votes on orientation via its local cos(angle) between loft direction (as measured by centroid difference) and curve normal.
		// Votes are weighted by curve area, since a curve enclosing almost none has an almost arbitrary normal, and should not outvote curves that do.
		// (segments with degenerate normals or zero centroid difference do not contribute)
		double WindingAgainstLoft = 0;
		for (int32 SegmentIdx = 0; SegmentIdx < NumLoftSegments; ++SegmentIdx)
		{
			const int32 NextCurveIdx = (SegmentIdx + 1) % NumCurves;
			WindingAgainstLoft += CurveAreas[SegmentIdx] * CurvePlaneNormals[SegmentIdx].Dot(Normalized(Centroids[NextCurveIdx] - Centroids[SegmentIdx]));
		}
		bFlipQuads = WindingAgainstLoft > 0;
	}

	// Build quad strips connecting the curves
	int32 TriangleIdx = 0;
	for (int32 SegmentIdx = 0; SegmentIdx < NumLoftSegments; ++SegmentIdx)
	{
		const int32 CurveA = SegmentIdx;
		const int32 CurveB = (SegmentIdx + 1) % NumCurves;
		for (int32 ColumnIdx = 0; ColumnIdx < NumColumns; ++ColumnIdx)
		{
			const int32 V00 = VertexIndex(CurveA, ColumnIdx);
			const int32 V10 = VertexIndex(CurveA, ColumnIdx + 1);
			const int32 V01 = VertexIndex(CurveB, ColumnIdx);
			const int32 V11 = VertexIndex(CurveB, ColumnIdx + 1);

			const int32 UV00 = UVIndex(SegmentIdx, ColumnIdx);
			const int32 UV10 = UVIndex(SegmentIdx, ColumnIdx + 1);
			const int32 UV01 = UVIndex(SegmentIdx + 1, ColumnIdx);
			const int32 UV11 = UVIndex(SegmentIdx + 1, ColumnIdx + 1);

			const int32 PolygonID = bPolygroupPerQuad ? (SegmentIdx * NumColumns + ColumnIdx) : 0;

			SetTriangle(TriangleIdx, V10, V00, V11, bFlipQuads);
			SetTriangleUVs(TriangleIdx, UV10, UV00, UV11, bFlipQuads);
			SetTriangleNormals(TriangleIdx, V10, V00, V11, bFlipQuads);
			SetTrianglePolygon(TriangleIdx, PolygonID);
			++TriangleIdx;

			SetTriangle(TriangleIdx, V00, V01, V11, bFlipQuads);
			SetTriangleUVs(TriangleIdx, UV00, UV01, UV11, bFlipQuads);
			SetTriangleNormals(TriangleIdx, V00, V01, V11, bFlipQuads);
			SetTrianglePolygon(TriangleIdx, PolygonID);
			++TriangleIdx;
		}
	}

	// Compute area-weighted smooth normals along the loft. The stored triangles are read back so that any flip applies.
	TArray<FVector3d> VertexNormalSums;
	VertexNormalSums.Init(FVector3d::Zero(), NumBodyVertices);
	for (int32 BodyTriIdx = 0; BodyTriIdx < NumBodyTriangles; ++BodyTriIdx)
	{
		const FIndex3i& Triangle = Triangles[BodyTriIdx];
		const FVector3d& A = Vertices[Triangle.A];
		const FVector3d& B = Vertices[Triangle.B];
		const FVector3d& C = Vertices[Triangle.C];
		// Note: VectorUtil::NormalDirection is unnormalized, so naturally area-weighted
		const FVector3d TriangleNormal = VectorUtil::NormalDirection(A, B, C);
		VertexNormalSums[Triangle.A] += TriangleNormal;
		VertexNormalSums[Triangle.B] += TriangleNormal;
		VertexNormalSums[Triangle.C] += TriangleNormal;
	}
	for (int32 VertexIdx = 0; VertexIdx < NumBodyVertices; ++VertexIdx)
	{
		SetNormal(VertexIdx, (FVector3f)Normalized(VertexNormalSums[VertexIdx]), VertexIdx);
	}

	// Caps
	FVector3d CapOutwardDirections[2] = { FVector3d::Zero(), FVector3d::Zero() };
	if (bCanCap)
	{
		// Face caps away from loft direction, regardless of curve winding
		CapOutwardDirections[0] = Centroids[0] - Centroids[1];
		CapOutwardDirections[1] = Centroids[NumCurves - 1] - Centroids[NumCurves - 2];
		const bool bFirstHasDirection = CapOutwardDirections[0].Normalize();
		const bool bLastHasDirection = CapOutwardDirections[1].Normalize();
		// For degenerate caps, try to face opposite of the other cap. If both degenerate, just pick -/+ Z
		if (!bFirstHasDirection)
		{
			CapOutwardDirections[0] = bLastHasDirection ? -CapOutwardDirections[1] : -FVector3d::UnitZ();
		}
		if (!bLastHasDirection)
		{
			CapOutwardDirections[1] = bFirstHasDirection ? -CapOutwardDirections[0] : FVector3d::UnitZ();
		}
	}

	for (int32 CapIdx = 0; CapIdx < 2; ++CapIdx)
	{
		if (UseCaps[CapIdx] == ECapType::None)
		{
			continue;
		}

		const int32 CapCurveIdx = CapCurveIndices[CapIdx];

		FVector3d PlaneNormal = CurvePlaneNormals[CapCurveIdx];
		const FVector3d& PlanePoint = CurvePlanePoints[CapCurveIdx];

		const FVector3d& OutwardDirection = CapOutwardDirections[CapIdx];

		// A curve with no enclosed area has no plane of its own to work from
		if (!PlaneNormal.Normalize())
		{
			PlaneNormal = OutwardDirection;
		}
		const FVector3d CapNormal = (PlaneNormal.Dot(OutwardDirection) < 0) ? -PlaneNormal : PlaneNormal;

		// Cap corners are numbered alongside the curve's vertices, with a fan's midpoint one past the end
		const bool bFanFromMidpoint = (UseCaps[CapIdx] == ECapType::FlatMidpointFan);
		const int32 NumCapCorners = bFanFromMidpoint ? NumCurveVertices + 1 : NumCurveVertices;
		const int32 MidpointVertexIdx = CapVertexStart[CapIdx];
		auto CapVertex = [&VertexIndex, CapCurveIdx, NumCurveVertices, MidpointVertexIdx](int32 CornerIdx)
		{
			return (CornerIdx < NumCurveVertices) ? VertexIndex(CapCurveIdx, CornerIdx) : MidpointVertexIdx;
		};

		// Cap UVs are the curve projected onto its own plane, so gather them first and fit them to the unit square once the extent is known
		const FFrame3d CapFrame(PlanePoint, CapNormal);
		const FVector3f CapNormalf = (FVector3f)(bReverseOrientation ? -CapNormal : CapNormal);
		// Note we init to the first UV instead of Empty() to avoid a spurious C4756 compiler warning on msvc arm64 about MaxDim() overflowing in the (already guarded-against) zero-cap-corner case
		FAxisAlignedBox2d PlaneBounds = FAxisAlignedBox2d(CapFrame.ToPlaneUV(Vertices[CapVertex(0)], 2), 0.);
		for (int32 CornerIdx = 0; CornerIdx < NumCapCorners; ++CornerIdx)
		{
			if (CornerIdx == NumCurveVertices)
			{
				SetVertex(MidpointVertexIdx, Centroids[CapCurveIdx]);
			}
			const int32 CapVertexIdx = CapVertex(CornerIdx);
			const FVector2d PlaneUV = CapFrame.ToPlaneUV(Vertices[CapVertexIdx], 2);
			PlaneBounds.Contain(PlaneUV);
			SetUV(CapUVStart[CapIdx] + CornerIdx, (FVector2f)(PlaneUV), CapVertexIdx);
			SetNormal(CapNormalStart[CapIdx] + CornerIdx, CapNormalf, CapVertexIdx);
		}
		const FVector2f PlaneMin(PlaneBounds.Min);
		const float PlaneScale = (float)(1.0 / FMath::Max(PlaneBounds.MaxDim(), FMathd::ZeroTolerance));
		for (int32 CornerIdx = 0; CornerIdx < NumCapCorners; ++CornerIdx)
		{
			FVector2f& CapUV = UVs[CapUVStart[CapIdx] + CornerIdx];
			CapUV = (CapUV - PlaneMin) * PlaneScale;
		}

		bool bFlipCap;
		if (bFanFromMidpoint)
		{
			CapTriangulations[CapIdx].Reserve(NumCurveVertices);
			for (int32 CornerIdx = 0; CornerIdx < NumCurveVertices; ++CornerIdx)
			{
				CapTriangulations[CapIdx].Emplace(CornerIdx, NumCurveVertices, (CornerIdx + 1) % NumCurveVertices);
			}
			// The fan runs backwards along the curve, so it faces the opposite way to a triangulation before flipping
			bFlipCap = PlaneNormal.Dot(CapNormal) > 0;
		}
		else
		{
			// The triangulation follows the curve's winding, so flip it if the cap faces the other way
			bFlipCap = PlaneNormal.Dot(CapNormal) < 0;
		}

		int32 CapTriangleIdx = CapTriangleStart[CapIdx];
		for (const FIndex3i& Corners : CapTriangulations[CapIdx])
		{
			SetTriangle(CapTriangleIdx, CapVertex(Corners.A), CapVertex(Corners.B), CapVertex(Corners.C), bFlipCap);
			SetTriangleUVs(CapTriangleIdx, CapUVStart[CapIdx] + Corners.A, CapUVStart[CapIdx] + Corners.B, CapUVStart[CapIdx] + Corners.C, bFlipCap);
			SetTriangleNormals(CapTriangleIdx, CapNormalStart[CapIdx] + Corners.A, CapNormalStart[CapIdx] + Corners.B, CapNormalStart[CapIdx] + Corners.C, bFlipCap);
			SetTrianglePolygon(CapTriangleIdx, CapPolygonStart[CapIdx]);
			++CapTriangleIdx;
		}
	}

	return *this;
}
