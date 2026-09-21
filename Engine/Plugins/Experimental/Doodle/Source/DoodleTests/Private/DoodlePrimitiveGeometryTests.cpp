// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/Set.h"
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
#include "Math/Vector2D.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Primitives/DoodleArrow.h"
#include "Primitives/DoodleBrushStyle.h"
#include "Primitives/DoodleEllipse.h"
#include "Primitives/DoodleFreeLine.h"
#include "Primitives/DoodleLasso.h"
#include "Primitives/DoodleLine.h"
#include "Primitives/DoodlePrimitive.h"
#include "Primitives/DoodleRectangle.h"
#include "Primitives/DoodleTriangle.h"
#include "TriangleTypes.h"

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

struct FBuiltGeometry
{
	TArray<FVector2f> Vertices;
	TArray<int32> Indices;

	bool Covers(const FVector2f& InPoint) const
	{
		for (int32 Index = 0; Index + 2 < Indices.Num(); Index += 3)
		{
			const UE::Geometry::FTriangle2f Triangle(Vertices[Indices[Index]], Vertices[Indices[Index + 1]], Vertices[Indices[Index + 2]]);
			if (!FMath::IsNearlyZero(Triangle.Area()) && Triangle.IsInsideOrOn(InPoint))
			{
				return true;
			}
		}
		return false;
	}

	/** Returns the area of the built geometry by adding the area of all the triangles */
	float GetArea() const
	{
		float TotalCross = 0.f;
		for (int32 Index = 0; Index + 2 < Indices.Num(); Index += 3)
		{
			const FVector2f& A = Vertices[Indices[Index]];
			const FVector2f& B = Vertices[Indices[Index + 1]];
			const FVector2f& C = Vertices[Indices[Index + 2]];
			TotalCross += FMath::Abs(FVector2f::CrossProduct(B - A, C - A));
		}
		return TotalCross * 0.5f;
	}
};

/** Builds the geometry of every given primitive and returns what got built */
template<typename InPrimitivesType>
FBuiltGeometry BuildGeometryData(const InPrimitivesType& InPrimitives, const FGeometryOptions& InOptions)
{
	FBuiltGeometry Built;

	auto AddVertex = [&Built](FVector2f InPoint)->int32
		{
			return Built.Vertices.Add(InPoint);
		};
	auto SetVertexGroup = [](EVertexGroup)
		{
		};
	auto AddTriangle = [&Built](int32 InIndex0, int32 InIndex1, int32 InIndex2)
		{
			Built.Indices.Append({ InIndex0, InIndex1, InIndex2 });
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

	return Built;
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
	FDoodleFreeLines SinglePointLine;
	SinglePointLine.AddFreeLine({
		.Points =
			{
				FVector2f(25.f, 25.f)
			},
		.BrushStyle =
			{
				.Size = SinglePointBrushSize
			},
	});

	const FGeometrySize CapGeometrySize = GetRoundCapGeometrySize(SinglePointBrushSize * 0.5f);
	bResult &= TestTrue(TEXT("Round cap of the test brush size has geometry"), CapGeometrySize.VertexCount > 0 && CapGeometrySize.TriangleCount > 0);

	Private::ForEachGeometryOption(
		[&bResult, &SinglePointLine, &CapGeometrySize, this](const FGeometryOptions& InOptions)
		{
			const FGeometrySize GeometrySize = GetGeometrySize(SinglePointLine, InOptions);
			const FString OptionsStr = Private::ToString(InOptions);

			bResult &= TestEqual(Private::FormatString(TEXT("Single Point FreeLine"), TEXT("GetGeometrySize vertex count is two round caps"), OptionsStr), GeometrySize.VertexCount, CapGeometrySize.VertexCount * 2);
			bResult &= TestEqual(Private::FormatString(TEXT("Single Point FreeLine"), TEXT("GetGeometrySize triangle count is two round caps"), OptionsStr), GeometrySize.TriangleCount, CapGeometrySize.TriangleCount * 2);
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
		.Points = Points,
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
			const Private::FBuiltGeometry Built = Private::BuildGeometryData(FreeLines, InOptions);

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
		.Points = Points,
		.BrushStyle =
			{
				.Size = BrushSize
			},
	});

	bool bResult = true;

	FGeometryOptions Options;

	Options.bPreview = true;
	const Private::FBuiltGeometry PreviewGeometry = Private::BuildGeometryData(FreeLines, Options);

	Options.bPreview = false;
	const Private::FBuiltGeometry CommittedGeometry = Private::BuildGeometryData(FreeLines, Options);

	bResult &= TestTrue(TEXT("Preview geometry covers the intersection"), PreviewGeometry.Covers(Intersection));
	bResult &= TestTrue(TEXT("Committed geometry covers the intersection"), CommittedGeometry.Covers(Intersection));

	// Offsetting the path is what sets the committed width, so it has to land on the same brush size the polyline draws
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

	bResult &= TestLessThan(TEXT("Committed geometry stops counting the intersection twice"), CommittedGeometry.GetArea(), PreviewGeometry.GetArea());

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
		.Points = Points,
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
			const Private::FBuiltGeometry Built = Private::BuildGeometryData(FreeLines, InOptions);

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
		.Points = { Apex, Apex, Apex },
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
							bResult &= TestLessEqual(*Private::FormatString(TEXT("Vertices"), Desc, OptionsStr), GeometryScene.Vertices.Num(), GeometrySize.VertexCount);
							bResult &= TestLessEqual(*Private::FormatString(TEXT("Triangles"), Desc, OptionsStr), GeometryScene.Triangles.Num(), GeometrySize.TriangleCount);
						}
						break;

					case EGeometrySizeBound::Exact:
						{
							constexpr const TCHAR* Desc  = TEXT("Actual count matches estimated count");
							bResult &= TestEqual(*Private::FormatString(TEXT("Vertices"), Desc, OptionsStr), GeometryScene.Vertices.Num(), GeometrySize.VertexCount);
							bResult &= TestEqual(*Private::FormatString(TEXT("Triangles"), Desc, OptionsStr), GeometryScene.Triangles.Num(), GeometrySize.TriangleCount);
						}
						break;

					default:
						break;
					}

					constexpr const TCHAR* Desc = TEXT("Actual count matches the expected count");
					bResult &= TestEqual(Private::FormatString(TEXT("PrimitiveTriangleStarts"), Desc, OptionsStr), GeometryScene.PrimitiveTriangleStarts.Num(), Primitives.Num());
					bResult &= TestEqual(Private::FormatString(TEXT("VertexColors"), Desc, OptionsStr), GeometryScene.VertexColors.Num(), GeometryScene.Vertices.Num());

					// Test that vertex color groups are together (Stroke first then Fill)
					for (int32 PrimitiveIndex = 0; PrimitiveIndex < GeometryScene.PrimitiveVertexStarts.Num(); ++PrimitiveIndex)
					{
						const int32 VertexStart = GeometryScene.PrimitiveVertexStarts[PrimitiveIndex];
						const int32 VertexEnd = GeometryScene.PrimitiveVertexStarts.IsValidIndex(PrimitiveIndex + 1)
							? GeometryScene.PrimitiveVertexStarts[PrimitiveIndex + 1]
							: GeometryScene.Vertices.Num();

						const FVertexColors VertexColors = Invoke(Primitives.GetVertexColorsFunction(PrimitiveIndex), InScene, Primitives.Indices[PrimitiveIndex]);

						EVertexGroup VertexGroup = EVertexGroup::Stroke;
						bool bColorsMatch = true;

						const TMap<EVertexGroup, FLinearColor> VertexColorMap =
							{
								{ EVertexGroup::Stroke, VertexColors.Stroke },
								{ EVertexGroup::Fill, VertexColors.Fill },
							};

						for (int32 VertexIndex = VertexStart; VertexIndex < VertexEnd; ++VertexIndex)
						{
							const FLinearColor& Color = GeometryScene.VertexColors[VertexIndex];

							if (VertexGroup == EVertexGroup::Stroke && Color != VertexColors.Stroke)
							{
								VertexGroup = EVertexGroup::Fill;
							}

							if (Color != VertexColorMap[VertexGroup])
							{
								bColorsMatch = false;
								break;
							}
						}

						bResult &= TestTrue(*Private::FormatString(TEXT("VertexColors"), TEXT("Primitive's colors are grouped by stroke then fill."), OptionsStr), bColorsMatch);
					}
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

	FGeometryPrimitives Primitives;
	GatherGeometryScenePrimitives(Primitives, Scene);

	const FGeometryOptions Options;

	FGeometryCache Cache;
	FGeometryScene GeometryScene;
	BuildGeometryScene(GeometryScene, Cache, Primitives, Scene, Options);

	bool bResult = TestGreaterThan(TEXT("Scene built vertices to offset"), GeometryScene.Vertices.Num(), 0);

	TArray<uint32> GeometryHashes;
	GeometryHashes.Reserve(Cache.Entries.Num());
	for (const FGeometryPrimitiveCache& Entry : Cache.Entries)
	{
		GeometryHashes.Add(Entry.GeometryHash);
	}

	const FGeometryScene BuiltScene = GeometryScene;

	TSet<FGuid> PrimitiveIds;
	ForEachPrimitiveDescs(Scene,
		[&PrimitiveIds](const FDoodlePrimitiveDescs& InDescs)
		{
			for (const FGuid& PrimitiveId : InDescs.GetPrimitiveIds())
			{
				PrimitiveIds.Add(PrimitiveId);
			}
		});

	// Offset primitives. The expectation is that this does not change geometry hashes and only the geometry scene vertices are offset by this amount.
	const FVector2f Offset(13.f, -7.f);
	bResult &= TestTrue(TEXT("Every primitive was offset"), OffsetPrimitives(Scene, PrimitiveIds, Offset));

	BuildGeometryScene(GeometryScene, Cache, Primitives, Scene, Options);

	bResult &= TestEqual(TEXT("Rebuild keeps the vertex count"), GeometryScene.Vertices.Num(), BuiltScene.Vertices.Num());
	bResult &= TestEqual(TEXT("Rebuild keeps the triangle count"), GeometryScene.Triangles.Num(), BuiltScene.Triangles.Num());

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

	const int32 VertexCount = FMath::Min(GeometryScene.Vertices.Num(), BuiltScene.Vertices.Num());
	for (int32 VertexIndex = 0; VertexIndex < VertexCount; ++VertexIndex)
	{
		bResult &= TestTrue(*FString::Printf(TEXT("Vertex %d moved by the offset"), VertexIndex)
			, GeometryScene.Vertices[VertexIndex].Equals(BuiltScene.Vertices[VertexIndex] + Offset));
	}

	const int32 BoxCount = FMath::Min(GeometryScene.PrimitiveBoundingBoxes.Num(), BuiltScene.PrimitiveBoundingBoxes.Num());
	for (int32 BoxIndex = 0; BoxIndex < BoxCount; ++BoxIndex)
	{
		const FBox2f& Box = GeometryScene.PrimitiveBoundingBoxes[BoxIndex];
		const FBox2f& BuiltBox = BuiltScene.PrimitiveBoundingBoxes[BoxIndex];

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

} // Tests
} // UE::Doodle

#endif // WITH_DEV_AUTOMATION_TESTS
