// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CharacterTattooBuilderTestUtils.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderUtils.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderTriangleTree.h"
#include "VectorTypes.h"

// Core runtime math shared by the UV transfer and the stamps: uv_audit (Geometry), ported from the prototype, and the triangle tree.

namespace UE::CharacterEditTools::Tattoo::Tests::Core
{
	namespace Geometry = UE::CharacterEditTools::Tattoo::Geometry;
	namespace UVUtils = UE::CharacterEditTools::Tattoo::UVUtils;

	bool NearlyEqual(const FVector2d& InA, const FVector2d& InB, double InTolerance)
	{
		return FMath::Abs(InA.X - InB.X) <= InTolerance && FMath::Abs(InA.Y - InB.Y) <= InTolerance;
	}

	/** Exhaustive reference of FCharacterTattooBuilderTriangleTree::Query: every triangle whose bounds overlap [InLow, InHigh], ascending. */
	TArray<int32> ExhaustiveQuery(TConstArrayView<FVector3d> InVertices, TConstArrayView<int32> InIndices, const FVector3d& InLow, const FVector3d& InHigh)
	{
		TArray<int32> Result;
		for (int32 Triangle = 0; Triangle < InIndices.Num() / 3; ++Triangle)
		{
			const FVector3d& A = InVertices[InIndices[Triangle * 3]];
			const FVector3d& B = InVertices[InIndices[Triangle * 3 + 1]];
			const FVector3d& C = InVertices[InIndices[Triangle * 3 + 2]];
			const FVector3d Min = A.ComponentMin(B).ComponentMin(C);
			const FVector3d Max = A.ComponentMax(B).ComponentMax(C);
			if (Max.X >= InLow.X && Min.X <= InHigh.X && Max.Y >= InLow.Y && Min.Y <= InHigh.Y && Max.Z >= InLow.Z && Min.Z <= InHigh.Z)
			{
				Result.Add(Triangle);
			}
		}
		return Result;
	}

	/** Random triangles (2D in the Z = 0 plane when !bIn3D) against random boxes: the tree answers like the exhaustive search. */
	void RunRandomQueries(FAutomationTestBase& InTest, int32 InSeed, bool bIn3D)
	{
		const TCHAR* Label = bIn3D ? TEXT("3D") : TEXT("2D");
		FRandomStream Random(InSeed);
		auto RandomPoint = [&Random, bIn3D](double InCenterRange, double InSpread, const FVector3d& InAround)
		{
			FVector3d Point = InAround + FVector3d(Random.FRandRange(-InSpread, InSpread), Random.FRandRange(-InSpread, InSpread), bIn3D ? Random.FRandRange(-InSpread, InSpread) : 0.0);
			if (InCenterRange > 0.0)
			{
				Point = FVector3d(Random.FRandRange(-InCenterRange, InCenterRange), Random.FRandRange(-InCenterRange, InCenterRange), bIn3D ? Random.FRandRange(-InCenterRange, InCenterRange) : 0.0);
			}
			return Point;
		};

		TArray<FVector3d> Vertices;
		for (int32 Triangle = 0; Triangle < 257; ++Triangle)
		{
			const FVector3d Corner = RandomPoint(100.0, 0.0, FVector3d::ZeroVector);
			Vertices.Add(Corner);
			Vertices.Add(RandomPoint(0.0, 10.0, Corner));
			Vertices.Add(RandomPoint(0.0, 10.0, Corner));
		}
		TArray<int32> Indices;
		for (int32 Corner = 0; Corner < Vertices.Num(); ++Corner)
		{
			Indices.Add(Corner);
		}
		FCharacterTattooBuilderTriangleTree Tree;
		if (bIn3D)
		{
			Tree.Build(Vertices, /*InIndices*/ {});
		}
		else
		{
			TArray<FVector2d> UVs;
			for (const FVector3d& Vertex : Vertices)
			{
				UVs.Add(FVector2d(Vertex.X, Vertex.Y));
			}
			Tree.Build(UVs, /*InIndices*/ {});
		}
		InTest.TestFalse(FString::Printf(TEXT("%s: the tree is built"), Label), Tree.IsEmpty());

		int32 Mismatches = 0;
		int32 NonEmpty = 0;
		for (int32 Query = 0; Query < 120; ++Query)
		{
			const FVector3d Low = RandomPoint(110.0, 0.0, FVector3d::ZeroVector);
			const FVector3d High = Low + FVector3d(Random.FRandRange(0.0, 40.0), Random.FRandRange(0.0, 40.0), bIn3D ? Random.FRandRange(0.0, 40.0) : 0.0);
			const TArray<int32> Expected = ExhaustiveQuery(Vertices, Indices, Low, High);
			const TArray<int32> Found = bIn3D ? Tree.Query(Low, High) : Tree.Query(FVector2d(Low.X, Low.Y), FVector2d(High.X, High.Y));
			Mismatches += Found != Expected ? 1 : 0;
			NonEmpty += Expected.IsEmpty() ? 0 : 1;
		}
		InTest.TestEqual(FString::Printf(TEXT("%s: queries equal the exhaustive search (sorted)"), Label), Mismatches, 0);
		InTest.TestTrue(FString::Printf(TEXT("%s: the random queries hit triangles (%d of 120)"), Label, NonEmpty), NonEmpty > 10);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderCoreGeometryClipAndMapTest, "CharacterCreationTools.TattooBuilder.Core.Geometry.ClipAndMap",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderCoreGeometryClipAndMapTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests::Core;

	// Cross and area.
	TestEqual(TEXT("Orient of a CCW unit triangle is 1"), UE::Geometry::Orient(FVector2d(0, 0), FVector2d(1, 0), FVector2d(0, 1)), 1.0);
	TestEqual(TEXT("Orient of a CW unit triangle is -1"), UE::Geometry::Orient(FVector2d(0, 0), FVector2d(0, 1), FVector2d(1, 0)), -1.0);
	const FVector2d Square[] = { FVector2d(0, 0), FVector2d(1, 0), FVector2d(1, 1), FVector2d(0, 1) };
	TestEqual(TEXT("Unit square area"), Geometry::PolygonArea(Square), 1.0);
	const FVector2d ReversedSquare[] = { FVector2d(0, 1), FVector2d(1, 1), FVector2d(1, 0), FVector2d(0, 0) };
	TestEqual(TEXT("Area is unsigned"), Geometry::PolygonArea(ReversedSquare), 1.0);
	TestEqual(TEXT("Fewer than 3 points have no area"), Geometry::PolygonArea(TConstArrayView<FVector2d>(Square, 2)), 0.0);

	const FVector2d Unit[] = { FVector2d(0, 0), FVector2d(1, 0), FVector2d(0, 1) };
	TArray<FVector2d> Polygon;

	// Inside: the subject survives unchanged (no dedupe, same order).
	const FVector2d Small[] = { FVector2d(0.1, 0.1), FVector2d(0.3, 0.1), FVector2d(0.1, 0.3) };
	Geometry::ClipConvex(Small, Unit, Polygon);
	TestTrue(TEXT("Inside: subject unchanged"), Polygon.Num() == 3 && Polygon[0] == Small[0] && Polygon[1] == Small[1] && Polygon[2] == Small[2]);

	const FVector2d CollinearStartClip[] = { FVector2d(0, 0), FVector2d(0.5, 0), FVector2d(1, 0), FVector2d(1, 1), FVector2d(0, 1) };
	const FVector2d InnerSquare[] = { FVector2d(0.2, 0.2), FVector2d(0.8, 0.2), FVector2d(0.8, 0.8), FVector2d(0.2, 0.8) };
	Geometry::ClipConvex(InnerSquare, CollinearStartClip, Polygon);
	TestTrue(TEXT("Collinear first clip vertices retain the polygon winding"), FMath::IsNearlyEqual(Geometry::PolygonArea(Polygon), 0.36, 1e-15));

	// Containing: clipping a big triangle by a small one gives the small one's area.
	const FVector2d Big[] = { FVector2d(-1, -1), FVector2d(3, -1), FVector2d(-1, 3) };
	Geometry::ClipConvex(Big, Small, Polygon);
	TestTrue(TEXT("Containing: area of the clip triangle"), FMath::IsNearlyEqual(Geometry::PolygonArea(Polygon), 0.02, 1e-15));

	// Outside: nothing left.
	const FVector2d Far[] = { FVector2d(2, 2), FVector2d(3, 2), FVector2d(2, 3) };
	Geometry::ClipConvex(Far, Unit, Polygon);
	TestTrue(TEXT("Outside: empty"), Polygon.IsEmpty());

	// Partial overlap: x + y <= 1 and y <= x is the triangle (0,0) (1,0) (.5,.5), whatever the clip winding.
	const FVector2d Lower[] = { FVector2d(0, 0), FVector2d(1, 0), FVector2d(1, 1) };
	const FVector2d LowerCW[] = { FVector2d(0, 0), FVector2d(1, 1), FVector2d(1, 0) };
	Geometry::ClipConvex(Unit, Lower, Polygon);
	TestTrue(TEXT("Partial overlap area (CCW clip)"), FMath::IsNearlyEqual(Geometry::PolygonArea(Polygon), 0.25, 1e-15));
	bool bHasApex = false;
	for (const FVector2d& Point : Polygon)
	{
		bHasApex |= NearlyEqual(Point, FVector2d(0.5, 0.5), 1e-15);
	}
	TestTrue(TEXT("Partial overlap has the intersection corner (.5,.5)"), bHasApex);
	Geometry::ClipConvex(Unit, LowerCW, Polygon);
	TestTrue(TEXT("Partial overlap area (CW clip)"), FMath::IsNearlyEqual(Geometry::PolygonArea(Polygon), 0.25, 1e-15));

	// Touching along an edge: the inclusive >= 0 rule keeps the shared edge, but there is no area.
	const FVector2d Upper[] = { FVector2d(1, 0), FVector2d(1, 1), FVector2d(0, 1) };
	Geometry::ClipConvex(Unit, Upper, Polygon);
	TestTrue(TEXT("Touching: shared edge points kept"), Polygon.Num() >= 2);
	TestTrue(TEXT("Touching: no area"), Geometry::PolygonArea(Polygon) < 1e-12);

	// Degenerate clip (collinear): no area survives.
	const FVector2d Line[] = { FVector2d(0, 0), FVector2d(0.5, 0.5), FVector2d(1, 1) };
	Geometry::ClipConvex(Unit, Line, Polygon);
	TestTrue(TEXT("Degenerate clip: no area"), Geometry::PolygonArea(Polygon) < 1e-12);
	Geometry::ClipConvex(Line, Unit, Polygon);
	TestTrue(TEXT("Degenerate subject: no area"), Geometry::PolygonArea(Polygon) < 1e-12);

	// MapBarycentric (uv_audit.mapped): corners map exactly, and the hand-computed interior point.
	const FVector2d Dst[3] = { FVector2d(0, 0), FVector2d(1, 0), FVector2d(0, 1) };
	const FVector2d Src[3] = { FVector2d(0.2, 0.3), FVector2d(0.6, 0.3), FVector2d(0.2, 0.9) };
	for (int32 Corner = 0; Corner < 3; ++Corner)
	{
		TestTrue(FString::Printf(TEXT("Corner %d maps to its source corner"), Corner), NearlyEqual(Geometry::MapBarycentric(Dst[Corner], Dst, Src), Src[Corner], 1e-15));
	}
	// w = (.25, .5, .25) at (.5, .25).
	TestTrue(TEXT("Interior point maps by its barycentric weights"), NearlyEqual(Geometry::MapBarycentric(FVector2d(0.5, 0.25), Dst, Src), FVector2d(0.4, 0.45), 1e-15));
	// Affine outside the triangle too (the formula extrapolates).
	TestTrue(TEXT("Extrapolates affinely"), NearlyEqual(Geometry::MapBarycentric(FVector2d(1, 1), Dst, Src), FVector2d(0.6, 0.9), 1e-15));
	// Orientation of Dst does not matter.
	const FVector2d DstCW[3] = { FVector2d(0, 0), FVector2d(0, 1), FVector2d(1, 0) };
	const FVector2d SrcCW[3] = { Src[0], Src[2], Src[1] };
	TestTrue(TEXT("Clockwise destination maps the same"), NearlyEqual(Geometry::MapBarycentric(FVector2d(0.5, 0.25), DstCW, SrcCW), FVector2d(0.4, 0.45), 1e-15));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderCoreGeometryOverlapsTest, "CharacterCreationTools.TattooBuilder.Core.Geometry.Overlaps",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderCoreGeometryOverlapsTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests::Core;
	TArray<UVUtils::FUVOverlap> Overlaps;

	// Agreeing duplicates (native Surface.UVAmbiguity): one overlap, no source disagreement.
	TArray<FVector2d> Target = { FVector2d(0, 0), FVector2d(0.5, 0), FVector2d(0, 0.5), FVector2d(0, 0), FVector2d(0.5, 0), FVector2d(0, 0.5) };
	TArray<FVector2d> Source = Target;
	UVUtils::FindUVOverlaps(Source, Target, Overlaps);
	if (TestEqual(TEXT("Agreeing duplicates: one overlap"), Overlaps.Num(), 1))
	{
		TestEqual(TEXT("Agreeing duplicates: pair (0, 1)"), Overlaps[0].TriangleA * 10 + Overlaps[0].TriangleB, 1);
		TestTrue(TEXT("Agreeing duplicates: area .125"), FMath::IsNearlyEqual(Overlaps[0].Area, 0.125, 1e-15));
		TestTrue(TEXT("Agreeing duplicates: sources agree"), Overlaps[0].MaxSourceDisagreement <= 1e-12);
		TestTrue(TEXT("Agreeing duplicates: source bounds"), NearlyEqual(Overlaps[0].SourceBounds.Min, FVector2d(0, 0), 1e-15) && NearlyEqual(Overlaps[0].SourceBounds.Max, FVector2d(0.5, 0.5), 1e-15));
	}

	// Conflicting sources (foot-style): the same overlap, disagreement .4 and bounds over both source triangles.
	for (int32 Index = 3; Index < 6; ++Index)
	{
		Source[Index] += FVector2d(0.4, 0.4);
	}
	UVUtils::FindUVOverlaps(Source, Target, Overlaps);
	if (TestEqual(TEXT("Conflicting sources: one overlap"), Overlaps.Num(), 1))
	{
		TestTrue(TEXT("Conflicting sources: disagreement .4"), FMath::IsNearlyEqual(Overlaps[0].MaxSourceDisagreement, 0.4, 1e-12));
		TestTrue(TEXT("Conflicting sources: bounds cover both sources"),
			NearlyEqual(Overlaps[0].SourceBounds.Min, FVector2d(0, 0), 1e-12) && NearlyEqual(Overlaps[0].SourceBounds.Max, FVector2d(0.9, 0.9), 1e-12));
	}

	// A cut along a shared body edge (two triangles of a quad) touches but has no positive-area overlap.
	Target = { FVector2d(0, 0), FVector2d(1, 0), FVector2d(0, 1), FVector2d(1, 0), FVector2d(1, 1), FVector2d(0, 1) };
	Source = Target;
	for (int32 Index = 3; Index < 6; ++Index)
	{
		Source[Index] = Source[Index] * 0.2 + FVector2d(0.6, 0.6);
	}
	UVUtils::FindUVOverlaps(Source, Target, Overlaps);
	TestEqual(TEXT("Shared edge: no overlap"), Overlaps.Num(), 0);

	// Degenerate target triangles are ignored; disjoint triangles give nothing.
	Target = { FVector2d(0, 0), FVector2d(0.5, 0), FVector2d(0, 0.5), FVector2d(0, 0), FVector2d(0.25, 0), FVector2d(0.5, 0),
		FVector2d(0.6, 0.6), FVector2d(0.9, 0.6), FVector2d(0.6, 0.9) };
	Source = Target;
	UVUtils::FindUVOverlaps(Source, Target, Overlaps);
	TestEqual(TEXT("Degenerate and disjoint: no overlap"), Overlaps.Num(), 0);

	// Three stacked triangles: every pair, sorted; a sliver below 1e-12 is not an overlap.
	Target = { FVector2d(0.1, 0.1), FVector2d(0.3, 0.1), FVector2d(0.1, 0.3), FVector2d(0.1, 0.1), FVector2d(0.3, 0.1), FVector2d(0.1, 0.3),
		FVector2d(0.15, 0.12), FVector2d(0.25, 0.12), FVector2d(0.15, 0.2) };
	Source = Target;
	UVUtils::FindUVOverlaps(Source, Target, Overlaps);
	if (TestEqual(TEXT("Stacked: three pairs"), Overlaps.Num(), 3))
	{
		TestTrue(TEXT("Stacked: pairs sorted (0,1) (0,2) (1,2)"), Overlaps[0].TriangleA == 0 && Overlaps[0].TriangleB == 1 && Overlaps[1].TriangleA == 0
			&& Overlaps[1].TriangleB == 2 && Overlaps[2].TriangleA == 1 && Overlaps[2].TriangleB == 2);
		TestTrue(TEXT("Stacked: area of the small triangle"), FMath::IsNearlyEqual(Overlaps[1].Area, 0.5 * 0.1 * 0.08, 1e-12));
	}
	Target = { FVector2d(0, 0), FVector2d(0.5, 0), FVector2d(0, 0.5), FVector2d(0.5 - 1e-7, 0), FVector2d(0.6, 0), FVector2d(0.5 - 1e-7, 1e-6) };
	Source = Target;
	UVUtils::FindUVOverlaps(Source, Target, Overlaps);
	TestEqual(TEXT("Sliver below 1e-12 is not an overlap"), Overlaps.Num(), 0);

	// Triangles spanning grid cells are paired once.
	Target = { FVector2d(0.0, 0.0), FVector2d(0.9, 0.0), FVector2d(0.0, 0.9), FVector2d(0.05, 0.05), FVector2d(0.8, 0.05), FVector2d(0.05, 0.8) };
	Source = Target;
	UVUtils::FindUVOverlaps(Source, Target, Overlaps);
	TestEqual(TEXT("Multi-cell triangles: one overlap"), Overlaps.Num(), 1);

	// Out-of-atlas triangles use the bounded-cell fallback without dropping real overlaps.
	Target = { FVector2d(0, 0), FVector2d(100, 0), FVector2d(0, 100), FVector2d(0, 0), FVector2d(100, 0), FVector2d(0, 100) };
	Source = Target;
	UVUtils::FindUVOverlaps(Source, Target, Overlaps);
	TestTrue(TEXT("Large UV triangles overlap without a grid-sized allocation"), Overlaps.Num() == 1 && FMath::IsNearlyEqual(Overlaps[0].Area, 5000.0, 1e-9));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderCoreTriangleTreeRandomQueriesTest, "CharacterCreationTools.TattooBuilder.Core.TriangleTree.RandomQueries",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderCoreTriangleTreeRandomQueriesTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::Core;

	// 257 random triangles, 120 random boxes, seed 1049.
	RunRandomQueries(*this, 1049, /*bIn3D*/ false);
	RunRandomQueries(*this, 1049, /*bIn3D*/ true);

	// Indexed mesh: the synthetic grid finds every triangle touching a box.
	const UCharacterTattooBuilderSurfaceData* Grid = MakeGridSurfaceData(6, 6, 5.f, true);
	TArray<FVector3d> Positions;
	for (const FVector3f& P : Grid->Positions)
	{
		Positions.Add(FVector3d(P));
	}
	FCharacterTattooBuilderTriangleTree Tree;
	Tree.Build(Grid->Positions, Grid->Indices);
	const FVector3d Low(-2.5, -2.5, -1.0);
	const FVector3d High(2.5, 2.5, 1.0);
	TestTrue(TEXT("Grid: query equals the exhaustive search"), Tree.Query(Low, High) == ExhaustiveQuery(Positions, Grid->Indices, Low, High));
	TestFalse(TEXT("Grid: centre box hits triangles"), Tree.Query(Low, High).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderCoreTriangleTreeDegenerateTest, "CharacterCreationTools.TattooBuilder.Core.TriangleTree.Degenerate",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderCoreTriangleTreeDegenerateTest::RunTest(const FString& Parameters)
{
	FCharacterTattooBuilderTriangleTree Empty;
	Empty.Build(TConstArrayView<FVector2d>(), /*InIndices*/ {});
	TestTrue(TEXT("Empty tree is empty"), Empty.IsEmpty());
	TestTrue(TEXT("Empty tree answers nothing"), Empty.Query(FVector2d(0, 0), FVector2d(1, 1)).IsEmpty());

	// Triangle 1 is a point at (1, 1).
	const TArray<FVector2d> UVs = { FVector2d(0, 0), FVector2d(1, 0), FVector2d(1, 1), FVector2d(-2, -2), FVector2d(-1, -2), FVector2d(-1, -1) };
	const TArray<int32> Indices = { 0, 1, 2, 2, 2, 2, 3, 4, 5 };
	FCharacterTattooBuilderTriangleTree Tree;
	Tree.Build(UVs, Indices);
	TestTrue(TEXT("A point query touching a triangle corner and a point triangle finds both, sorted"), Tree.Query(FVector2d(1, 1), FVector2d(1, 1)) == TArray<int32>({ 0, 1 }));
	TestTrue(TEXT("Touching on one axis only is not enough"), Tree.Query(FVector2d(1.5, 0.5), FVector2d(2, 0.75)).IsEmpty());
	TestTrue(TEXT("Inclusive lower edge"), Tree.Query(FVector2d(-3, -3), FVector2d(-2, -2)) == TArray<int32>({ 2 }));
	TestTrue(TEXT("Everything"), Tree.Query(FVector2d(-10, -10), FVector2d(10, 10)) == TArray<int32>({ 0, 1, 2 }));

	// All-identical point triangles: every one found.
	const TArray<FVector2d> Same = { FVector2d(0.5, 0.5) };
	TArray<int32> SameIndices;
	SameIndices.Init(0, 40 * 3);
	FCharacterTattooBuilderTriangleTree SameTree;
	SameTree.Build(Same, SameIndices);
	TestEqual(TEXT("Identical point triangles: all found"), SameTree.Query(FVector2d(0.5, 0.5), FVector2d(0.5, 0.5)).Num(), 40);

	// 3D: a flat triangle is found by a box touching its plane, missed just above, and found there with an expansion.
	const TArray<FVector3d> Flat = { FVector3d(0, 0, 0), FVector3d(1, 0, 0), FVector3d(1, 1, 0) };
	FCharacterTattooBuilderTriangleTree FlatTree;
	FlatTree.Build(Flat, /*InIndices*/ {});
	TestTrue(TEXT("Flat triangle touched by its plane"), FlatTree.Query(FVector3d(0.5, 0.5, 0), FVector3d(2, 2, 1)) == TArray<int32>({ 0 }));
	TestTrue(TEXT("Flat triangle missed just above"), FlatTree.Query(FVector3d(0.5, 0.5, 1e-9), FVector3d(2, 2, 1)).IsEmpty());
	FCharacterTattooBuilderTriangleTree ExpandedTree;
	ExpandedTree.Build(Flat, /*InIndices*/ {}, /*InExpand*/ 1e-7);
	TestTrue(TEXT("Expanded flat triangle found just above"), ExpandedTree.Query(FVector3d(0.5, 0.5, 1e-9), FVector3d(2, 2, 1)) == TArray<int32>({ 0 }));
	TArray<int32> RayHits;
	ExpandedTree.QueryRay(FVector3d(0.5, 0.25, 1), FVector3d(0, 0, -1), RayHits);
	TestTrue(TEXT("A ray through the triangle box finds it"), RayHits == TArray<int32>({ 0 }));
	ExpandedTree.QueryRay(FVector3d(0.5, 0.25, 1), FVector3d(0, 0, 1), RayHits);
	TestTrue(TEXT("A ray pointing away misses it"), RayHits.IsEmpty());

	// A non-representable point far from the origin is still found exactly (node boxes stay conservative).
	const FVector3d Odd(12345.1, -6789.2, 0.3);
	const TArray<FVector3d> OddVertices = { Odd, FVector3d(0, 0, 0), FVector3d(1, 0, 0), FVector3d(1, 1, 0) };
	FCharacterTattooBuilderTriangleTree OddTree;
	OddTree.Build(OddVertices, { 0, 0, 0, 1, 2, 3 });
	TestTrue(TEXT("Non-representable point is found exactly"), OddTree.Query(Odd, Odd) == TArray<int32>({ 0 }));

	// An out-of-range corner indexes the triangle as a point at the origin.
	FCharacterTattooBuilderTriangleTree BrokenTree;
	BrokenTree.Build(Flat, { 0, 1, 7 });
	TestTrue(TEXT("Out-of-range corner: indexed at the origin"), BrokenTree.Query(FVector3d(-1e-3), FVector3d(1e-3)) == TArray<int32>({ 0 }));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
