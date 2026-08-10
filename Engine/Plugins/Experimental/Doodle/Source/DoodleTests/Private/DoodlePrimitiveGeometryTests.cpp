// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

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

	auto AddVertex = [&BuiltSize](FVector2f, FLinearColor)->int32
		{
			return BuiltSize.VertexCount++;
		};
	auto AddTriangle = [&BuiltSize](int32, int32, int32)
		{
			++BuiltSize.TriangleCount;
		};

	const FGeometryBuilder GeometryBuilder{
		.AddVertex = AddVertex,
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
					bResult &= TestEqual(Private::FormatString(TEXT("VertexColors"), Desc, OptionsStr), GeometryScene.VertexColors.Num(), GeometryScene.Vertices.Num());
					bResult &= TestEqual(Private::FormatString(TEXT("PrimitiveTriangleStarts"), Desc, OptionsStr), GeometryScene.PrimitiveTriangleStarts.Num(), Primitives.Num());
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
