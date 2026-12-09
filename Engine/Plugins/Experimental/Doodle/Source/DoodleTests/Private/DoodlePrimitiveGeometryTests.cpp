// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Accumulate.h"
#include "Algo/AllOf.h"
#include "Algo/Reverse.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Curve/GeneralPolygon2.h"
#include "DoodlePrimitiveTestUtils.h"
#include "DoodleScene.h"
#include "DoodleSceneFunctions.h"
#include "Geometry/DoodleGeo.h"
#include "Geometry/DoodleGeoArrow.h"
#include "Geometry/DoodleGeoEllipse.h"
#include "Geometry/DoodleGeoFreeLine.h"
#include "Geometry/DoodleGeoLasso.h"
#include "Geometry/DoodleGeoLine.h"
#include "Geometry/DoodleGeoRectangle.h"
#include "Geometry/DoodleGeoScene.h"
#include "Geometry/DoodleGeoTriangle.h"
#include "Math/Box2D.h"
#include "Math/Color.h"
#include "Math/RandomStream.h"
#include "Math/TransformCalculus2D.h"
#include "Math/Vector2D.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Primitives/DoodleArrow.h"
#include "Primitives/DoodleBrushStyle.h"
#include "Primitives/DoodleEllipse.h"
#include "Primitives/DoodleFreeLine.h"
#include "Primitives/DoodleLasso.h"
#include "Primitives/DoodleLine.h"
#include "Primitives/DoodlePrimitive.h"
#include "Primitives/DoodleRectangle.h"
#include "Primitives/DoodleTriangle.h"
#include <limits>

namespace UE::Doodle
{
namespace Tests
{
namespace Private
{
namespace
{

FString ToString(const FGeometryOptions& InOptions)
{
	return FString::Printf(TEXT("bPreview=%s"), *LexToString(InOptions.bPreview));
}

FString FormatString(const TCHAR* InLabel, const TCHAR* InWhat, const FString& InOptions)
{
	return *FString::Printf(TEXT("%s: %s. %s"), InLabel, InWhat, *InOptions);
}

void ForEachGeometryOption(TFunctionRef<void(const FGeometryOptions&)> InFunc)
{
	FGeometryOptions Options;

	Options.bPreview = false;
	InFunc(Options);

	Options.bPreview = true;
	InFunc(Options);
}

/** Builds the geometry of every given primitive and returns the size of what got built */
template<typename InPrimitivesType>
FGeometrySize BuildGeometrySize(const InPrimitivesType& InPrimitives, const FGeometryOptions& InOptions)
{
	FGeometrySize BuiltSize;

	auto AddVertex = [&BuiltSize](FVector2f)->int32
		{
			return BuiltSize.VertexCount++;
		};
	auto SetVertexGroup = [](EVertexGroup)
		{
		};
	auto AddTriangle = [&BuiltSize](int32, int32, int32)
		{
			++BuiltSize.TriangleCount;
		};

	const FGeometryBuilder GeometryBuilder{
		.AddVertex = AddVertex,
		.SetVertexGroup = SetVertexGroup,
		.AddTriangle = AddTriangle,
	};

	for (int32 Index = 0; Index < InPrimitives.Num(); ++Index)
	{
		BuildGeometry(GeometryBuilder, InPrimitives, Index, InOptions);
	}

	return BuiltSize;
}

template<typename InPrimitivesType>
bool TestGeometry(TNotNull<FAutomationTestBase*> InTest, const InPrimitivesType& InPrimitives, const TCHAR* InLabel, const FGeometryOptions& InOptions)
{
	const FGeometrySize EstimatedSize = GetGeometrySize(InPrimitives, InOptions);
	const FGeometrySize ActualSize = BuildGeometrySize(InPrimitives, InOptions);

	const FString OptionsStr = ToString(InOptions);

	bool bResult = true;

	switch (EstimatedSize.Bound)
	{
	case EGeometrySizeBound::UpperBound:
		bResult &= InTest->TestLessEqual(*FormatString(InLabel, TEXT("Built vertices fit in the GetGeometrySize vertex count"), OptionsStr), ActualSize.VertexCount, EstimatedSize.VertexCount);
		bResult &= InTest->TestLessEqual(*FormatString(InLabel, TEXT("Built triangles fit in the GetGeometrySize triangle count"), OptionsStr), ActualSize.TriangleCount, EstimatedSize.TriangleCount);
		break;

	case EGeometrySizeBound::Exact:
		bResult &= InTest->TestEqual(FormatString(InLabel, TEXT("GetGeometrySize vertex count matches built vertices"), OptionsStr), EstimatedSize.VertexCount, ActualSize.VertexCount);
		bResult &= InTest->TestEqual(FormatString(InLabel, TEXT("GetGeometrySize triangle count matches built triangles"), OptionsStr), EstimatedSize.TriangleCount, ActualSize.TriangleCount);
		break;

	default:
		break;
	}

	bResult &= InTest->TestGreaterThan(*FormatString(InLabel, TEXT("Built vertex count"), OptionsStr), ActualSize.VertexCount, 0);
	bResult &= InTest->TestGreaterThan(*FormatString(InLabel, TEXT("Built triangle count"), OptionsStr), ActualSize.TriangleCount, 0);
	return bResult;
}

/** Tests that the built geometry covers the ideal area: the union of each segment's disk hull */
bool TestIdealCoverage(TNotNull<FAutomationTestBase*> InTest, const FBuiltGeometry& InBuilt, TConstArrayView<FVector2f> InPoints, TConstArrayView<float> InRadii, const TCHAR* InLabel, const FString& InOptions)
{
	const TArray<Geometry::FGeneralPolygon2d> Ideal = MakeIdealStrokePolygons(InPoints, InRadii);
	const TArray<Geometry::FGeneralPolygon2d> Built = GetCoveredPolygons(InBuilt);

	// The two only differ by the slivers between the built arcs and true circles
	const double Tolerance = GetArcSliverTolerance(InRadii);

	bool bResult = true;

	// A failed union comes back empty, and empty matches empty
	bResult &= InTest->TestFalse(*FormatString(InLabel, TEXT("Ideal area is empty"), InOptions), Ideal.IsEmpty());
	bResult &= InTest->TestFalse(*FormatString(InLabel, TEXT("Covered area is empty"), InOptions), Built.IsEmpty());

	bResult &= InTest->TestLessEqual(*FormatString(InLabel, TEXT("Thickness of the ideal area left uncovered"), InOptions), GetDifferenceThickness(Ideal, Built), Tolerance);
	bResult &= InTest->TestLessEqual(*FormatString(InLabel, TEXT("Thickness of what is covered outside the ideal area"), InOptions), GetDifferenceThickness(Built, Ideal), Tolerance);
	return bResult;
}

/** A stroke and its width at each of its points */
struct FTestStroke
{
	const TCHAR* Name = TEXT("");
	TArray<FVector2f> Points;
	TArray<float> Widths;

	/** A point only a lasso's fill covers */
	TOptional<FVector2f> Inside;
};

/** Returns the widest of the widths */
float GetMaxWidth(TConstArrayView<float> InWidths)
{
	float MaxWidth = 0.f;
	for (const float Width : InWidths)
	{
		MaxWidth = FMath::Max(MaxWidth, Width);
	}
	return MaxWidth;
}

/** Returns the multiple of the brush size each of the widths is */
TArray<float> ToStrokeScales(TConstArrayView<float> InWidths, float InBrushSize)
{
	TArray<float> StrokeScales;
	StrokeScales.Reserve(InWidths.Num());
	for (const float Width : InWidths)
	{
		StrokeScales.Add(Width / InBrushSize);
	}
	return StrokeScales;
}

/** Returns half of each of the widths */
TArray<float> ToRadii(TConstArrayView<float> InWidths)
{
	TArray<float> Radii;
	Radii.Reserve(InWidths.Num());
	for (const float Width : InWidths)
	{
		Radii.Add(Width * 0.5f);
	}
	return Radii;
}

/** Tests that primitives with an unusable stroke scale build as if at their brush size */
template<typename InPrimitivesType>
bool TestUnusableStrokeScale(TNotNull<FAutomationTestBase*> InTest, const InPrimitivesType& InUnusable, const InPrimitivesType& InBrushSize, const FString& InLabel)
{
	bool bResult = true;
	ForEachGeometryOption(
		[&bResult, &InUnusable, &InBrushSize, &InLabel, InTest](const FGeometryOptions& InOptions)
		{
			const FBuiltGeometry UnusableBuilt = BuildGeometryData(InUnusable, InOptions);
			const FBuiltGeometry BrushSizeBuilt = BuildGeometryData(InBrushSize, InOptions);

			bResult &= InTest->TestTrue(*FormatString(*InLabel, TEXT("Builds at its brush size"), ToString(InOptions)),
				UnusableBuilt.Vertices == BrushSizeBuilt.Vertices && UnusableBuilt.Indices == BrushSizeBuilt.Indices);
			bResult &= TestGeometry(InTest, InUnusable, *InLabel, InOptions);
		});
	return bResult;
}

/** Returns how many vertices lie in the middle of a triangle edge, away from both of its ends */
int32 CountVerticesOnEdges(const FBuiltGeometry& InBuilt)
{
	constexpr float Tolerance = 1e-3f;
	constexpr float ToleranceSquared = Tolerance * Tolerance;

	TSet<int32> VerticesOnEdges;
	for (int32 TriangleStart = 0; TriangleStart + 2 < InBuilt.Indices.Num(); TriangleStart += 3)
	{
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			const FVector2f EdgeStart = InBuilt.Vertices[InBuilt.Indices[TriangleStart + Corner]];
			const FVector2f EdgeEnd = InBuilt.Vertices[InBuilt.Indices[TriangleStart + (Corner + 1) % 3]];
			const FVector2f Edge = EdgeEnd - EdgeStart;
			const float EdgeLengthSquared = Edge.SizeSquared();
			if (EdgeLengthSquared <= ToleranceSquared)
			{
				continue;
			}

			for (int32 VertexIndex = 0; VertexIndex < InBuilt.Vertices.Num(); ++VertexIndex)
			{
				const FVector2f Vertex = InBuilt.Vertices[VertexIndex];
				const float Along = FVector2f::DotProduct(Vertex - EdgeStart, Edge) / EdgeLengthSquared;
				if (Along <= 0.f || Along >= 1.f)
				{
					continue;
				}

				const bool bOnEdge = FVector2f::DistSquared(Vertex, EdgeStart + Edge * Along) <= ToleranceSquared;
				const bool bAtEnd = FVector2f::DistSquared(Vertex, EdgeStart) <= ToleranceSquared || FVector2f::DistSquared(Vertex, EdgeEnd) <= ToleranceSquared;
				if (bOnEdge && !bAtEnd)
				{
					VerticesOnEdges.Add(VertexIndex);
				}
			}
		}
	}
	return VerticesOnEdges.Num();
}

/** Returns true if one of the segment's disks, widened by the tolerance, covers the point */
bool IsCoveredByStrokeSegment(const FVector2d& InPoint, const FGeometryStrokePoint& InStart, const FGeometryStrokePoint& InEnd, double InTolerance)
{
	// The disk at T along the segment covers the point when A * T^2 - 2 * B * T + C <= 0, as in the geometry shader
	const FVector2d Delta(InEnd.Position - InStart.Position);
	const double StartRadius = InStart.Radius + InTolerance;
	const double DeltaRadius = static_cast<double>(InEnd.Radius) - InStart.Radius;
	const FVector2d Offset = InPoint - FVector2d(InStart.Position);

	const double A = Delta.Dot(Delta) - DeltaRadius * DeltaRadius;
	const double B = Offset.Dot(Delta) + StartRadius * DeltaRadius;
	const double C = Offset.Dot(Offset) - StartRadius * StartRadius;

	const bool bEndCovers = C <= 0.0 || A - 2.0 * B + C <= 0.0;

	// Between the ends, the curve is lowest at T = B / A when it opens upward
	const bool bMiddleCovers = A > 0.0 && B > 0.0 && B < A && C - B * B / A <= 0.0;
	return bEndCovers || bMiddleCovers;
}

/** Gets the ranges of stroke points that a vertex with the given range takes. A list gives the ranges it holds, and a range without points gives none. */
TArray<FGeometryStrokePointRange> GetVertexStrokePointRanges(const FGeometrySceneChunk& InChunk, FGeometryStrokePointRange InRange)
{
	if (!InRange.bIsList)
	{
		return InRange.Count > 0 ? TArray<FGeometryStrokePointRange>{ InRange } : TArray<FGeometryStrokePointRange>();
	}

	if (!InChunk.StrokePointRangeLists.IsValidIndex(static_cast<int32>(InRange.First)))
	{
		return {};
	}

	const FGeometryStrokePointRangeList& List = InChunk.StrokePointRangeLists[static_cast<int32>(InRange.First)];
	const int32 Start = static_cast<int32>(List.Start);
	const int32 Num = static_cast<int32>(List.Num);
	if (Start < 0 || Num < 0 || Start + Num > InChunk.ListedStrokePointRanges.Num())
	{
		return {};
	}
	return TArray<FGeometryStrokePointRange>(TConstArrayView<FGeometryStrokePointRange>(InChunk.ListedStrokePointRanges).Slice(Start, Num));
}

/** Returns true if a disk of the ranges, widened by the tolerance, covers the point. It walks the ranges as the geometry shader does. */
bool IsCoveredByStrokePointRanges(const FVector2d& InPoint, TConstArrayView<FGeometryStrokePoint> InStrokePoints, TConstArrayView<FGeometryStrokePointRange> InRanges, double InTolerance)
{
	for (const FGeometryStrokePointRange& Range : InRanges)
	{
		const int32 First = static_cast<int32>(Range.First);
		const int32 End = First + static_cast<int32>(Range.Count);
		if (Range.Count == 0 || End > InStrokePoints.Num())
		{
			continue;
		}

		// A range of a single point is the disk of that point
		if (Range.Count == 1 && IsCoveredByStrokeSegment(InPoint, InStrokePoints[First], InStrokePoints[First], InTolerance))
		{
			return true;
		}

		for (int32 Index = First; Index + 1 < End; ++Index)
		{
			if (IsCoveredByStrokeSegment(InPoint, InStrokePoints[Index], InStrokePoints[Index + 1], InTolerance))
			{
				return true;
			}
		}
	}
	return false;
}

/** Returns true if one of the ranges holds the segment from the given stroke point to the next. A one-point stroke has a segment from the point to itself. */
bool HasStrokeSegment(TConstArrayView<FGeometryStrokePointRange> InRanges, int32 InSegment, bool bInSinglePoint)
{
	for (const FGeometryStrokePointRange& Range : InRanges)
	{
		const int32 First = static_cast<int32>(Range.First);
		const int32 Last = First + static_cast<int32>(Range.Count) - 1;
		const int32 SegmentEnd = bInSinglePoint ? InSegment : InSegment + 1;
		if (Range.Count > 0 && InSegment >= First && SegmentEnd <= Last)
		{
			return true;
		}
	}
	return false;
}

/**
 * Tests the stroke point ranges of the primitive at the given index. Each stroke vertex has ranges of the primitive's stroke points, and each fill vertex has none.
 * Each corner's ranges cover the whole triangle and hold every segment that can reach it in the geometry shader.
 */
bool TestStrokePointRanges(TNotNull<FAutomationTestBase*> InTest, const FGeometrySceneChunk& InChunk, int32 InPrimitiveIndex, const FString& InLabel)
{
	// Rounding can leave a point of the triangles this far outside the disks
	constexpr double CoverTolerance = 0.02;

	// The geometry shader widens the disks by up to this much to reach a pixel
	constexpr double ReachTolerance = 0.5;

	const TConstArrayView<FGeometryStrokePointRange> Ranges = InChunk.GetPrimitiveVertexStrokePointRanges(InPrimitiveIndex);
	if (!InTest->TestEqual(*FString::Printf(TEXT("%s: Each vertex has a stroke point range"), *InLabel), Ranges.Num(), InChunk.GetPrimitiveVertices(InPrimitiveIndex).Num()))
	{
		return false;
	}

	const int32 VertexStart = InChunk.PrimitiveVertexStarts[InPrimitiveIndex];
	const int32 FillVertexStart = InChunk.PrimitiveFillVertexStarts[InPrimitiveIndex];
	const int32 StrokePointStart = InChunk.PrimitiveStrokePointStarts[InPrimitiveIndex];
	const int32 StrokePointCount = InChunk.GetPrimitiveStrokePoints(InPrimitiveIndex).Num();
	const int32 StrokePointEnd = StrokePointStart + StrokePointCount;

	bool bStrokeRangesInPrimitive = true;
	bool bFillRangesEmpty = true;
	for (int32 Index = 0; Index < Ranges.Num(); ++Index)
	{
		const FGeometryStrokePointRange Range = Ranges[Index];
		if (VertexStart + Index >= FillVertexStart)
		{
			bFillRangesEmpty &= Range.IsEmpty();
			continue;
		}

		const TArray<FGeometryStrokePointRange> VertexRanges = GetVertexStrokePointRanges(InChunk, Range);
		bStrokeRangesInPrimitive &= !VertexRanges.IsEmpty();
		for (const FGeometryStrokePointRange& VertexRange : VertexRanges)
		{
			bStrokeRangesInPrimitive &= !VertexRange.bIsList
				&& VertexRange.Count > 0
				&& VertexRange.Count <= FGeometryStrokePointRange::MaxCount
				&& static_cast<int32>(VertexRange.First) >= StrokePointStart
				&& static_cast<int32>(VertexRange.First + VertexRange.Count) <= StrokePointEnd;
		}
	}

	if (!bStrokeRangesInPrimitive || StrokePointCount == 0)
	{
		InTest->TestTrue(*FString::Printf(TEXT("%s: Each stroke vertex has ranges of the primitive's stroke points"), *InLabel), bStrokeRangesInPrimitive && StrokePointCount > 0);
		return false;
	}

	const bool bSinglePoint = StrokePointCount == 1;
	const int32 SegmentCount = bSinglePoint ? 1 : StrokePointCount - 1;

	int32 UncoveredCount = 0;
	int32 LeftOutSegmentCount = 0;
	TArray<int32> ReachingSegments;
	for (const FGeometryPrimitiveMesh::FTriangle& Triangle : InChunk.GetPrimitiveTriangles(InPrimitiveIndex))
	{
		const bool bFillTriangle = Triangle.A >= FillVertexStart || Triangle.B >= FillVertexStart || Triangle.C >= FillVertexStart;
		if (bFillTriangle)
		{
			continue;
		}

		const FVector2d CornerA(InChunk.Vertices[Triangle.A]);
		const FVector2d CornerB(InChunk.Vertices[Triangle.B]);
		const FVector2d CornerC(InChunk.Vertices[Triangle.C]);
		const FVector2d Center = (CornerA + CornerB + CornerC) / 3.0;

		// The samples are the center, and points just inside the corners and the middles of the edges
		const FVector2d Samples[] =
			{
				Center,
				FMath::Lerp(CornerA, Center, 0.01),
				FMath::Lerp(CornerB, Center, 0.01),
				FMath::Lerp(CornerC, Center, 0.01),
				FMath::Lerp((CornerA + CornerB) * 0.5, Center, 0.01),
				FMath::Lerp((CornerB + CornerC) * 0.5, Center, 0.01),
				FMath::Lerp((CornerC + CornerA) * 0.5, Center, 0.01),
			};

		const TArray<FGeometryStrokePointRange> CornerRanges[] =
			{
				GetVertexStrokePointRanges(InChunk, InChunk.VertexStrokePointRanges[Triangle.A]),
				GetVertexStrokePointRanges(InChunk, InChunk.VertexStrokePointRanges[Triangle.B]),
				GetVertexStrokePointRanges(InChunk, InChunk.VertexStrokePointRanges[Triangle.C]),
			};

		for (const FVector2d& Sample : Samples)
		{
			ReachingSegments.Reset();
			for (int32 Segment = 0; Segment < SegmentCount; ++Segment)
			{
				const FGeometryStrokePoint& Start = InChunk.StrokePoints[StrokePointStart + Segment];
				const FGeometryStrokePoint& End = InChunk.StrokePoints[StrokePointStart + (bSinglePoint ? Segment : Segment + 1)];
				if (IsCoveredByStrokeSegment(Sample, Start, End, ReachTolerance))
				{
					ReachingSegments.Add(StrokePointStart + Segment);
				}
			}

			// The GPU gives the triangle the ranges of any one of its corners
			for (const TArray<FGeometryStrokePointRange>& Corner : CornerRanges)
			{
				UncoveredCount += IsCoveredByStrokePointRanges(Sample, InChunk.StrokePoints, Corner, CoverTolerance) ? 0 : 1;
				for (const int32 Segment : ReachingSegments)
				{
					LeftOutSegmentCount += HasStrokeSegment(Corner, Segment, bSinglePoint) ? 0 : 1;
				}
			}
		}
	}

	// A list goes from its most opaque range to its least, and holds the highest opacity of each range
	bool bListsInOrder = InChunk.ListedStrokePointRangeOpacities.Num() == InChunk.ListedStrokePointRanges.Num();
	for (const FGeometryStrokePointRangeList& List : InChunk.StrokePointRangeLists)
	{
		float PreviousOpacity = TNumericLimits<float>::Max();
		for (int32 Index = static_cast<int32>(List.Start); bListsInOrder && Index < static_cast<int32>(List.Start + List.Num); ++Index)
		{
			const FGeometryStrokePointRange& Range = InChunk.ListedStrokePointRanges[Index];
			float MaxOpacity = 0.f;
			for (int32 PointIndex = static_cast<int32>(Range.First); PointIndex < static_cast<int32>(Range.First + Range.Count); ++PointIndex)
			{
				MaxOpacity = FMath::Max(MaxOpacity, InChunk.StrokePoints[PointIndex].Opacity);
			}
			bListsInOrder &= InChunk.ListedStrokePointRangeOpacities[Index] == MaxOpacity && MaxOpacity <= PreviousOpacity;
			PreviousOpacity = MaxOpacity;
		}
	}

	bool bResult = true;
	bResult &= InTest->TestTrue(*FString::Printf(TEXT("%s: Lists go from their most opaque range to their least"), *InLabel), bListsInOrder);
	bResult &= InTest->TestTrue(*FString::Printf(TEXT("%s: Each stroke vertex has ranges of the primitive's stroke points"), *InLabel), bStrokeRangesInPrimitive);
	bResult &= InTest->TestTrue(*FString::Printf(TEXT("%s: Fill vertices have no stroke point range"), *InLabel), bFillRangesEmpty);
	bResult &= InTest->TestEqual(*FString::Printf(TEXT("%s: Points of stroke triangles that the ranges of one of their corners don't cover"), *InLabel), UncoveredCount, 0);
	bResult &= InTest->TestEqual(*FString::Printf(TEXT("%s: Segments reaching a point of a stroke triangle that the ranges of one of its corners leave out"), *InLabel), LeftOutSegmentCount, 0);
	return bResult;
}

/** Brush size of the strokes in the stroke opacity tests */
constexpr float StrokeOpacityBrushSize = 16.f;

/** Type of stroke that a test scene holds */
enum class ETestStrokeType : uint8
{
	FreeLine,
	Lasso,
};

/** Adds a free line, or a lasso with a fill, to the scene at the given draw order */
void AddTestStroke(FDoodleScene& InOutScene, ETestStrokeType InType, TConstArrayView<FVector2f> InPoints, TConstArrayView<float> InStrokeScales, TConstArrayView<float> InStrokeOpacities, uint32 InDrawOrder)
{
	FStroke Stroke{ .Points = TArray<FVector2f>(InPoints), .Scales = TArray<float>(InStrokeScales), .Opacities = TArray<float>(InStrokeOpacities) };
	if (InType == ETestStrokeType::Lasso)
	{
		InOutScene.Lassos.AddLasso(
			{
				.Stroke = MoveTemp(Stroke),
				.FillOpacity = 0.5f,
				.BrushStyle = { .Size = StrokeOpacityBrushSize },
				.Desc = { .DrawOrder = InDrawOrder },
			});
	}
	else
	{
		InOutScene.FreeLines.AddFreeLine(
			{
				.Stroke = MoveTemp(Stroke),
				.BrushStyle = { .Size = StrokeOpacityBrushSize },
				.Desc = { .DrawOrder = InDrawOrder },
			});
	}
	InOutScene.MarkDirty();
}

/** Builds the scene's geometry */
FGeometryScene BuildTestGeometryScene(const FDoodleScene& InScene)
{
	FGeometryPrimitives Primitives;
	GatherGeometryScenePrimitives(Primitives, InScene);

	FGeometryScene GeometryScene;
	BuildGeometryScene(GeometryScene, Primitives, InScene, FGeometryOptions());
	return GeometryScene;
}

/** Builds a scene with one free line or one lasso, and returns its chunk. It is null when the scene has no chunk. */
TSharedPtr<const FGeometrySceneChunk> BuildStrokeChunk(TConstArrayView<FVector2f> InPoints, TConstArrayView<float> InStrokeScales, TConstArrayView<float> InStrokeOpacities, ETestStrokeType InType)
{
	FDoodleScene Scene;
	AddTestStroke(Scene, InType, InPoints, InStrokeScales, InStrokeOpacities, /*InDrawOrder*/1);

	const FGeometryScene GeometryScene = BuildTestGeometryScene(Scene);
	return GeometryScene.Chunks.IsEmpty() ? TSharedPtr<const FGeometrySceneChunk>() : TSharedPtr<const FGeometrySceneChunk>(GeometryScene.Chunks[0]);
}

/** Builds a free line and returns its stroke points */
TArray<FGeometryStrokePoint> BuildStrokePoints(TConstArrayView<FVector2f> InPoints, TConstArrayView<float> InStrokeScales, TConstArrayView<float> InStrokeOpacities)
{
	const TSharedPtr<const FGeometrySceneChunk> Chunk = BuildStrokeChunk(InPoints, InStrokeScales, InStrokeOpacities, ETestStrokeType::FreeLine);
	return Chunk ? TArray<FGeometryStrokePoint>(Chunk->GetPrimitiveStrokePoints(0)) : TArray<FGeometryStrokePoint>();
}

/** Returns the points of a line with one bend */
TArray<FVector2f> MakeBentLinePoints()
{
	return { FVector2f(0.f, 0.f), FVector2f(50.f, 40.f), FVector2f(100.f, 0.f) };
}

/** Returns the points of a loop that makes a turn and a quarter, so that its last quarter goes over its first */
TArray<FVector2f> MakeLoopPoints()
{
	constexpr int32 PointCount = 46;

	TArray<FVector2f> Points;
	Points.Reserve(PointCount);
	for (int32 PointIndex = 0; PointIndex < PointCount; ++PointIndex)
	{
		const float Angle = UE_TWO_PI * 1.25f * PointIndex / (PointCount - 1);
		Points.Add(FVector2f(30.f * FMath::Cos(Angle), 30.f * FMath::Sin(Angle)));
	}
	return Points;
}

/** Returns an opacity for each point. Points before the given index get the first opacity, and the rest get the last. */
TArray<float> MakeOpacities(int32 InPointCount, float InFirstOpacity, float InLastOpacity, int32 InLastOpacityStart)
{
	TArray<float> Opacities;
	Opacities.Reserve(InPointCount);
	for (int32 PointIndex = 0; PointIndex < InPointCount; ++PointIndex)
	{
		Opacities.Add(PointIndex < InLastOpacityStart ? InFirstOpacity : InLastOpacity);
	}
	return Opacities;
}

/** Returns the number of the chunk's vertices that take a list of ranges */
int32 CountListVertices(const FGeometrySceneChunk& InChunk)
{
	int32 Count = 0;
	for (const FGeometryStrokePointRange& Range : InChunk.VertexStrokePointRanges)
	{
		Count += Range.bIsList ? 1 : 0;
	}
	return Count;
}

} // Anonymous namespace
} // Private

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleLinesGeometrySizeTest, "VirtualProduction.Doodle.Primitives.Geometry.Lines", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleLinesGeometrySizeTest::RunTest(const FString& Parameters)
{
	const FDoodleLines Lines = MakeLines();
	bool bResult = true;

	Private::ForEachGeometryOption(
		[&bResult, &Lines, this](const FGeometryOptions& InOptions)
		{
			bResult &= Private::TestGeometry(this, Lines, TEXT("Lines"), InOptions);
		});

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleFreeLinesGeometrySizeTest, "VirtualProduction.Doodle.Primitives.Geometry.FreeLines", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleFreeLinesGeometrySizeTest::RunTest(const FString& InParameters)
{
	const FDoodleFreeLines FreeLines = MakeFreeLines();
	bool bResult = true;

	Private::ForEachGeometryOption(
		[&bResult, &FreeLines, this](const FGeometryOptions& InOptions)
		{
			bResult &= Private::TestGeometry(this, FreeLines, TEXT("FreeLines"), InOptions);
		});

	constexpr float SinglePointBrushSize = 8.f;
	const FVector2f SinglePoint(25.f, 25.f);

	FDoodleFreeLines SinglePointLine;
	SinglePointLine.AddFreeLine({
		.Stroke =
			{
				.Points = { SinglePoint }
			},
		.BrushStyle =
			{
				.Size = SinglePointBrushSize
			},
	});

	// A single point draws a dot as wide as the brush
	Private::ForEachGeometryOption(
		[&bResult, &SinglePointLine, &SinglePoint, this](const FGeometryOptions& InOptions)
		{
			const FString OptionsStr = Private::ToString(InOptions);
			const FBuiltGeometry Built = BuildGeometryData(SinglePointLine, InOptions);

			constexpr float Radius = SinglePointBrushSize * 0.5f;
			constexpr int32 ProbeCount = 8;
			for (int32 ProbeIndex = 0; ProbeIndex < ProbeCount; ++ProbeIndex)
			{
				const float Angle = UE_TWO_PI * static_cast<float>(ProbeIndex) / static_cast<float>(ProbeCount);
				const FVector2f Direction(FMath::Cos(Angle), FMath::Sin(Angle));

				bResult &= TestTrue(*Private::FormatString(TEXT("Single Point FreeLine"), TEXT("Dot covers just inside its radius"), OptionsStr), Built.Covers(SinglePoint + Direction * (0.9f * Radius)));
				bResult &= TestFalse(*Private::FormatString(TEXT("Single Point FreeLine"), TEXT("Dot stops at its radius"), OptionsStr), Built.Covers(SinglePoint + Direction * (1.1f * Radius)));
			}

			bResult &= Private::TestGeometry(this, SinglePointLine, TEXT("Single Point FreeLine"), InOptions);
		});

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleFreeLinesZigZagJoinTest, "VirtualProduction.Doodle.Primitives.Geometry.FreeLine.ZigZagJoins", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleFreeLinesZigZagJoinTest::RunTest(const FString& InParameters)
{
	constexpr float BrushSize     = 16.f;
	constexpr float BrushHalfSize = BrushSize * 0.5f;

	// Zig zag points
	const TArray<FVector2f> Points =
		{
			FVector2f(0.f, 0.f),
			FVector2f(40.f, 100.f),
			FVector2f(80.f, 0.f),
			FVector2f(120.f, 100.f),
		};

	FDoodleFreeLines FreeLines;
	FreeLines.AddFreeLine({
		.Stroke =
			{
				.Points = Points
			},
		.BrushStyle =
			{
				.Size = BrushSize
			},
	});

	bool bResult = true;

	Private::ForEachGeometryOption(
		[&bResult, &FreeLines, &Points, this](const FGeometryOptions& InOptions)
		{
			const FString OptionsStr = Private::ToString(InOptions);
			const FBuiltGeometry Built = BuildGeometryData(FreeLines, InOptions);

			for (int32 PointIndex = 1; PointIndex < Points.Num() - 1; ++PointIndex)
			{
				const FVector2f Point        = Points[PointIndex];
				const FVector2f DirectionIn  = (Point - Points[PointIndex - 1]).GetSafeNormal();
				const FVector2f DirectionOut = (Points[PointIndex + 1] - Point).GetSafeNormal();
				const FVector2f Normal       = FVector2f(-DirectionIn.Y, DirectionIn.X);

				const FVector2f Inwards = (DirectionOut - DirectionIn).GetSafeNormal();
				const float OuterSign = FVector2f::DotProduct(Normal, Inwards) > 0.f ? -1.f : 1.f;

				// Just inside the outer edge, measured off the incoming segment rather than the bisector
				const FVector2f Probe = Point + Normal * (OuterSign * 0.9f * BrushHalfSize) - DirectionIn * (0.1f * BrushHalfSize);

				const FString What = FString::Printf(TEXT("Corner %d keeps its full brush width on the outside of the turn"), PointIndex);
				bResult &= TestTrue(*Private::FormatString(TEXT("ZigZag FreeLine"), *What, OptionsStr), Built.Covers(Probe));
			}

			bResult &= Private::TestGeometry(this, FreeLines, TEXT("ZigZag FreeLine"), InOptions);
		});

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleFreeLinesVerticesOnEdgesTest, "VirtualProduction.Doodle.Primitives.Geometry.FreeLine.VerticesOnEdges", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleFreeLinesVerticesOnEdgesTest::RunTest(const FString& InParameters)
{
	constexpr float BrushSize = 16.f;

	TArray<Private::FTestStroke> Cases;

	// Sharp turns
	{
		Private::FTestStroke Case{ .Name = TEXT("Zig zag free line") };
		Case.Points = { FVector2f(0.f, 0.f), FVector2f(40.f, 100.f), FVector2f(80.f, 0.f), FVector2f(120.f, 100.f) };
		Case.Widths.Init(BrushSize, Case.Points.Num());
		Cases.Add(MoveTemp(Case));
	}

	// Turns so small that the quads share their corners
	{
		Private::FTestStroke Case{ .Name = TEXT("Gently curved free line") };
		for (int32 PointIndex = 0; PointIndex < 64; ++PointIndex)
		{
			const float Angle = 0.01f * PointIndex;
			Case.Points.Add(FVector2f(200.f * FMath::Cos(Angle), 200.f * FMath::Sin(Angle)));
			Case.Widths.Add(BrushSize);
		}
		Cases.Add(MoveTemp(Case));
	}

	// A curve widening along its length
	{
		Private::FTestStroke Case{ .Name = TEXT("Widening curved free line") };
		for (int32 PointIndex = 0; PointIndex < 32; ++PointIndex)
		{
			const float Alpha = PointIndex / 31.f;
			const float Angle = UE_HALF_PI * Alpha;
			Case.Points.Add(FVector2f(100.f * FMath::Cos(Angle), 100.f * FMath::Sin(Angle)));
			Case.Widths.Add(FMath::Lerp(8.f, 32.f, Alpha));
		}
		Cases.Add(MoveTemp(Case));
	}

	// The GPU rounds each vertex on its own, so a vertex in the middle of another triangle's edge can leave a thin gap along it
	bool bResult = true;
	for (const Private::FTestStroke& Case : Cases)
	{
		const FDoodleFreeLines FreeLines = MakeScaledFreeLine(Case.Points, Private::ToStrokeScales(Case.Widths, BrushSize), BrushSize);

		Private::ForEachGeometryOption(
			[&bResult, &FreeLines, &Case, this](const FGeometryOptions& InOptions)
			{
				const FBuiltGeometry Built = BuildGeometryData(FreeLines, InOptions);
				bResult &= TestEqual(*Private::FormatString(Case.Name, TEXT("Vertices in the middle of a triangle edge"), Private::ToString(InOptions)), Private::CountVerticesOnEdges(Built), 0);
			});
	}
	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleFreeLinesSelfIntersectionTest, "VirtualProduction.Doodle.Primitives.Geometry.FreeLine.SelfIntersection", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleFreeLinesSelfIntersectionTest::RunTest(const FString& InParameters)
{
	constexpr float BrushSize = 16.f;

	// Points for a line intersecting at 50,50
	const TArray<FVector2f> Points =
		{
			FVector2f(0.f, 0.f),
			FVector2f(100.f, 100.f),
			FVector2f(100.f, 0.f),
			FVector2f(0.f, 100.f),
		};
	const FVector2f Intersection(50.f, 50.f);

	FDoodleFreeLines FreeLines;
	FreeLines.AddFreeLine({
		.Stroke =
			{
				.Points = Points
			},
		.BrushStyle =
			{
				.Size = BrushSize
			},
	});

	bool bResult = true;

	FGeometryOptions Options;

	Options.bPreview = true;
	const FBuiltGeometry PreviewGeometry = BuildGeometryData(FreeLines, Options);

	Options.bPreview = false;
	const FBuiltGeometry CommittedGeometry = BuildGeometryData(FreeLines, Options);

	bResult &= TestTrue(TEXT("Preview geometry covers the intersection"), PreviewGeometry.Covers(Intersection));
	bResult &= TestTrue(TEXT("Committed geometry covers the intersection"), CommittedGeometry.Covers(Intersection));

	{
		constexpr float BrushHalfSize = BrushSize * 0.5f;

		// Off the first segment, far enough along that neither the cap nor the intersection reaches
		const FVector2f OnSegment(25.f, 25.f);
		const FVector2f Perpendicular(-UE_INV_SQRT_2, UE_INV_SQRT_2);

		const FVector2f InsideProbe  = OnSegment + Perpendicular * (0.9f * BrushHalfSize);
		const FVector2f OutsideProbe = OnSegment + Perpendicular * (1.1f * BrushHalfSize);

		bResult &= TestTrue(TEXT("Committed geometry keeps its full brush width"), CommittedGeometry.Covers(InsideProbe));
		bResult &= TestFalse(TEXT("Committed geometry does not spread past its brush width"), CommittedGeometry.Covers(OutsideProbe));
	}

	// The renderer draws each primitive once per sample, so committing keeps the overlap where the line crosses itself
	bResult &= TestTrue(TEXT("Committed geometry has the vertices of the preview"), CommittedGeometry.Vertices == PreviewGeometry.Vertices);
	bResult &= TestTrue(TEXT("Committed geometry has the triangles of the preview"), CommittedGeometry.Indices == PreviewGeometry.Indices);

	Private::ForEachGeometryOption(
		[&bResult, &FreeLines, this](const FGeometryOptions& InOptions)
		{
			bResult &= Private::TestGeometry(this, FreeLines, TEXT("Self Intersecting FreeLine"), InOptions);
		});

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleFreeLinesRepeatedPointTest, "VirtualProduction.Doodle.Primitives.Geometry.FreeLine.RepeatedPoints", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleFreeLinesRepeatedPointTest::RunTest(const FString& InParameters)
{
	constexpr float BrushSize = 16.f;
	constexpr float BrushHalfSize = BrushSize * 0.5f;

	const FVector2f Apex(100.f, 0.f);
	const TArray<FVector2f> Points =
		{
			FVector2f(0.f, 0.f),
			Apex,
			Apex,
			FVector2f(0.f, 1.f),
		};

	FDoodleFreeLines FreeLines;
	FreeLines.AddFreeLine({
		.Stroke =
			{
				.Points = Points
			},
		.BrushStyle =
			{
				.Size = BrushSize
			},
	});

	bool bResult = true;

	// Probe that there is a triangle along the arc from the apex
	Private::ForEachGeometryOption(
		[&bResult, &FreeLines, &Apex, this](const FGeometryOptions& InOptions)
		{
			const FString OptionsStr = Private::ToString(InOptions);
			const FBuiltGeometry Built = BuildGeometryData(FreeLines, InOptions);

			constexpr int32 ProbeCount = 16;
			for (int32 ProbeIndex = 0; ProbeIndex < ProbeCount; ++ProbeIndex)
			{
				const float Angle = UE_PI * ((static_cast<float>(ProbeIndex) + 0.5f) / static_cast<float>(ProbeCount) - 0.5f);
				const FVector2f Probe = Apex + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * (0.9f * BrushHalfSize);

				const FString What = FString::Printf(TEXT("Apex covered %.0f degrees past the doubling back"), FMath::RadiansToDegrees(Angle));
				bResult &= TestTrue(*Private::FormatString(TEXT("Repeated Point FreeLine"), *What, OptionsStr), Built.Covers(Probe));
			}

			bResult &= Private::TestGeometry(this, FreeLines, TEXT("Repeated Point FreeLine"), InOptions);
		});

	// A stroke that never moves forms a dot rather than dropping its geometry
	FDoodleFreeLines StillLines;
	StillLines.AddFreeLine({
		.Stroke =
			{
				.Points = { Apex, Apex, Apex }
			},
		.BrushStyle =
			{
				.Size = BrushSize
			},
	});

	Private::ForEachGeometryOption(
		[&bResult, &StillLines, this](const FGeometryOptions& InOptions)
		{
			bResult &= Private::TestGeometry(this, StillLines, TEXT("Repeated Point Only FreeLine"), InOptions);
		});

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleLassosGeometrySizeTest, "VirtualProduction.Doodle.Primitives.Geometry.Lassos", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleLassosGeometrySizeTest::RunTest(const FString& InParameters)
{
	const FDoodleLassos Lassos = MakeLassos();

	// The same lassos without their fill, which leaves only geometry sized from the number of points
	FDoodleLassos UnfilledLassos = Lassos;
	for (float& FillOpacity : UnfilledLassos.GetFillOpacitiesMutable())
	{
		FillOpacity = 0.f;
	}

	bool bResult = true;

	Private::ForEachGeometryOption(
		[&bResult, &Lassos, &UnfilledLassos, this](const FGeometryOptions& InOptions)
		{
			bResult &= Private::TestGeometry(this, Lassos, TEXT("Lassos"), InOptions);
			bResult &= Private::TestGeometry(this, UnfilledLassos, TEXT("Unfilled Lassos"), InOptions);

			const FGeometrySize FilledSize = Private::BuildGeometrySize(Lassos, InOptions);
			const FGeometrySize UnfilledSize = Private::BuildGeometrySize(UnfilledLassos, InOptions);

			const FString OptionsStr = Private::ToString(InOptions);

			// A lasso in preview is left open, and only a closed loop encloses an area to fill
			if (InOptions.bPreview)
			{
				constexpr const TCHAR* UnfilledStr = TEXT("Filled count matches the unfilled one, as preview builds no fill");
				bResult &= TestEqual(*Private::FormatString(TEXT("Lasso vertices"), UnfilledStr, OptionsStr), FilledSize.VertexCount, UnfilledSize.VertexCount);
				bResult &= TestEqual(*Private::FormatString(TEXT("Lasso triangles"), UnfilledStr, OptionsStr), FilledSize.TriangleCount, UnfilledSize.TriangleCount);
			}
			else
			{
				constexpr const TCHAR* FilledStr = TEXT("Filled count over the unfilled one");
				bResult &= TestGreaterThan(*Private::FormatString(TEXT("Lasso vertices"), FilledStr, OptionsStr), FilledSize.VertexCount, UnfilledSize.VertexCount);
				bResult &= TestGreaterThan(*Private::FormatString(TEXT("Lasso triangles"), FilledStr, OptionsStr), FilledSize.TriangleCount, UnfilledSize.TriangleCount);
			}
		});

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleEllipsesGeometrySizeTest, "VirtualProduction.Doodle.Primitives.Geometry.Ellipses", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleEllipsesGeometrySizeTest::RunTest(const FString& InParameters)
{
	const FDoodleEllipses Ellipses = MakeEllipses();
	bool bResult = true;

	Private::ForEachGeometryOption(
		[&bResult, &Ellipses, this](const FGeometryOptions& InOptions)
		{
			bResult &= Private::TestGeometry(this, Ellipses, TEXT("Ellipses"), InOptions);
		});

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleRectanglesGeometrySizeTest, "VirtualProduction.Doodle.Primitives.Geometry.Rectangles", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleRectanglesGeometrySizeTest::RunTest(const FString& InParameters)
{
	const FDoodleRectangles Rectangles = MakeRectangles();
	bool bResult = true;

	Private::ForEachGeometryOption(
		[&bResult, &Rectangles, this](const FGeometryOptions& InOptions)
		{
			bResult &= Private::TestGeometry(this, Rectangles, TEXT("Rectangles"), InOptions);
		});

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleTrianglesGeometrySizeTest, "VirtualProduction.Doodle.Primitives.Geometry.Triangles", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleTrianglesGeometrySizeTest::RunTest(const FString& InParameters)
{
	const FDoodleTriangles Triangles = MakeTriangles();
	bool bResult = true;

	Private::ForEachGeometryOption(
		[&bResult, &Triangles, this](const FGeometryOptions& InOptions)
		{
			bResult &= Private::TestGeometry(this, Triangles, TEXT("Triangles"), InOptions);
		});

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleArrowsGeometrySizeTest, "VirtualProduction.Doodle.Primitives.Geometry.Arrows", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleArrowsGeometrySizeTest::RunTest(const FString& InParameters)
{
	const FDoodleArrows Arrows = MakeArrows();
	bool bResult = true;

	Private::ForEachGeometryOption(
		[&bResult, &Arrows, this](const FGeometryOptions& InOptions)
		{
			bResult &= Private::TestGeometry(this, Arrows, TEXT("Arrows"), InOptions);
		});

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleEmptyGeometrySizeTest, "VirtualProduction.Doodle.Primitives.Geometry.Empty", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleEmptyGeometrySizeTest::RunTest(const FString& InParameters)
{
	bool bResult = true;

	auto TestEmptyGeometry =
		[&bResult, this]<typename T>(T&& InPrimitives, const TCHAR* InLabel)
		{
			Private::ForEachGeometryOption(
				[&bResult, &InPrimitives, InLabel, this](const FGeometryOptions& InOptions)
				{
					const FString OptionsStr = Private::ToString(InOptions);

					const FGeometrySize Size = GetGeometrySize(InPrimitives, InOptions);
					bResult &= TestEqual(Private::FormatString(InLabel, TEXT("GetGeometrySize vertex count should be 0"), OptionsStr), Size.VertexCount, 0);
					bResult &= TestEqual(Private::FormatString(InLabel, TEXT("GetGeometrySize triangle count should be 0"), OptionsStr), Size.TriangleCount, 0);
				});
			return bResult;
		};

	TestEmptyGeometry(FDoodleLines(), TEXT("Empty Lines"));
	TestEmptyGeometry(FDoodleFreeLines(), TEXT("Empty FreeLines"));
	TestEmptyGeometry(FDoodleLassos(), TEXT("Empty Lassos"));
	TestEmptyGeometry(FDoodleEllipses(), TEXT("Empty Ellipses"));
	TestEmptyGeometry(FDoodleRectangles(), TEXT("Empty Rectangles"));
	TestEmptyGeometry(FDoodleTriangles(), TEXT("Empty Triangles"));
	TestEmptyGeometry(FDoodleArrows(), TEXT("Empty Arrows"));

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleSceneGeometrySizeTest, "VirtualProduction.Doodle.Primitives.Geometry.Scene", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleSceneGeometrySizeTest::RunTest(const FString& InParameters)
{
	bool bResult = true;

	auto TestScene = [&bResult, this](const FDoodleScene& InScene, const FString& InSceneName)
		{
			FGeometryPrimitives Primitives;
			GatherGeometryScenePrimitives(Primitives, InScene);

			Private::ForEachGeometryOption(
				[&InSceneName, &bResult, &InScene, &Primitives, this](const FGeometryOptions& InOptions)
				{
					const FGeometrySize GeometrySize = GetSceneGeometrySize(InScene, InOptions);

					FGeometryScene GeometryScene;
					BuildGeometryScene(GeometryScene, Primitives, InScene, InOptions);

					const FString OptionsStr = InSceneName + TEXT(" ") + Private::ToString(InOptions);

					switch (GeometrySize.Bound)
					{
					case EGeometrySizeBound::UpperBound:
						{
							constexpr const TCHAR* Desc  = TEXT("Actual count fits within estimated count");
							bResult &= TestLessEqual(*Private::FormatString(TEXT("Vertices"), Desc, OptionsStr), GeometryScene.VertexCount, GeometrySize.VertexCount);
							bResult &= TestLessEqual(*Private::FormatString(TEXT("Triangles"), Desc, OptionsStr), GeometryScene.TriangleCount, GeometrySize.TriangleCount);
						}
						break;

					case EGeometrySizeBound::Exact:
						{
							constexpr const TCHAR* Desc  = TEXT("Actual count matches estimated count");
							bResult &= TestEqual(*Private::FormatString(TEXT("Vertices"), Desc, OptionsStr), GeometryScene.VertexCount, GeometrySize.VertexCount);
							bResult &= TestEqual(*Private::FormatString(TEXT("Triangles"), Desc, OptionsStr), GeometryScene.TriangleCount, GeometrySize.TriangleCount);
						}
						break;

					default:
						break;
					}

					constexpr const TCHAR* Desc = TEXT("Actual count matches the expected count");
					bResult &= TestEqual(Private::FormatString(TEXT("PrimitiveCount"), Desc, OptionsStr), GeometryScene.PrimitiveCount, Primitives.Num());

					const int32 ChunkedPrimitiveCount = Algo::TransformAccumulate(GeometryScene.Chunks,
						[](const TSharedRef<const FGeometrySceneChunk>& InChunk)
						{
							return InChunk->Num();
						}, 0);

					// Reading the chunk starts and the gathered primitives by index is only safe once their counts match
					const bool bChunkStartsMatch = TestEqual(Private::FormatString(TEXT("ChunkPrimitiveStarts"), Desc, OptionsStr), GeometryScene.ChunkPrimitiveStarts.Num(), GeometryScene.Chunks.Num());
					const bool bChunksHoldEveryPrimitive = TestEqual(*Private::FormatString(TEXT("PrimitiveCount"), TEXT("Chunks hold every primitive"), OptionsStr), ChunkedPrimitiveCount, Primitives.Num());
					bResult &= bChunkStartsMatch && bChunksHoldEveryPrimitive;

					// Each chunk starts right after the chunk before it, and each primitive right after the primitive before it in its chunk
					int32 PrimitiveStart = 0;
					int32 VertexCount = 0;
					int32 TriangleCount = 0;
					for (int32 ChunkIndex = 0; ChunkIndex < GeometryScene.Chunks.Num(); ++ChunkIndex)
					{
						const FGeometrySceneChunk& Chunk = *GeometryScene.Chunks[ChunkIndex];
						if (bChunkStartsMatch)
						{
							bResult &= TestEqual(*Private::FormatString(TEXT("ChunkPrimitiveStarts"), TEXT("Chunk starts after the one before"), OptionsStr), GeometryScene.ChunkPrimitiveStarts[ChunkIndex], PrimitiveStart);
						}

						int32 ChunkVertexStart = 0;
						int32 ChunkTriangleStart = 0;
						for (int32 ChunkPrimitiveIndex = 0; ChunkPrimitiveIndex < Chunk.Num(); ++ChunkPrimitiveIndex)
						{
							const int32 VertexStart = Chunk.PrimitiveVertexStarts[ChunkPrimitiveIndex];
							const int32 PrimitiveVertexCount = Chunk.GetPrimitiveVertices(ChunkPrimitiveIndex).Num();

							bResult &= TestEqual(*Private::FormatString(TEXT("PrimitiveVertexStarts"), TEXT("Primitive's vertices start after the ones before"), OptionsStr), VertexStart, ChunkVertexStart);
							bResult &= TestEqual(*Private::FormatString(TEXT("PrimitiveTriangleStarts"), TEXT("Primitive's triangles start after the ones before"), OptionsStr), Chunk.PrimitiveTriangleStarts[ChunkPrimitiveIndex], ChunkTriangleStart);
							bResult &= TestTrue(*Private::FormatString(TEXT("PrimitiveFillVertexStarts"), TEXT("Primitive's fill vertices start within its vertices"), OptionsStr)
								, FMath::IsWithinInclusive(Chunk.PrimitiveFillVertexStarts[ChunkPrimitiveIndex], VertexStart, VertexStart + PrimitiveVertexCount));

							ChunkVertexStart += PrimitiveVertexCount;
							ChunkTriangleStart += Chunk.GetPrimitiveTriangles(ChunkPrimitiveIndex).Num();

							const int32 PrimitiveIndex = PrimitiveStart + ChunkPrimitiveIndex;
							if (bChunksHoldEveryPrimitive)
							{
								bResult &= TestTrue(*Private::FormatString(TEXT("PrimitiveIds"), TEXT("Chunk holds the primitives in draw order"), OptionsStr), Chunk.PrimitiveIds[ChunkPrimitiveIndex] == Primitives.Ids[PrimitiveIndex]);

								const FVertexColors VertexColors = Invoke(Primitives.GetVertexColorsFunction(PrimitiveIndex), InScene, Primitives.Indices[PrimitiveIndex]);
								const FVertexColors& ChunkColors = Chunk.PrimitiveColors[ChunkPrimitiveIndex];
								bResult &= TestTrue(*Private::FormatString(TEXT("PrimitiveColors"), TEXT("Primitive's colors match its vertex colors"), OptionsStr), ChunkColors.Stroke == VertexColors.Stroke && ChunkColors.Fill == VertexColors.Fill);
							}
						}

						const bool bTrianglesInChunk = Algo::AllOf(Chunk.Triangles,
							[VertexNum = Chunk.Vertices.Num()](const FGeometryPrimitiveMesh::FTriangle& InTriangle)
							{
								return FMath::IsWithin(InTriangle.A, 0, VertexNum)
									&& FMath::IsWithin(InTriangle.B, 0, VertexNum)
									&& FMath::IsWithin(InTriangle.C, 0, VertexNum);
							});
						bResult &= TestTrue(*Private::FormatString(TEXT("Triangles"), TEXT("Chunk's triangles index its own vertices"), OptionsStr), bTrianglesInChunk);

						PrimitiveStart += Chunk.Num();
						VertexCount += Chunk.Vertices.Num();
						TriangleCount += Chunk.Triangles.Num();
					}

					bResult &= TestEqual(*Private::FormatString(TEXT("VertexCount"), Desc, OptionsStr), GeometryScene.VertexCount, VertexCount);
					bResult &= TestEqual(*Private::FormatString(TEXT("TriangleCount"), Desc, OptionsStr), GeometryScene.TriangleCount, TriangleCount);
				});
		};

	// Test scene with all shapes
	FDoodleScene Scene;
	Scene.Lines      = MakeLines();
	Scene.FreeLines  = MakeFreeLines();
	Scene.Lassos     = MakeLassos();
	Scene.Ellipses   = MakeEllipses();
	Scene.Rectangles = MakeRectangles();
	Scene.Triangles  = MakeTriangles();
	Scene.Arrows     = MakeArrows();
	TestScene(Scene, TEXT("Full scene"));

	// Scene should now be tested as exact when it doesn't have primitives that can't guarantee an exact geometry size
	Scene.Lassos = FDoodleLassos();
	TestScene(Scene, TEXT("Exact-shapes-only scene"));

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleSceneGatherDrawOrderTest, "VirtualProduction.Doodle.Primitives.Geometry.GatherDrawOrder", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleSceneGatherDrawOrderTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;

	for (const uint32 DrawOrder : { 1u, 4u, 6u })
	{
		Scene.FreeLines.AddFreeLine({ .Stroke = { .Points = { FVector2f(0.f, 0.f), FVector2f(10.f, 10.f) } }, .Desc = { .DrawOrder = DrawOrder } });
	}

	// The rectangles are out of draw order, as in a scene saved by an older version
	for (const uint32 DrawOrder : { 5u, 2u, 7u })
	{
		Scene.Rectangles.AddRectangle({ .Size = FVector2f(10.f, 10.f), .Desc = { .DrawOrder = DrawOrder } });
	}

	// The ellipse has the draw order of a free line. Free lines are gathered before ellipses, so the free line goes first.
	Scene.Ellipses.AddEllipse({ .Radius = FVector2f(5.f, 5.f), .Desc = { .DrawOrder = 4 } });

	const TConstArrayView<FGuid> FreeLineIds = Scene.FreeLines.GetPrimitiveIds();
	const TConstArrayView<FGuid> RectangleIds = Scene.Rectangles.GetPrimitiveIds();
	const TConstArrayView<FGuid> EllipseIds = Scene.Ellipses.GetPrimitiveIds();

	struct FExpectedPrimitive
	{
		EGeometryPrimitiveType Type;
		int32 Index;
		FGuid Id;
		uint32 DrawOrder;
	};

	const FExpectedPrimitive ExpectedPrimitives[] =
		{
			{ EGeometryPrimitiveType::FreeLines , 0, FreeLineIds[0] , 1 },
			{ EGeometryPrimitiveType::Rectangles, 1, RectangleIds[1], 2 },
			{ EGeometryPrimitiveType::FreeLines , 1, FreeLineIds[1] , 4 },
			{ EGeometryPrimitiveType::Ellipses  , 0, EllipseIds[0]  , 4 },
			{ EGeometryPrimitiveType::Rectangles, 0, RectangleIds[0], 5 },
			{ EGeometryPrimitiveType::FreeLines , 2, FreeLineIds[2] , 6 },
			{ EGeometryPrimitiveType::Rectangles, 2, RectangleIds[2], 7 },
		};

	FGeometryPrimitives Primitives;
	GatherGeometryScenePrimitives(Primitives, Scene);

	const int32 ExpectedCount = UE_ARRAY_COUNT(ExpectedPrimitives);
	bool bResult = TestEqual(TEXT("Every primitive is gathered"), Primitives.Num(), ExpectedCount);
	bResult &= TestEqual(TEXT("Every primitive has an id"), Primitives.Ids.Num(), ExpectedCount);
	bResult &= TestEqual(TEXT("Every primitive has a draw order"), Primitives.DrawOrders.Num(), ExpectedCount);
	bResult &= TestEqual(TEXT("Every primitive has a type"), Primitives.Types.Num(), ExpectedCount);
	if (!bResult)
	{
		return false;
	}

	for (int32 Index = 0; Index < ExpectedCount; ++Index)
	{
		const FExpectedPrimitive& Expected = ExpectedPrimitives[Index];
		bResult &= TestEqual(*FString::Printf(TEXT("Type of gathered primitive %d"), Index), static_cast<int32>(Primitives.Types[Index]), static_cast<int32>(Expected.Type));
		bResult &= TestEqual(*FString::Printf(TEXT("Index of gathered primitive %d"), Index), Primitives.Indices[Index], Expected.Index);
		bResult &= TestEqual(*FString::Printf(TEXT("Draw order of gathered primitive %d"), Index), Primitives.DrawOrders[Index], Expected.DrawOrder);
		bResult &= TestTrue(*FString::Printf(TEXT("Id of gathered primitive %d"), Index), Primitives.Ids[Index] == Expected.Id);
	}
	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleSceneChunksTest, "VirtualProduction.Doodle.Primitives.Geometry.Chunks", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleSceneChunksTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;

	auto AddLine = [&Scene](uint32 InDrawOrder)
		{
			const FVector2f Start(static_cast<float>(InDrawOrder % 100) * 10.f, static_cast<float>(InDrawOrder / 100) * 10.f);
			Scene.FreeLines.AddFreeLine(
				{
					.Stroke = { .Points = { Start, Start + FVector2f(5.f, 5.f) } },
					.BrushStyle = { .Size = 2.f, .Color = FLinearColor::White },
					.Desc = { .DrawOrder = InDrawOrder },
				});
		};

	// The scene needs enough lines for several chunks
	constexpr int32 LineCount = 20000;
	for (int32 LineIndex = 0; LineIndex < LineCount; ++LineIndex)
	{
		AddLine(static_cast<uint32>(LineIndex));
	}
	const FGuid FirstChunkLineId = Scene.FreeLines.GetPrimitiveIds()[10];

	FGeometryPrimitives Primitives;
	FGeometryCache Cache;
	FGeometryScene GeometryScene;

	auto Build = [&Primitives, &Cache, &GeometryScene, &Scene]()
		{
			GatherGeometryScenePrimitives(Primitives, Scene);
			BuildGeometryScene(GeometryScene, Cache, Primitives, Scene, FGeometryOptions());
		};

	// Returns whether the chunks hold every primitive of the scene in draw order
	auto HoldsPrimitivesInOrder = [&Primitives, &GeometryScene]()
		{
			TArray<FGuid> ChunkIds;
			ChunkIds.Reserve(Primitives.Num());
			for (const TSharedRef<const FGeometrySceneChunk>& Chunk : GeometryScene.Chunks)
			{
				ChunkIds.Append(Chunk->PrimitiveIds);
			}
			return ChunkIds == Primitives.Ids;
		};

	Build();
	const TArray<TSharedRef<const FGeometrySceneChunk>> FirstChunks = GeometryScene.Chunks;

	bool bResult = TestTrue(TEXT("A large scene is split in several chunks"), FirstChunks.Num() >= 3);
	bResult &= TestTrue(TEXT("The chunks hold every primitive in draw order"), HoldsPrimitivesInOrder());

	AddLine(static_cast<uint32>(LineCount));
	Build();

	bResult &= TestTrue(TEXT("The chunks hold every primitive in draw order after adding one"), HoldsPrimitivesInOrder());
	for (int32 ChunkIndex = 0; ChunkIndex + 1 < FirstChunks.Num(); ++ChunkIndex)
	{
		bResult &= TestTrue(*FString::Printf(TEXT("Adding a primitive on top keeps chunk %d"), ChunkIndex)
			, GeometryScene.Chunks.IsValidIndex(ChunkIndex) && GeometryScene.Chunks[ChunkIndex] == FirstChunks[ChunkIndex]);
	}

	const TArray<TSharedRef<const FGeometrySceneChunk>> AddedChunks = GeometryScene.Chunks;
	RemovePrimitives(Scene, { FirstChunkLineId });
	Build();

	bResult &= TestTrue(TEXT("The chunks hold every primitive in draw order after removing one"), HoldsPrimitivesInOrder());
	bResult &= TestTrue(TEXT("Removing a primitive builds its chunk again"), GeometryScene.Chunks[0] != AddedChunks[0]);
	for (int32 ChunkIndex = 1; ChunkIndex < AddedChunks.Num(); ++ChunkIndex)
	{
		bResult &= TestTrue(*FString::Printf(TEXT("Removing a primitive of the first chunk keeps chunk %d"), ChunkIndex)
			, GeometryScene.Chunks.IsValidIndex(ChunkIndex) && GeometryScene.Chunks[ChunkIndex] == AddedChunks[ChunkIndex]);
	}

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleSceneCacheOrderTest, "VirtualProduction.Doodle.Primitives.Geometry.CacheOrder", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleSceneCacheOrderTest::RunTest(const FString& InParameters)
{
	constexpr int32 LineCount = 1000;

	FDoodleScene Scene;
	for (int32 LineIndex = 0; LineIndex < LineCount; ++LineIndex)
	{
		const FVector2f Start(static_cast<float>(LineIndex % 100) * 10.f, static_cast<float>(LineIndex / 100) * 10.f);
		Scene.FreeLines.AddFreeLine(
			{
				.Stroke = { .Points = { Start, Start + FVector2f(5.f, 5.f) } },
				.BrushStyle = { .Size = 2.f, .Color = FLinearColor::White },
				.Desc = { .DrawOrder = static_cast<uint32>(LineIndex) },
			});
	}

	FGeometryPrimitives Primitives;
	FGeometryCache Cache;
	FGeometryScene GeometryScene;

	auto Build = [&Primitives, &Cache, &GeometryScene, &Scene]()
		{
			GatherGeometryScenePrimitives(Primitives, Scene);
			BuildGeometryScene(GeometryScene, Cache, Primitives, Scene, FGeometryOptions());
		};

	// Returns the address of each line's cached vertices, which stays the same while the cache keeps the line's geometry
	auto GetCachedVertices = [&Cache]()
		{
			TMap<FGuid, const FVector2f*> CachedVertices;
			CachedVertices.Reserve(Cache.Ids.Num());
			for (int32 Index = 0; Index < Cache.Ids.Num(); ++Index)
			{
				CachedVertices.Add(Cache.Ids[Index], Cache.Entries[Index].Mesh.Vertices.GetData());
			}
			return CachedVertices;
		};

	// Returns the number of lines whose cached geometry is the one they had before
	auto CountKeptGeometry = [&GetCachedVertices](const TMap<FGuid, const FVector2f*>& InBefore)
		{
			int32 KeptCount = 0;
			for (const TPair<FGuid, const FVector2f*>& Entry : GetCachedVertices())
			{
				const FVector2f* const* const BeforeVertices = InBefore.Find(Entry.Key);
				if (BeforeVertices && *BeforeVertices == Entry.Value)
				{
					++KeptCount;
				}
			}
			return KeptCount;
		};

	Build();
	TMap<FGuid, const FVector2f*> CachedVertices = GetCachedVertices();

	// The top line goes to the back, so its id moves from the end of the ids to the start
	TArrayView<uint32> DrawOrders = Scene.FreeLines.GetDrawOrders();
	for (uint32& DrawOrder : DrawOrders)
	{
		++DrawOrder;
	}
	DrawOrders.Last() = 0;
	Scene.MarkDirty();
	Build();

	bool bResult = TestEqual(TEXT("Sending a line to the back keeps the geometry of every line"), CountKeptGeometry(CachedVertices), LineCount);

	// Removing every other line makes the search step over many ids
	CachedVertices = GetCachedVertices();
	TSet<FGuid> RemovedIds;
	RemovedIds.Reserve(LineCount / 2);
	const TConstArrayView<FGuid> LineIds = Scene.FreeLines.GetPrimitiveIds();
	for (int32 LineIndex = 0; LineIndex < LineIds.Num(); LineIndex += 2)
	{
		RemovedIds.Add(LineIds[LineIndex]);
	}
	RemovePrimitives(Scene, RemovedIds);
	Build();

	bResult &= TestEqual(TEXT("Removing every other line keeps the geometry of the other lines"), CountKeptGeometry(CachedVertices), LineCount - RemovedIds.Num());

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleSceneSceneTransformTest, "VirtualProduction.Doodle.Primitives.Geometry.SceneTransform", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleSceneSceneTransformTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;
	Scene.Lines      = MakeLines();
	Scene.FreeLines  = MakeFreeLines();
	Scene.Lassos     = MakeLassos();
	Scene.Ellipses   = MakeEllipses();
	Scene.Rectangles = MakeRectangles();
	Scene.Triangles  = MakeTriangles();
	Scene.Arrows     = MakeArrows();

	Scene.MarkDirty();

	FGeometryPrimitives Primitives;
	GatherGeometryScenePrimitives(Primitives, Scene);

	const FGeometryOptions Options;

	FGeometryCache Cache;
	FGeometryScene GeometryScene;
	BuildGeometryScene(GeometryScene, Cache, Primitives, Scene, Options);

	FGeometryScenePlacement Placement;
	PlaceGeometryScenePrimitives(Placement, GeometryScene, Primitives, Scene);

	bool bResult = TestGreaterThan(TEXT("Scene built vertices to offset"), GeometryScene.VertexCount, 0);
	bResult &= TestEqual(TEXT("Every primitive is placed"), Placement.PrimitiveTransforms.Num(), Primitives.Num());

	TArray<uint32> GeometryHashes;
	GeometryHashes.Reserve(Cache.Entries.Num());
	for (const FGeometryPrimitiveCache& Entry : Cache.Entries)
	{
		GeometryHashes.Add(Entry.GeometryHash);
	}

	const FGeometryScene BuiltScene = GeometryScene;
	const FGeometryScenePlacement BuiltPlacement = Placement;
	const FGuid BuiltChangeId = Scene.GetChangeId();
	const FGuid BuiltGeometryChangeId = Scene.GetGeometryChangeId();

	TSet<FGuid> PrimitiveIds;
	ForEachPrimitiveDescs(Scene,
		[&PrimitiveIds](const FDoodlePrimitiveDescs& InDescs)
		{
			for (const FGuid& PrimitiveId : InDescs.GetPrimitiveIds())
			{
				PrimitiveIds.Add(PrimitiveId);
			}
		});

	// Offset primitives. The expectation is that this leaves the geometry as is, and only the placement of the primitives is offset by this amount.
	const FVector2f Offset(13.f, -7.f);
	bResult &= TestTrue(TEXT("Every primitive was offset"), OffsetPrimitives(Scene, FScenePrimitiveIndices::Find(Scene, PrimitiveIds), Offset));
	bResult &= TestTrue(TEXT("Offsetting changes the change id"), Scene.GetChangeId() != BuiltChangeId);
	bResult &= TestTrue(TEXT("Offsetting keeps the geometry change id"), Scene.GetGeometryChangeId() == BuiltGeometryChangeId);

	BuildGeometryScene(GeometryScene, Cache, Primitives, Scene, Options);
	PlaceGeometryScenePrimitives(Placement, GeometryScene, Primitives, Scene);

	if (TestEqual(TEXT("Rebuild keeps the primitive count"), Cache.Entries.Num(), GeometryHashes.Num()))
	{
		for (int32 PrimitiveIndex = 0; PrimitiveIndex < GeometryHashes.Num(); ++PrimitiveIndex)
		{
			bResult &= TestEqual(*FString::Printf(TEXT("Geometry hash %d is unchanged by the scene transform"), PrimitiveIndex)
				, Cache.Entries[PrimitiveIndex].GeometryHash, GeometryHashes[PrimitiveIndex]);
		}
	}
	else
	{
		bResult = false;
	}

	// Chunks never change once built, so the same chunks also mean the same vertices and triangles
	bResult &= TestTrue(TEXT("Moving primitives keeps the chunks of their geometry"), GeometryScene.Chunks == BuiltScene.Chunks);

	const int32 TransformCount = FMath::Min(Placement.PrimitiveTransforms.Num(), BuiltPlacement.PrimitiveTransforms.Num());
	for (int32 TransformIndex = 0; TransformIndex < TransformCount; ++TransformIndex)
	{
		const FVector2f Translation(Placement.PrimitiveTransforms[TransformIndex].GetTranslation());
		const FVector2f BuiltTranslation(BuiltPlacement.PrimitiveTransforms[TransformIndex].GetTranslation());

		bResult &= TestTrue(*FString::Printf(TEXT("Transform %d moved by the offset"), TransformIndex), Translation.Equals(BuiltTranslation + Offset));
	}

	const int32 BoxCount = FMath::Min(Placement.PrimitiveBoundingBoxes.Num(), BuiltPlacement.PrimitiveBoundingBoxes.Num());
	for (int32 BoxIndex = 0; BoxIndex < BoxCount; ++BoxIndex)
	{
		const FBox2f& Box = Placement.PrimitiveBoundingBoxes[BoxIndex];
		const FBox2f& BuiltBox = BuiltPlacement.PrimitiveBoundingBoxes[BoxIndex];

		bResult &= TestTrue(*FString::Printf(TEXT("Bounding box %d keeps its validity"), BoxIndex), Box.bIsValid == BuiltBox.bIsValid);

		// A primitive that built no geometry has no box to move
		if (Box.bIsValid && BuiltBox.bIsValid)
		{
			bResult &= TestTrue(*FString::Printf(TEXT("Bounding box %d moved by the offset"), BoxIndex)
				, Box.Min.Equals(BuiltBox.Min + Offset) && Box.Max.Equals(BuiltBox.Max + Offset));
		}
	}

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleSceneOffsetByIndicesTest, "VirtualProduction.Doodle.Primitives.Geometry.OffsetByIndices", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleSceneOffsetByIndicesTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;
	Scene.FreeLines = MakeFreeLines();
	Scene.Ellipses  = MakeEllipses();
	Scene.MarkDirty();

	TSet<FGuid> PrimitiveIds;
	PrimitiveIds.Add(Scene.FreeLines.GetPrimitiveIds()[1]);
	PrimitiveIds.Add(Scene.Ellipses.GetPrimitiveIds()[0]);
	PrimitiveIds.Add(FGuid::NewGuid());

	const FScenePrimitiveIndices Indices = FScenePrimitiveIndices::Find(Scene, PrimitiveIds);

	bool bResult = TestTrue(TEXT("The indices keep the geometry change id of the scene"), Indices.GetGeometryChangeId() == Scene.GetGeometryChangeId());
	bResult &= TestTrue(TEXT("The selected free line and ellipse are found"), TArray<int32>(Indices.GetIndices()) == TArray<int32>{ 1, 0 });
	bResult &= TestTrue(TEXT("Each container's indices start where those of the one before it end"), TArray<int32>(Indices.GetRanges()) == TArray<int32>{ 0, 0, 1, 1, 2, 2, 2 });

	const TArray<FVector2f> FreeLineOffsets(Scene.FreeLines.GetOffsets());
	const TArray<FVector2f> EllipseOffsets(Scene.Ellipses.GetOffsets());

	// A drag uses the same indices for each of its moves
	const FVector2f Offset(13.f, -7.f);
	bResult &= TestTrue(TEXT("The first move offsets the primitives"), OffsetPrimitives(Scene, Indices, Offset));
	bResult &= TestTrue(TEXT("The second move offsets the primitives"), OffsetPrimitives(Scene, Indices, Offset));

	for (int32 Index = 0; Index < FreeLineOffsets.Num(); ++Index)
	{
		const FVector2f ExpectedOffset = Index == 1
			? FreeLineOffsets[Index] + Offset * 2.f
			: FreeLineOffsets[Index];
		bResult &= TestTrue(*FString::Printf(TEXT("Free line %d is at the expected offset"), Index), Scene.FreeLines.GetOffsets()[Index].Equals(ExpectedOffset));
	}

	for (int32 Index = 0; Index < EllipseOffsets.Num(); ++Index)
	{
		const FVector2f ExpectedOffset = Index == 0
			? EllipseOffsets[Index] + Offset * 2.f
			: EllipseOffsets[Index];
		bResult &= TestTrue(*FString::Printf(TEXT("Ellipse %d is at the expected offset"), Index), Scene.Ellipses.GetOffsets()[Index].Equals(ExpectedOffset));
	}

	Scene.MarkDirty();
	const TArray<FVector2f> FreeLineOffsetsAfterChange(Scene.FreeLines.GetOffsets());

	bResult &= TestFalse(TEXT("Indices found before a geometry change offset nothing"), OffsetPrimitives(Scene, Indices, Offset));
	bResult &= TestTrue(TEXT("The free lines keep their offsets"), TArray<FVector2f>(Scene.FreeLines.GetOffsets()) == FreeLineOffsetsAfterChange);
	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleFreeLinesUniformWidthTest, "VirtualProduction.Doodle.Primitives.Geometry.FreeLine.UniformWidth", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleFreeLinesUniformWidthTest::RunTest(const FString& InParameters)
{
	constexpr float BrushSize = 20.f;
	constexpr float StrokeScale = 0.75f;

	const TArray<FVector2f> Points = { FVector2f(0.f, 0.f), FVector2f(50.f, 40.f), FVector2f(100.f, 0.f), FVector2f(150.f, 40.f) };

	// An evenly scaled line builds like a line of that brush size
	const FDoodleFreeLines EvenLine = MakeScaledFreeLine(Points, { StrokeScale, StrokeScale, StrokeScale, StrokeScale }, BrushSize);
	const FDoodleFreeLines ConstantLine = MakeScaledFreeLine(Points, {}, BrushSize * StrokeScale);

	bool bResult = true;

	Private::ForEachGeometryOption(
		[&bResult, &EvenLine, &ConstantLine, this](const FGeometryOptions& InOptions)
		{
			const FString OptionsStr = Private::ToString(InOptions);
			const FBuiltGeometry EvenBuilt = BuildGeometryData(EvenLine, InOptions);
			const FBuiltGeometry ConstantBuilt = BuildGeometryData(ConstantLine, InOptions);

			bResult &= TestTrue(*Private::FormatString(TEXT("Uniform Width FreeLine"), TEXT("Builds the vertices of a constant width line"), OptionsStr), EvenBuilt.Vertices == ConstantBuilt.Vertices);
			bResult &= TestTrue(*Private::FormatString(TEXT("Uniform Width FreeLine"), TEXT("Builds the triangles of a constant width line"), OptionsStr), EvenBuilt.Indices == ConstantBuilt.Indices);
			bResult &= Private::TestGeometry(this, EvenLine, TEXT("Uniform Width FreeLine"), InOptions);
		});

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleFreeLinesUnusableWidthTest, "VirtualProduction.Doodle.Primitives.Geometry.FreeLine.UnusableWidth", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleFreeLinesUnusableWidthTest::RunTest(const FString& InParameters)
{
	constexpr float BrushSize = 20.f;

	const TArray<FVector2f> LinePoints = { FVector2f(0.f, 0.f), FVector2f(50.f, 40.f), FVector2f(100.f, 0.f) };
	const TArray<FVector2f> LassoPoints = { FVector2f(0.f, 0.f), FVector2f(100.f, 0.f), FVector2f(100.f, 100.f), FVector2f(0.f, 100.f) };

	const FDoodleFreeLines BrushSizeLine = MakeScaledFreeLine(LinePoints, {}, BrushSize);
	const FDoodleLassos BrushSizeLasso = MakeScaledLasso(LassoPoints, {}, BrushSize);

	bool bResult = true;
	for (const float UnusableScale : { 0.f, -0.5f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() })
	{
		const FDoodleFreeLines UnusableLine = MakeScaledFreeLine(LinePoints, { 0.5f, UnusableScale, 1.5f }, BrushSize);
		bResult &= Private::TestUnusableStrokeScale(this, UnusableLine, BrushSizeLine, FString::Printf(TEXT("FreeLine with a stroke scale of %f"), UnusableScale));

		const FDoodleLassos UnusableLasso = MakeScaledLasso(LassoPoints, { 0.5f, 1.5f, UnusableScale, 1.f }, BrushSize);
		bResult &= Private::TestUnusableStrokeScale(this, UnusableLasso, BrushSizeLasso, FString::Printf(TEXT("Lasso with a stroke scale of %f"), UnusableScale));
	}
	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleFreeLinesWidthHashTest, "VirtualProduction.Doodle.Primitives.Geometry.FreeLine.WidthHash", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleFreeLinesWidthHashTest::RunTest(const FString& InParameters)
{
	constexpr float BrushSize = 16.f;
	const TArray<FVector2f> Points = { FVector2f(0.f, 0.f), FVector2f(50.f, 40.f), FVector2f(100.f, 0.f) };

	const FDoodleFreeLines Line = MakeScaledFreeLine(Points, { 0.125f, 0.875f, 0.375f }, BrushSize);
	const FDoodleFreeLines RewidenedLine = MakeScaledFreeLine(Points, { 0.125f, 0.75f, 0.375f }, BrushSize);
	const FDoodleFreeLines BrushSizeLine = MakeScaledFreeLine(Points, { 1.f, 1.f, 1.f }, BrushSize);
	const FDoodleFreeLines UnscaledLine = MakeScaledFreeLine(Points, {}, BrushSize);

	bool bResult = true;
	bResult &= TestNotEqual(TEXT("Stroke scales are part of the hash"), HashGeometry(Line, 0), HashGeometry(RewidenedLine, 0));
	bResult &= TestEqual(TEXT("A line added without stroke scales hashes as one at its brush size"), HashGeometry(UnscaledLine, 0), HashGeometry(BrushSizeLine, 0));
	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleStrokeOpacityRangesTest, "VirtualProduction.Doodle.Primitives.Geometry.StrokeOpacities.Ranges", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleStrokeOpacityRangesTest::RunTest(const FString& InParameters)
{
	TArray<Private::FTestStroke> Cases;

	// The stroke turns sharply, and its width changes at each point
	{
		Private::FTestStroke Case{ .Name = TEXT("Zig zag") };
		Case.Points = { FVector2f(0.f, 0.f), FVector2f(40.f, 100.f), FVector2f(80.f, 0.f), FVector2f(120.f, 100.f) };
		Case.Widths = { 8.f, 24.f, 12.f, 32.f };
		Cases.Add(MoveTemp(Case));
	}

	// The stroke turns tighter than it is wide
	{
		Private::FTestStroke Case{ .Name = TEXT("Tight turn") };
		for (int32 PointIndex = 0; PointIndex < 16; ++PointIndex)
		{
			const float Angle = UE_PI * PointIndex / 15.f;
			Case.Points.Add(FVector2f(10.f * FMath::Cos(Angle), 10.f * FMath::Sin(Angle)));
			Case.Widths.Add(40.f);
		}
		Cases.Add(MoveTemp(Case));
	}

	// The pen turns back on itself in short steps, and the width grows, then shrinks, by a tenth at each point
	{
		Private::FTestStroke Case{ .Name = TEXT("Hairpin") };
		FVector2f Point = FVector2f::ZeroVector;
		float Width = 20.f;
		for (int32 PointIndex = 0; PointIndex < 16; ++PointIndex)
		{
			Case.Points.Add(Point);
			Case.Widths.Add(Width);

			const bool bGoingBack = PointIndex >= 8;
			const float Angle = bGoingBack ? FMath::DegreesToRadians(170.f) : 0.f;
			Point += FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * 1.5f;
			Width *= bGoingBack ? 0.9f : 1.1f;
		}
		Cases.Add(MoveTemp(Case));
	}

	// The points are as close together as a pen gives them, on a widening spiral
	{
		Private::FTestStroke Case{ .Name = TEXT("Dense spiral") };
		float Angle = 0.f;
		for (int32 PointIndex = 0; PointIndex < 200; ++PointIndex)
		{
			const float SpiralRadius = 20.f + 0.5f * PointIndex;
			Case.Points.Add(FVector2f(SpiralRadius * FMath::Cos(Angle), SpiralRadius * FMath::Sin(Angle)));
			Case.Widths.Add(FMath::Lerp(4.f, 48.f, PointIndex / 199.f));
			Angle += 2.f / SpiralRadius;
		}
		Cases.Add(MoveTemp(Case));
	}

	// The pen goes back and forth over the same place, where the ranges reach the most points
	{
		Private::FTestStroke Case{ .Name = TEXT("Scribble") };
		for (int32 PointIndex = 0; PointIndex < 300; ++PointIndex)
		{
			Case.Points.Add(FVector2f(10.f * FMath::Sin(0.37f * PointIndex), 10.f * FMath::Sin(0.53f * PointIndex)));
			Case.Widths.Add(40.f);
		}
		Cases.Add(MoveTemp(Case));
	}

	// Some points repeat, and one disk is inside the one before it
	{
		Private::FTestStroke Case{ .Name = TEXT("Repeats and a drop") };
		Case.Points = { FVector2f(0.f, 0.f), FVector2f(0.f, 0.f), FVector2f(30.f, 0.f), FVector2f(30.f, 0.f), FVector2f(31.f, 0.f), FVector2f(60.f, 0.f) };
		Case.Widths = { 16.f, 16.f, 40.f, 40.f, 8.f, 16.f };
		Cases.Add(MoveTemp(Case));
	}

	// The stroke is a single point
	{
		Private::FTestStroke Case{ .Name = TEXT("Dot") };
		Case.Points = { FVector2f(5.f, 5.f) };
		Case.Widths = { 16.f };
		Cases.Add(MoveTemp(Case));
	}

	bool bResult = true;
	for (const Private::FTestStroke& Case : Cases)
	{
		const TArray<float> StrokeScales = Private::ToStrokeScales(Case.Widths, Private::StrokeOpacityBrushSize);
		const int32 PointCount = Case.Points.Num();

		TArray<float> StrokeOpacities;
		StrokeOpacities.Reserve(PointCount);
		for (int32 PointIndex = 0; PointIndex < PointCount; ++PointIndex)
		{
			StrokeOpacities.Add(0.2f + 0.8f * static_cast<float>(PointIndex) / FMath::Max(PointCount - 1, 1));
		}

		// The scenes have a free line, then a lasso with a fill
		FDoodleScene FadedScene;
		Private::AddTestStroke(FadedScene, Private::ETestStrokeType::FreeLine, Case.Points, StrokeScales, StrokeOpacities, /*InDrawOrder*/1);
		Private::AddTestStroke(FadedScene, Private::ETestStrokeType::Lasso, Case.Points, StrokeScales, StrokeOpacities, /*InDrawOrder*/2);

		FDoodleScene PlainScene;
		Private::AddTestStroke(PlainScene, Private::ETestStrokeType::FreeLine, Case.Points, StrokeScales, {}, /*InDrawOrder*/1);
		Private::AddTestStroke(PlainScene, Private::ETestStrokeType::Lasso, Case.Points, StrokeScales, {}, /*InDrawOrder*/2);

		const FGeometryScene FadedGeometryScene = Private::BuildTestGeometryScene(FadedScene);
		const FGeometryScene PlainGeometryScene = Private::BuildTestGeometryScene(PlainScene);
		if (!TestTrue(*FString::Printf(TEXT("%s: Each scene is one chunk"), Case.Name), FadedGeometryScene.Chunks.Num() == 1 && PlainGeometryScene.Chunks.Num() == 1))
		{
			bResult = false;
			continue;
		}

		const FGeometrySceneChunk& Faded = *FadedGeometryScene.Chunks[0];
		const FGeometrySceneChunk& Plain = *PlainGeometryScene.Chunks[0];

		bool bSameTriangles = Faded.Triangles.Num() == Plain.Triangles.Num();
		for (int32 TriangleIndex = 0; bSameTriangles && TriangleIndex < Faded.Triangles.Num(); ++TriangleIndex)
		{
			const FGeometryPrimitiveMesh::FTriangle& FadedTriangle = Faded.Triangles[TriangleIndex];
			const FGeometryPrimitiveMesh::FTriangle& PlainTriangle = Plain.Triangles[TriangleIndex];
			bSameTriangles = FadedTriangle.A == PlainTriangle.A && FadedTriangle.B == PlainTriangle.B && FadedTriangle.C == PlainTriangle.C;
		}

		bResult &= TestTrue(*FString::Printf(TEXT("%s: Opacities leave the vertices and triangles as they are"), Case.Name), Faded.Vertices == Plain.Vertices && bSameTriangles);
		bResult &= TestTrue(*FString::Printf(TEXT("%s: Strokes without opacities have no stroke points or lists"), Case.Name),
			Plain.StrokePoints.IsEmpty() && Plain.VertexStrokePointRanges.IsEmpty() && Plain.StrokePointRangeLists.IsEmpty() && Plain.ListedStrokePointRanges.IsEmpty());

		for (int32 PrimitiveIndex = 0; PrimitiveIndex < Faded.Num(); ++PrimitiveIndex)
		{
			const FString Label = FString::Printf(TEXT("%s %s"), Case.Name, PrimitiveIndex == 0 ? TEXT("free line") : TEXT("lasso"));
			bResult &= Private::TestStrokePointRanges(this, Faded, PrimitiveIndex, Label);
		}
	}
	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleStrokeOpacityStrokePointsTest, "VirtualProduction.Doodle.Primitives.Geometry.StrokeOpacities.StrokePoints", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleStrokeOpacityStrokePointsTest::RunTest(const FString& InParameters)
{
	bool bResult = true;

	// The stroke points take the positions, radii and opacities of the points
	{
		const TArray<FVector2f> Points = Private::MakeBentLinePoints();
		const TArray<FGeometryStrokePoint> StrokePoints = Private::BuildStrokePoints(Points, { 0.5f, 1.f, 1.5f }, { 0.25f, 0.5f, 1.f });
		if (TestEqual(TEXT("A stroke point for each point"), StrokePoints.Num(), Points.Num()))
		{
			const float ExpectedRadii[] = { 4.f, 8.f, 12.f };
			const float ExpectedOpacities[] = { 0.25f, 0.5f, 1.f };
			for (int32 PointIndex = 0; PointIndex < Points.Num(); ++PointIndex)
			{
				bResult &= TestEqual(*FString::Printf(TEXT("Position of stroke point %d"), PointIndex), StrokePoints[PointIndex].Position, Points[PointIndex]);
				bResult &= TestEqual(*FString::Printf(TEXT("Radius of stroke point %d"), PointIndex), StrokePoints[PointIndex].Radius, ExpectedRadii[PointIndex]);
				bResult &= TestEqual(*FString::Printf(TEXT("Opacity of stroke point %d"), PointIndex), StrokePoints[PointIndex].Opacity, ExpectedOpacities[PointIndex]);
			}
		}
		else
		{
			bResult = false;
		}
	}

	// A straight line whose width and opacity change evenly keeps only the stroke points at its ends
	{
		constexpr int32 LinePointCount = 20;
		constexpr int32 MiddlePointIndex = LinePointCount / 2;

		TArray<FVector2f> LinePoints;
		TArray<float> LineScales;
		TArray<float> LineOpacities;
		LinePoints.Reserve(LinePointCount);
		LineScales.Reserve(LinePointCount);
		LineOpacities.Reserve(LinePointCount);
		for (int32 PointIndex = 0; PointIndex < LinePointCount; ++PointIndex)
		{
			const float Alpha = static_cast<float>(PointIndex) / (LinePointCount - 1);
			LinePoints.Add(FVector2f(2.f * PointIndex, 0.f));
			LineScales.Add(FMath::Lerp(0.5f, 1.5f, Alpha));
			LineOpacities.Add(FMath::Lerp(0.25f, 1.f, Alpha));
		}

		const float FirstRadius = 0.5f * Private::StrokeOpacityBrushSize * LineScales[0];
		const float LastRadius = 0.5f * Private::StrokeOpacityBrushSize * LineScales.Last();

		// The left out points lie on the swept disks, so the kept ones keep their own radii
		const TArray<FGeometryStrokePoint> StrokePoints = Private::BuildStrokePoints(LinePoints, LineScales, LineOpacities);
		if (TestEqual(TEXT("A straight line keeps two stroke points"), StrokePoints.Num(), 2))
		{
			bResult &= TestEqual(TEXT("Position of the first stroke point"), StrokePoints[0].Position, LinePoints[0]);
			bResult &= TestEqual(TEXT("Position of the last stroke point"), StrokePoints[1].Position, LinePoints.Last());
			bResult &= TestEqual(TEXT("Opacity of the first stroke point"), StrokePoints[0].Opacity, LineOpacities[0]);
			bResult &= TestEqual(TEXT("Opacity of the last stroke point"), StrokePoints[1].Opacity, LineOpacities.Last());
			bResult &= TestEqual(TEXT("The first stroke point keeps its point's radius"), StrokePoints[0].Radius, FirstRadius, 1e-4f);
			bResult &= TestEqual(TEXT("The last stroke point keeps its point's radius"), StrokePoints[1].Radius, LastRadius, 1e-4f);
		}
		else
		{
			bResult = false;
		}

		// A point a little off the line grows the stroke points around it by as much, so that they hold its disk
		constexpr float BendOffset = 0.1f;
		TArray<FVector2f> BentPoints = LinePoints;
		BentPoints[MiddlePointIndex].Y += BendOffset;
		const TArray<FGeometryStrokePoint> BentStrokePoints = Private::BuildStrokePoints(BentPoints, LineScales, LineOpacities);
		if (TestEqual(TEXT("A slightly bent line keeps two stroke points"), BentStrokePoints.Num(), 2))
		{
			bResult &= TestEqual(TEXT("The first stroke point of the bent line grows by the bend"), BentStrokePoints[0].Radius, FirstRadius + BendOffset, 1e-3f);
			bResult &= TestEqual(TEXT("The last stroke point of the bent line grows by the bend"), BentStrokePoints[1].Radius, LastRadius + BendOffset, 1e-3f);
		}
		else
		{
			bResult = false;
		}

		LineOpacities[MiddlePointIndex] += 0.1f;
		const TArray<FGeometryStrokePoint> RaisedStrokePoints = Private::BuildStrokePoints(LinePoints, LineScales, LineOpacities);
		const bool bKeepsRaisedPoint = RaisedStrokePoints.ContainsByPredicate(
			[&LinePoints, &LineOpacities](const FGeometryStrokePoint& InStrokePoint)
			{
				return InStrokePoint.Position == LinePoints[MiddlePointIndex] && InStrokePoint.Opacity == LineOpacities[MiddlePointIndex];
			});
		bResult &= TestTrue(TEXT("A point whose opacity stands out keeps its stroke point"), bKeepsRaisedPoint);

		// The same bend on a thin line is more than a quarter of its radius, so the bent point keeps its stroke point
		constexpr float ThinScale = 0.05f;
		constexpr float ThinBendOffset = 0.15f;
		TArray<float> ThinScales;
		ThinScales.Init(ThinScale, LinePointCount);
		TArray<FVector2f> ThinBentPoints = LinePoints;
		ThinBentPoints[MiddlePointIndex].Y += ThinBendOffset;
		const TArray<FGeometryStrokePoint> ThinStrokePoints = Private::BuildStrokePoints(ThinBentPoints, ThinScales, Private::MakeOpacities(LinePointCount, 0.5f, 0.5f, 0));
		const bool bKeepsThinBend = ThinStrokePoints.ContainsByPredicate(
			[&ThinBentPoints](const FGeometryStrokePoint& InStrokePoint)
			{
				return InStrokePoint.Position == ThinBentPoints[MiddlePointIndex];
			});
		bResult &= TestTrue(TEXT("A thin line keeps a bend of more than a quarter of its radius"), bKeepsThinBend);

		// A stroke that turns back to its start keeps the turn point when its opacity changes, because its ends are close but far apart in opacity
		const TArray<FVector2f> TurnPoints = { FVector2f(0.f, 0.f), FVector2f(0.25f, 0.f), FVector2f(0.f, 0.f) };
		const TArray<FGeometryStrokePoint> TurnStrokePoints = Private::BuildStrokePoints(TurnPoints, { 0.125f, 0.125f, 0.125f }, { 0.f, 0.5f, 1.f });
		bResult &= TestEqual(TEXT("A stroke that turns back keeps its turn when its opacity changes"), TurnStrokePoints.Num(), TurnPoints.Num());
	}

	// Two points at the same place but at other opacities keep a stroke point each, so that the segments on either side keep their own opacities
	{
		const TArray<FVector2f> RepeatPoints = { FVector2f(0.f, 0.f), FVector2f(20.f, 0.f), FVector2f(20.f, 0.f), FVector2f(40.f, 0.f) };
		const TArray<FGeometryStrokePoint> StrokePoints = Private::BuildStrokePoints(RepeatPoints, {}, { 0.2f, 0.3f, 0.9f, 0.3f });
		const bool bKeepsBoth = StrokePoints.Num() == 4 && StrokePoints[1].Opacity == 0.3f && StrokePoints[2].Opacity == 0.9f;
		bResult &= TestTrue(TEXT("Repeated points at other opacities keep a stroke point each"), bKeepsBoth);
	}
	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleStrokeOpacityListsTest, "VirtualProduction.Doodle.Primitives.Geometry.StrokeOpacities.Lists", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleStrokeOpacityListsTest::RunTest(const FString& InParameters)
{
	bool bResult = true;

	// Only the vertices that far parts of their stroke reach take a list of ranges.
	// The loop goes faint, then opaque from its last quarter on, over the faint start.
	{
		const TArray<FVector2f> LoopPoints = Private::MakeLoopPoints();
		const TArray<FVector2f> LinePoints = Private::MakeBentLinePoints();
		const TArray<FVector2f> SquarePoints = { FVector2f(0.f, 0.f), FVector2f(100.f, 0.f), FVector2f(100.f, 100.f), FVector2f(0.f, 100.f) };

		const TSharedPtr<const FGeometrySceneChunk> LoopChunk = Private::BuildStrokeChunk(LoopPoints, {}, Private::MakeOpacities(LoopPoints.Num(), 0.25f, 1.f, LoopPoints.Num() * 4 / 5), Private::ETestStrokeType::FreeLine);
		const TSharedPtr<const FGeometrySceneChunk> LineChunk = Private::BuildStrokeChunk(LinePoints, {}, Private::MakeOpacities(LinePoints.Num(), 0.5f, 0.5f, 0), Private::ETestStrokeType::FreeLine);
		const TSharedPtr<const FGeometrySceneChunk> SquareChunk = Private::BuildStrokeChunk(SquarePoints, {}, { 0.25f, 0.5f, 0.75f, 1.f }, Private::ETestStrokeType::Lasso);

		if (TestTrue(TEXT("The strokes have chunks"), LoopChunk.IsValid() && LineChunk.IsValid() && SquareChunk.IsValid()))
		{
			const int32 LoopListCount = Private::CountListVertices(*LoopChunk);
			bResult &= TestTrue(TEXT("Some vertices of a loop that goes over itself take a list"), LoopListCount > 0 && LoopListCount < LoopChunk->VertexStrokePointRanges.Num());
			bResult &= TestEqual(TEXT("No vertex of a line that doesn't go over itself takes a list"), Private::CountListVertices(*LineChunk), 0);
			bResult &= TestTrue(TEXT("Some vertices of a closed lasso take a list, as its ends meet"), Private::CountListVertices(*SquareChunk) > 0);
			bResult &= Private::TestStrokePointRanges(this, *LoopChunk, 0, TEXT("Loop"));
			bResult &= Private::TestStrokePointRanges(this, *SquareChunk, 0, TEXT("Square lasso"));
		}
		else
		{
			bResult = false;
		}
	}

	// The pen goes back and forth over one place, so that the range around a disk holds more points than one range can
	{
		constexpr int32 ScribblePointCount = 300;
		TArray<FVector2f> ScribblePoints;
		TArray<float> ScribbleOpacities;
		ScribblePoints.Reserve(ScribblePointCount);
		ScribbleOpacities.Reserve(ScribblePointCount);
		for (int32 PointIndex = 0; PointIndex < ScribblePointCount; ++PointIndex)
		{
			ScribblePoints.Add(FVector2f(10.f * FMath::Sin(0.37f * PointIndex), 10.f * FMath::Sin(0.53f * PointIndex)));
			ScribbleOpacities.Add(PointIndex % 2 == 0 ? 0.25f : 0.7f);
		}

		const TSharedPtr<const FGeometrySceneChunk> ScribbleChunk = Private::BuildStrokeChunk(ScribblePoints, {}, ScribbleOpacities, Private::ETestStrokeType::FreeLine);
		if (TestTrue(TEXT("The scribble has a chunk"), ScribbleChunk.IsValid()))
		{
			uint32 MostListedRanges = 0;
			for (const FGeometryStrokePointRangeList& List : ScribbleChunk->StrokePointRangeLists)
			{
				MostListedRanges = FMath::Max(MostListedRanges, List.Num);
			}

			bResult &= TestTrue(TEXT("The scribble keeps more stroke points than one range can hold"), static_cast<uint32>(ScribbleChunk->StrokePoints.Num()) > FGeometryStrokePointRange::MaxCount);
			bResult &= TestTrue(TEXT("A long range splits into a list of ranges"), MostListedRanges > 1);
			bResult &= Private::TestStrokePointRanges(this, *ScribbleChunk, 0, TEXT("Scribble"));
		}
		else
		{
			bResult = false;
		}
	}

	// A long slanted segment of a thin stroke crosses a great many cells of the segment grid.
	// A scribble before it gives the stroke enough segments for the build to use the grid.
	{
		constexpr int32 ScribblePointCount = 150;
		TArray<FVector2f> SlantedPoints;
		TArray<float> SlantedScales;
		TArray<float> SlantedOpacities;
		SlantedPoints.Reserve(ScribblePointCount + 1);
		SlantedScales.Reserve(ScribblePointCount + 1);
		SlantedOpacities.Reserve(ScribblePointCount + 1);
		for (int32 PointIndex = 0; PointIndex < ScribblePointCount; ++PointIndex)
		{
			SlantedPoints.Add(FVector2f(10.f * FMath::Sin(0.37f * PointIndex), 10.f * FMath::Sin(0.53f * PointIndex)));
			SlantedScales.Add(0.125f);
			SlantedOpacities.Add(PointIndex % 2 == 0 ? 0.25f : 0.7f);
		}
		SlantedPoints.Add(FVector2f(3000.f, 3000.f));
		SlantedScales.Add(0.125f);
		SlantedOpacities.Add(1.f);

		const TSharedPtr<const FGeometrySceneChunk> SlantedChunk = Private::BuildStrokeChunk(SlantedPoints, SlantedScales, SlantedOpacities, Private::ETestStrokeType::FreeLine);
		if (TestTrue(TEXT("The slanted stroke has a chunk"), SlantedChunk.IsValid()))
		{
			bResult &= Private::TestStrokePointRanges(this, *SlantedChunk, 0, TEXT("Long slanted segment"));
		}
		else
		{
			bResult = false;
		}

		// A segment too long for the grid's cells still reaches every disk near it
		SlantedPoints.Last() = FVector2f(7000.f, 7000.f);
		const TSharedPtr<const FGeometrySceneChunk> LongerChunk = Private::BuildStrokeChunk(SlantedPoints, SlantedScales, SlantedOpacities, Private::ETestStrokeType::FreeLine);
		if (TestTrue(TEXT("The stroke with a longer segment has a chunk"), LongerChunk.IsValid()))
		{
			bResult &= Private::TestStrokePointRanges(this, *LongerChunk, 0, TEXT("Segment too long for the grid's cells"));
		}
		else
		{
			bResult = false;
		}
	}
	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleStrokeOpacityLassoEndsTest, "VirtualProduction.Doodle.Primitives.Geometry.StrokeOpacities.LassoEnds", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleStrokeOpacityLassoEndsTest::RunTest(const FString& InParameters)
{
	// A lasso end inside the disk of its neighbor stays when it is more opaque than the neighbor, and is left out when it isn't
	const TArray<FVector2f> LassoPoints = { FVector2f(1.f, 0.f), FVector2f(0.f, 0.f), FVector2f(100.f, 0.f), FVector2f(100.f, 100.f), FVector2f(0.f, 100.f) };
	const TArray<float> LassoScales = { 0.25f, 1.5f, 1.f, 1.f, 1.f };
	const TSharedPtr<const FGeometrySceneChunk> OpaqueEndChunk = Private::BuildStrokeChunk(LassoPoints, LassoScales, { 1.f, 0.25f, 0.25f, 0.25f, 0.25f }, Private::ETestStrokeType::Lasso);
	const TSharedPtr<const FGeometrySceneChunk> FaintEndChunk = Private::BuildStrokeChunk(LassoPoints, LassoScales, { 0.1f, 0.25f, 0.25f, 0.25f, 0.25f }, Private::ETestStrokeType::Lasso);
	if (!TestTrue(TEXT("The lassos have chunks"), OpaqueEndChunk.IsValid() && FaintEndChunk.IsValid()))
	{
		return false;
	}

	auto HasEndStrokePoint =
		[&LassoPoints](const FGeometrySceneChunk& InChunk)
		{
			return InChunk.StrokePoints.ContainsByPredicate(
				[&LassoPoints](const FGeometryStrokePoint& InStrokePoint)
				{
					return InStrokePoint.Position == LassoPoints[0];
				});
		};

	auto HasStrokePoint =
		[](const FGeometrySceneChunk& InChunk, const FVector2f& InPosition, float InOpacity)
		{
			return InChunk.StrokePoints.ContainsByPredicate(
				[&InPosition, InOpacity](const FGeometryStrokePoint& InStrokePoint)
				{
					return InStrokePoint.Position == InPosition && InStrokePoint.Opacity == InOpacity;
				});
		};

	bool bResult = true;
	bResult &= TestTrue(TEXT("A lasso keeps an end that is more opaque than the neighbor whose disk holds it"), HasEndStrokePoint(*OpaqueEndChunk));
	bResult &= TestFalse(TEXT("A lasso leaves out an end that is fainter than the neighbor whose disk holds it"), HasEndStrokePoint(*FaintEndChunk));
	bResult &= TestTrue(TEXT("The seam ends at the neighbor of a left out first point, at that point's opacity"), HasStrokePoint(*FaintEndChunk, LassoPoints[1], 0.1f));
	bResult &= Private::TestStrokePointRanges(this, *OpaqueEndChunk, 0, TEXT("Lasso with an opaque end"));
	bResult &= Private::TestStrokePointRanges(this, *FaintEndChunk, 0, TEXT("Lasso with a faint first point"));

	// The same lasso drawn the other way leaves out its last point, and its seam starts at that point's opacity
	const TArray<FVector2f> ReversedPoints = { LassoPoints[4], LassoPoints[3], LassoPoints[2], LassoPoints[1], LassoPoints[0] };
	const TArray<float> ReversedScales = { LassoScales[4], LassoScales[3], LassoScales[2], LassoScales[1], LassoScales[0] };
	const TSharedPtr<const FGeometrySceneChunk> FaintLastChunk = Private::BuildStrokeChunk(ReversedPoints, ReversedScales, { 0.25f, 0.25f, 0.25f, 0.25f, 0.1f }, Private::ETestStrokeType::Lasso);
	if (TestTrue(TEXT("The reversed lasso has a chunk"), FaintLastChunk.IsValid()))
	{
		bResult &= TestTrue(TEXT("The seam starts at the neighbor of a left out last point, at that point's opacity"), HasStrokePoint(*FaintLastChunk, LassoPoints[1], 0.1f));
		bResult &= Private::TestStrokePointRanges(this, *FaintLastChunk, 0, TEXT("Lasso with a faint last point"));
	}
	else
	{
		bResult = false;
	}
	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleStrokeOpacityHashTest, "VirtualProduction.Doodle.Primitives.Geometry.StrokeOpacities.Hash", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleStrokeOpacityHashTest::RunTest(const FString& InParameters)
{
	constexpr float BrushSize = Private::StrokeOpacityBrushSize;
	const TArray<FVector2f> Points = Private::MakeBentLinePoints();
	bool bResult = true;

	// Once another stroke of its container has opacities, a stroke whose opacities are all 1 builds like one without them and keeps its hash
	{
		FDoodleScene Scene;
		Private::AddTestStroke(Scene, Private::ETestStrokeType::FreeLine, Points, { 0.5f, 1.f, 1.5f }, {}, /*InDrawOrder*/1);
		const uint32 HashBefore = HashGeometry(Scene.FreeLines, 0);
		Private::AddTestStroke(Scene, Private::ETestStrokeType::FreeLine, Points, { 0.5f, 1.f, 1.5f }, { 0.25f, 0.5f, 1.f }, /*InDrawOrder*/2);

		bResult &= TestEqual(TEXT("A stroke with scales gets opacities of 1 once another stroke has opacities"), Scene.FreeLines.GetStrokeOpacities(0).Num(), Points.Num());
		bResult &= TestEqual(TEXT("A stroke keeps its hash once another stroke of its container has opacities"), HashGeometry(Scene.FreeLines, 0), HashBefore);

		const FGeometryScene GeometryScene = Private::BuildTestGeometryScene(Scene);
		if (TestEqual(TEXT("The two strokes are one chunk"), GeometryScene.Chunks.Num(), 1))
		{
			const FGeometrySceneChunk& Chunk = *GeometryScene.Chunks[0];
			bResult &= TestTrue(TEXT("A stroke with opacities all at 1 has no stroke points"), Chunk.GetPrimitiveStrokePoints(0).IsEmpty());
			bResult &= TestFalse(TEXT("A stroke with other opacities has stroke points"), Chunk.GetPrimitiveStrokePoints(1).IsEmpty());
		}
		else
		{
			bResult = false;
		}

		const int32 RemovedIndices[] = { 1 };
		Scene.FreeLines.Remove(RemovedIndices);
		bResult &= TestTrue(TEXT("Removing the last stroke with other opacities leaves none"), Scene.FreeLines.GetStrokeOpacities(0).IsEmpty());
	}

	// The hash tells points apart from scales that hold the same bytes
	{
		FDoodleFreeLines ScaledLine;
		ScaledLine.AddFreeLine(
			{
				.Stroke = { .Points = { FVector2f(0.f, 0.f), FVector2f(10.f, 0.f) }, .Scales = { 0.5f, 1.5f } },
				.BrushStyle = { .Size = BrushSize },
			});

		FDoodleFreeLines LongerLine;
		LongerLine.AddFreeLine(
			{
				.Stroke = { .Points = { FVector2f(0.f, 0.f), FVector2f(10.f, 0.f), FVector2f(0.5f, 1.5f) } },
				.BrushStyle = { .Size = BrushSize },
			});

		bResult &= TestNotEqual(TEXT("Strokes whose points and scales hold the same bytes hash apart"), HashGeometry(ScaledLine, 0), HashGeometry(LongerLine, 0));
	}

	const FDoodleFreeLines Line = MakeFadedFreeLine(Points, { 0.25f, 0.5f, 1.f }, BrushSize);
	const FDoodleFreeLines RefadedLine = MakeFadedFreeLine(Points, { 0.25f, 0.75f, 1.f }, BrushSize);
	const FDoodleFreeLines OpaqueLine = MakeFadedFreeLine(Points, { 1.f, 1.f, 1.f }, BrushSize);
	const FDoodleFreeLines PlainLine = MakeFadedFreeLine(Points, {}, BrushSize);

	bResult &= TestNotEqual(TEXT("Stroke opacities are part of the hash"), HashGeometry(Line, 0), HashGeometry(RefadedLine, 0));
	bResult &= TestEqual(TEXT("A line added without stroke opacities hashes as one at full opacity"), HashGeometry(PlainLine, 0), HashGeometry(OpaqueLine, 0));
	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleFreeLinesVariableWidthTest, "VirtualProduction.Doodle.Primitives.Geometry.FreeLine.VariableWidth", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleFreeLinesVariableWidthTest::RunTest(const FString& InParameters)
{
	TArray<Private::FTestStroke> Cases;

	// A straight line widening along its length
	{
		Private::FTestStroke Case{ .Name = TEXT("Widening free line") };
		for (int32 PointIndex = 0; PointIndex <= 10; ++PointIndex)
		{
			Case.Points.Add(FVector2f(20.f * PointIndex, 0.f));
			Case.Widths.Add(FMath::Lerp(2.f, 64.f, PointIndex / 10.f));
		}
		Cases.Add(MoveTemp(Case));
	}

	// A wandering line, at a constant width and rising and falling along it
	{
		Private::FTestStroke Constant{ .Name = TEXT("Constant width wandering free line") };
		Private::FTestStroke Varying{ .Name = TEXT("Varying width wandering free line") };

		FRandomStream RandomStream(1234);
		FVector2f Point = FVector2f::ZeroVector;
		float Heading = 0.f;
		for (int32 PointIndex = 0; PointIndex < 40; ++PointIndex)
		{
			Constant.Points.Add(Point);
			Constant.Widths.Add(24.f);
			Varying.Points.Add(Point);
			Varying.Widths.Add(24.f * (1.f + 0.8f * FMath::Sin(0.5f * PointIndex)));

			Heading += RandomStream.FRandRange(-0.8f, 0.8f);
			Point += FVector2f(FMath::Cos(Heading), FMath::Sin(Heading)) * 12.f;
		}

		Cases.Add(MoveTemp(Constant));
		Cases.Add(MoveTemp(Varying));
	}

	// Widening and narrowing as fast as a drawn stroke can, straight and around a bend
	{
		Private::FTestStroke Straight{ .Name = TEXT("Steep taper free line") };
		Private::FTestStroke Bend{ .Name = TEXT("Steep taper free line around a bend") };

		for (int32 PointIndex = 0; PointIndex <= 20; ++PointIndex)
		{
			const float Width = 2.f + 4.f * (10 - FMath::Abs(PointIndex - 10));
			Straight.Points.Add(FVector2f(4.f * PointIndex, 0.f));
			Straight.Widths.Add(Width);

			const float Angle = 0.15f * PointIndex;
			Bend.Points.Add(FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * 30.f);
			Bend.Widths.Add(Width);
		}

		Cases.Add(MoveTemp(Straight));
		Cases.Add(MoveTemp(Bend));
	}

	// Wide at the apex of a reversal, narrower on both sides of it
	Cases.Add({
		.Name = TEXT("Tapered reversal free line"),
		.Points = { FVector2f(0.f, 0.f), FVector2f(100.f, 0.f), FVector2f(0.f, 1.f) },
		.Widths = { 10.f, 16.f, 6.f },
	});

	// Doubling back while narrowing
	Cases.Add({
		.Name = TEXT("Doubling back free line"),
		.Points = { FVector2f(0.f, 0.f), FVector2f(40.f, 0.f), FVector2f(5.f, 1.f) },
		.Widths = { 20.f, 30.f, 6.f },
	});

	// Turning sharply back and forth while widening and narrowing
	Cases.Add({
		.Name = TEXT("Zigzag free line"),
		.Points = { FVector2f(0.f, 0.f), FVector2f(20.f, 30.f), FVector2f(40.f, 0.f), FVector2f(60.f, 30.f), FVector2f(80.f, 0.f) },
		.Widths = { 4.f, 24.f, 8.f, 30.f, 6.f },
	});

	// Every other point inside the next one
	{
		Private::FTestStroke Case{ .Name = TEXT("Contained free line") };
		for (int32 PointIndex = 0; PointIndex < 40; ++PointIndex)
		{
			Case.Points.Add(FVector2f(0.5f * PointIndex, 0.f));
			Case.Widths.Add(PointIndex % 2 == 0 ? 0.8f : 32.f);
		}
		Cases.Add(MoveTemp(Case));
	}

	// A thin line pressed hard at one point, with its points far apart and close together
	{
		Private::FTestStroke Far{ .Name = TEXT("Jabbed free line") };
		Private::FTestStroke Close{ .Name = TEXT("Jabbed free line with close points") };
		for (int32 PointIndex = 0; PointIndex <= 20; ++PointIndex)
		{
			const float Width = PointIndex == 10 ? 24.f : 2.f;
			Far.Points.Add(FVector2f(10.f * PointIndex, 1.f * PointIndex));
			Far.Widths.Add(Width);
			Close.Points.Add(FVector2f(4.f * PointIndex, 0.5f * PointIndex));
			Close.Widths.Add(Width);
		}
		Cases.Add(MoveTemp(Far));
		Cases.Add(MoveTemp(Close));
	}

	// A thin line ending in a wide disk on its last point
	Cases.Add({
		.Name = TEXT("Wide ended free line"),
		.Points = { FVector2f(0.f, 0.f), FVector2f(20.f, 0.f), FVector2f(20.f, 0.f) },
		.Widths = { 2.f, 2.f, 20.f },
	});

	// Light, pressed hard partway, then light again: held in place, and moving
	{
		Private::FTestStroke InPlace{ .Name = TEXT("Pressed in place free line") };
		Private::FTestStroke Moving{ .Name = TEXT("Pressed while moving free line") };
		for (int32 PointIndex = 0; PointIndex <= 20; ++PointIndex)
		{
			const FVector2f Point(3.f * PointIndex, 0.f);

			InPlace.Points.Add(Point);
			InPlace.Widths.Add(2.f);
			if (PointIndex == 10)
			{
				InPlace.Points.Add(Point);
				InPlace.Widths.Add(32.f);
			}

			Moving.Points.Add(Point);
			Moving.Widths.Add(PointIndex == 10 ? 32.f : 2.f);
		}
		Cases.Add(MoveTemp(InPlace));
		Cases.Add(MoveTemp(Moving));
	}

	// Pressed down in place before moving off, and lifted off in place
	Cases.Add({
		.Name = TEXT("Pressed and lifted free line"),
		.Points = { FVector2f(0.f, 0.f), FVector2f(0.f, 0.f), FVector2f(0.5f, 0.f), FVector2f(10.f, 0.f), FVector2f(20.f, 0.f), FVector2f(30.f, 5.f), FVector2f(30.f, 5.f), FVector2f(30.2f, 5.f) },
		.Widths = { 4.f, 12.f, 20.f, 20.f, 18.f, 16.f, 10.f, 2.f },
	});

	// Pressed in place with changing pressure
	Cases.Add({
		.Name = TEXT("Dot free line"),
		.Points = { FVector2f(10.f, 10.f), FVector2f(10.f, 10.f), FVector2f(10.f, 10.f) },
		.Widths = { 8.f, 16.f, 4.f },
	});

	// Thick, flicking sideways at its end
	Cases.Add({
		.Name = TEXT("Thick flicked free line"),
		.Points = { FVector2f(0.0f, 0.0f), FVector2f(-1.5f, -10.4f), FVector2f(-4.4f, -20.4f), FVector2f(-8.2f, -30.2f), FVector2f(-12.4f, -39.7f), FVector2f(-17.1f, -49.1f), FVector2f(-22.0f, -58.4f),
			FVector2f(-27.1f, -67.5f), FVector2f(-30.9f, -77.3f), FVector2f(-35.5f, -86.7f), FVector2f(-38.7f, -96.7f), FVector2f(-42.9f, -106.2f), FVector2f(-48.5f, -115.1f), FVector2f(-54.7f, -123.5f),
			FVector2f(-62.0f, -131.0f), FVector2f(-68.0f, -139.6f), FVector2f(-73.6f, -148.5f), FVector2f(-81.5f, -153.8f), FVector2f(-84.1f, -158.6f) },
		.Widths = { 67.3f, 75.9f, 65.3f, 64.4f, 77.3f, 79.2f, 68.9f, 74.0f, 65.4f, 78.1f, 82.6f, 71.9f, 67.8f, 66.0f, 65.4f, 76.3f, 66.0f, 82.1f, 71.9f },
	});

	// Crossing over itself, widely and tightly
	Cases.Add({
		.Name = TEXT("Self crossing free line"),
		.Points = { FVector2f(0.f, 0.f), FVector2f(100.f, 100.f), FVector2f(100.f, 0.f), FVector2f(0.f, 100.f) },
		.Widths = { 4.f, 16.f, 8.f, 12.f },
	});
	Cases.Add({
		.Name = TEXT("Tightly self crossing free line"),
		.Points = { FVector2f(0.f, 0.f), FVector2f(40.f, 0.f), FVector2f(40.f, 40.f), FVector2f(20.f, -10.f), FVector2f(0.f, 20.f) },
		.Widths = { 6.f, 20.f, 10.f, 24.f, 8.f },
	});

	bool bResult = true;
	for (const Private::FTestStroke& Case : Cases)
	{
		const float BrushSize = Private::GetMaxWidth(Case.Widths);
		const FDoodleFreeLines FreeLines = MakeScaledFreeLine(Case.Points, Private::ToStrokeScales(Case.Widths, BrushSize), BrushSize);
		const TArray<float> Radii = Private::ToRadii(Case.Widths);

		Private::ForEachGeometryOption(
			[&bResult, &Case, &FreeLines, &Radii, this](const FGeometryOptions& InOptions)
			{
				const FString OptionsStr = Private::ToString(InOptions);
				const FBuiltGeometry Built = BuildGeometryData(FreeLines, InOptions);

				bResult &= Private::TestIdealCoverage(this, Built, Case.Points, Radii, Case.Name, OptionsStr);
				bResult &= Private::TestGeometry(this, FreeLines, Case.Name, InOptions);
			});
	}

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleLassosVariableWidthTest, "VirtualProduction.Doodle.Primitives.Geometry.Lasso.VariableWidth", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleLassosVariableWidthTest::RunTest(const FString& InParameters)
{
	TArray<Private::FTestStroke> Cases;

	// A square widening and narrowing around it
	Cases.Add({
		.Name = TEXT("Varying width square lasso"),
		.Points = { FVector2f(0.f, 0.f), FVector2f(100.f, 0.f), FVector2f(100.f, 100.f), FVector2f(0.f, 100.f) },
		.Widths = { 2.f, 32.f, 12.f, 24.f },
		.Inside = FVector2f(50.f, 50.f),
	});

	// Touched down lightly inside the next point, and lifted lightly far from the start
	{
		Private::FTestStroke LightStart{
			.Name = TEXT("Light start lasso"),
			.Points = { FVector2f(0.f, 0.f), FVector2f(2.f, 0.f), FVector2f(60.f, 0.f), FVector2f(60.f, 60.f), FVector2f(0.f, 60.f) },
			.Widths = { 1.6f, 32.f, 16.f, 8.f, 2.f },
			.Inside = FVector2f(30.f, 30.f),
		};

		// Drawn the other way round, it ends lightly inside its last wide point
		Private::FTestStroke LightEnd = LightStart;
		LightEnd.Name = TEXT("Light end lasso");
		Algo::Reverse(LightEnd.Points);
		Algo::Reverse(LightEnd.Widths);

		Cases.Add(MoveTemp(LightStart));
		Cases.Add(MoveTemp(LightEnd));
	}

	// A circle pressed hard at one point
	{
		Private::FTestStroke Case{ .Name = TEXT("Jabbed circle lasso"), .Inside = FVector2f::ZeroVector };
		for (int32 PointIndex = 0; PointIndex < 40; ++PointIndex)
		{
			const float Angle = UE_TWO_PI * PointIndex / 40.f;
			Case.Points.Add(FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * 60.f);
			Case.Widths.Add(PointIndex == 10 ? 32.f : 4.f);
		}
		Cases.Add(MoveTemp(Case));
	}

	// A loop left open, at a constant width, varying along it, and pressed hard at one point
	{
		Private::FTestStroke Constant{ .Name = TEXT("Constant width lasso left open"), .Inside = FVector2f::ZeroVector };
		Private::FTestStroke Varying{ .Name = TEXT("Varying width lasso left open"), .Inside = FVector2f::ZeroVector };
		Private::FTestStroke Jabbed{ .Name = TEXT("Jabbed lasso left open"), .Inside = FVector2f::ZeroVector };

		for (int32 PointIndex = 0; PointIndex < 24; ++PointIndex)
		{
			const float Angle = UE_TWO_PI * PointIndex / 26.f;
			const FVector2f Point = FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * (60.f + 10.f * FMath::Sin(3.f * Angle));

			Constant.Points.Add(Point);
			Constant.Widths.Add(16.f);
			Varying.Points.Add(Point);
			Varying.Widths.Add(16.f * (1.f + 0.6f * FMath::Sin(0.7f * PointIndex)));
			Jabbed.Points.Add(Point);
			Jabbed.Widths.Add(PointIndex == 8 ? 40.f : 4.f);
		}

		Cases.Add(MoveTemp(Constant));
		Cases.Add(MoveTemp(Varying));
		Cases.Add(MoveTemp(Jabbed));
	}

	// Too short to enclose anything: pressed hard, then lightly just past it
	Cases.Add({
		.Name = TEXT("Dot lasso"),
		.Points = { FVector2f(10.f, 10.f), FVector2f(12.f, 10.f) },
		.Widths = { 16.f, 4.f },
	});

	bool bResult = true;
	for (const Private::FTestStroke& Case : Cases)
	{
		const float BrushSize = Private::GetMaxWidth(Case.Widths);
		const TArray<float> StrokeScales = Private::ToStrokeScales(Case.Widths, BrushSize);
		const FDoodleLassos Lassos = MakeScaledLasso(Case.Points, StrokeScales, BrushSize);

		const TArray<float> Radii = Private::ToRadii(Case.Widths);

		// An end disk inside its neighbor adds nothing
		auto IsInsideNeighbor = [&Case, &Radii](int32 InIndex, int32 InNeighborIndex)
			{
				return FVector2f::Distance(Case.Points[InIndex], Case.Points[InNeighborIndex]) + Radii[InIndex] <= Radii[InNeighborIndex];
			};

		int32 FirstIndex = 0;
		while (FirstIndex < Case.Points.Num() - 1 && IsInsideNeighbor(FirstIndex, FirstIndex + 1))
		{
			++FirstIndex;
		}

		int32 LastIndex = Case.Points.Num() - 1;
		while (LastIndex > FirstIndex && IsInsideNeighbor(LastIndex, LastIndex - 1))
		{
			--LastIndex;
		}

		// Once committed, the lasso closes between the end disks left
		TArray<FVector2f> ClosedPoints;
		TArray<float> ClosedRadii;
		for (int32 Index = FirstIndex; Index <= LastIndex; ++Index)
		{
			ClosedPoints.Add(Case.Points[Index]);
			ClosedRadii.Add(Radii[Index]);
		}
		if (LastIndex > FirstIndex)
		{
			ClosedPoints.Add(Case.Points[FirstIndex]);
			ClosedRadii.Add(Radii[FirstIndex]);
		}

		Private::ForEachGeometryOption(
			[&bResult, &Case, &Lassos, &Radii, &ClosedPoints, &ClosedRadii, this](const FGeometryOptions& InOptions)
			{
				const FString OptionsStr = Private::ToString(InOptions);
				const FBuiltGeometry Built = BuildGeometryData(Lassos, InOptions);

				if (InOptions.bPreview)
				{
					bResult &= Private::TestIdealCoverage(this, Built, Case.Points, Radii, Case.Name, OptionsStr);
				}
				else
				{
					bResult &= Private::TestIdealCoverage(this, Built, ClosedPoints, ClosedRadii, Case.Name, OptionsStr);
				}
				bResult &= Private::TestGeometry(this, Lassos, Case.Name, InOptions);
			});

		if (!Case.Inside.IsSet())
		{
			continue;
		}

		FDoodleLassos FilledLassos;
		FilledLassos.AddLasso({
			.Stroke =
				{
					.Points = Case.Points,
					.Scales = StrokeScales
				},
			.FillOpacity = 0.25f,
			.BrushStyle =
				{
					.Size = BrushSize
				},
		});

		FGeometryOptions Options;
		Options.bPreview = false;
		const FString OptionsStr = Private::ToString(Options);
		const FBuiltGeometry FilledBuilt = BuildGeometryData(FilledLassos, Options);

		bResult &= TestTrue(*Private::FormatString(Case.Name, TEXT("Fills its middle"), OptionsStr), FilledBuilt.Covers(Case.Inside.GetValue()));
		bResult &= Private::TestGeometry(this, FilledLassos, Case.Name, Options);
	}

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleLassosNestedFillTest, "VirtualProduction.Doodle.Primitives.Geometry.Lasso.NestedFill", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleLassosNestedFillTest::RunTest(const FString& InParameters)
{
	// Three squares, one inside the other, the middle one drawn the other way round.
	// The lasso goes in and comes back out along the same lines, so those cancel out.
	// The fill is then a ring, a hole, and an island inside the hole.
	FDoodleLassos Lassos;
	Lassos.AddLasso({
		.Stroke =
			{
				.Points =
					{
						FVector2f(0.f, 0.f), FVector2f(300.f, 0.f), FVector2f(300.f, 300.f), FVector2f(0.f, 300.f), FVector2f(0.f, 0.f),
						FVector2f(50.f, 50.f), FVector2f(50.f, 250.f), FVector2f(250.f, 250.f), FVector2f(250.f, 50.f), FVector2f(50.f, 50.f),
						FVector2f(100.f, 100.f), FVector2f(200.f, 100.f), FVector2f(200.f, 200.f), FVector2f(100.f, 200.f), FVector2f(100.f, 100.f),
						FVector2f(50.f, 50.f),
					}
			},
		.FillOpacity = 0.25f,
		.BrushStyle =
			{
				.Size = 4.f
			},
	});

	FGeometryOptions Options;
	Options.bPreview = false;
	const FString OptionsStr = Private::ToString(Options);
	const FBuiltGeometry Built = BuildGeometryData(Lassos, Options);

	bool bResult = true;
	bResult &= TestTrue(*Private::FormatString(TEXT("Nested lasso"), TEXT("Fills the outer ring"), OptionsStr), Built.Covers(FVector2f(25.f, 150.f)));
	bResult &= TestFalse(*Private::FormatString(TEXT("Nested lasso"), TEXT("Leaves the hole empty"), OptionsStr), Built.Covers(FVector2f(75.f, 150.f)));
	bResult &= TestTrue(*Private::FormatString(TEXT("Nested lasso"), TEXT("Fills the island inside the hole"), OptionsStr), Built.Covers(FVector2f(150.f, 150.f)));
	bResult &= Private::TestGeometry(this, Lassos, TEXT("Nested lasso"), Options);
	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleSceneChangeIdTest, "VirtualProduction.Doodle.Primitives.Geometry.ChangeIds", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleSceneChangeIdTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;
	Scene.MarkDirty();

	bool bResult = TestTrue(TEXT("A change gives the scene a change id"), Scene.GetChangeId().IsValid());
	bResult &= TestTrue(TEXT("An unknown change is a geometry change"), Scene.GetGeometryChangeId() == Scene.GetChangeId());

	const FGuid GeometryChangeId = Scene.GetGeometryChangeId();

	Scene.MarkDirty(ESceneChangeType::Transform);
	bResult &= TestTrue(TEXT("A transform change changes the change id"), Scene.GetChangeId() != GeometryChangeId);
	bResult &= TestTrue(TEXT("A transform change keeps the geometry change id"), Scene.GetGeometryChangeId() == GeometryChangeId);

	const FGuid ChangeId = Scene.GetChangeId();

	Scene.MarkDirty(ESceneChangeType::None);
	bResult &= TestTrue(TEXT("No change keeps the change id"), Scene.GetChangeId() == ChangeId);
	bResult &= TestTrue(TEXT("No change keeps the geometry change id"), Scene.GetGeometryChangeId() == GeometryChangeId);

	Scene.MarkDirty(ESceneChangeType::Unknown);
	bResult &= TestTrue(TEXT("An unknown change after a transform change changes the change id"), Scene.GetChangeId() != ChangeId);
	bResult &= TestTrue(TEXT("An unknown change after a transform change changes the geometry change id"), Scene.GetGeometryChangeId() != GeometryChangeId);

	Scene.MarkDirty(ESceneChangeType::Geometry);
	bResult &= TestTrue(TEXT("A geometry change changes the geometry change id"), Scene.GetGeometryChangeId() == Scene.GetChangeId());

	Scene.MarkDirty(ESceneChangeType::Transform | ESceneChangeType::Geometry);
	bResult &= TestTrue(TEXT("A transform and geometry change changes the geometry change id"), Scene.GetGeometryChangeId() == Scene.GetChangeId());

	return bResult;
}

} // Tests
} // UE::Doodle

#endif // WITH_DEV_AUTOMATION_TESTS
