// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodlePrimitiveTestUtils.h"
#include "Containers/UnrealString.h"
#include "Math/UnrealMathUtility.h"
#include "Primitives/DoodleArrow.h"
#include "Primitives/DoodleBrushStyle.h"
#include "Primitives/DoodleEllipse.h"
#include "Primitives/DoodleFreeLine.h"
#include "Primitives/DoodleLasso.h"
#include "Primitives/DoodleLine.h"
#include "Primitives/DoodleRectangle.h"
#include "Primitives/DoodleSceneTransform.h"
#include "Primitives/DoodleTriangle.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif // WITH_DEV_AUTOMATION_TESTS

namespace UE::Doodle
{
namespace Tests
{
namespace Private
{
namespace
{

/** Test Brush Sizes */
constexpr float ZeroBrushSize   = 0.f;
constexpr float NormalBrushSize = 8.f;
constexpr float LargeBrushSize  = 64.f;

FBrushStyle MakeBrushStyle(float InBrushSize)
{
	return
	{
		.Size = InBrushSize,
	};
}

} // Anonymous namespace
} // Private

int32 CountFromKey(int32 InKey)
{
	return 2 + (InKey & 0xF);
}

void FromKey(float& Out, int32 InKey)
{
	Out = static_cast<float>(InKey);
}

void FromKey(uint32& Out, int32 InKey)
{
	Out = static_cast<uint32>(InKey);
}

void FromKey(FLinearColor& Out, int32 InKey)
{
	const float Value = static_cast<float>(InKey);
	Out = FLinearColor(Value, Value, Value, Value);
}

void FromKey(FVector2f& Out, int32 InKey)
{
	Out = FVector2f(static_cast<float>(InKey), static_cast<float>(InKey));
}

int32 ToKey(const FVector2f& In)
{
	return FMath::RoundToInt(In.X);
}

void FromKey(FBrushStyle& Out, int32 InKey)
{
	FromKey(Out.Size, InKey);
	FromKey(Out.Color, InKey);
}

void FromKey(FPrimitiveDesc& Out, int32 InKey)
{
	FromKey(Out.DrawOrder, InKey);
}

void FromKey(FPrimitiveSceneTransform& Out, int32 InKey)
{
	FromKey(Out.Offset, InKey);
}

FLine MakeLine(int32 InKey)
{
	FLine Line;
	FromKey(Line.Start, InKey);
	FromKey(Line.End, InKey);
	FromKey(Line.BrushStyle, InKey);
	FromKey(Line.Desc, InKey);
	FromKey(Line.SceneTransform, InKey);
	return Line;
}

FFreeLine MakeFreeLine(int32 InKey)
{
	FFreeLine FreeLine;

	const int32 PointCount = CountFromKey(InKey);
	FreeLine.Points.Reserve(PointCount);

	for (int32 PointIndex = 0; PointIndex < PointCount; ++PointIndex)
	{
		FVector2f Point;
		FromKey(Point, InKey);
		FreeLine.Points.Add(Point);
	}

	FromKey(FreeLine.BrushStyle, InKey);
	FromKey(FreeLine.Desc, InKey);
	FromKey(FreeLine.SceneTransform, InKey);
	return FreeLine;
}

FLasso MakeLasso(int32 InKey)
{
	FLasso Lasso;

	const int32 PointCount = CountFromKey(InKey);
	Lasso.Points.Reserve(PointCount);

	for (int32 PointIndex = 0; PointIndex < PointCount; ++PointIndex)
	{
		FVector2f Point;
		FromKey(Point, InKey);
		Lasso.Points.Add(Point);
	}

	FromKey(Lasso.FillOpacity, InKey);
	FromKey(Lasso.BrushStyle, InKey);
	FromKey(Lasso.Desc, InKey);
	FromKey(Lasso.SceneTransform, InKey);
	return Lasso;
}

FRectangle MakeRectangle(int32 InKey)
{
	FRectangle Rectangle;
	FromKey(Rectangle.Point, InKey);
	FromKey(Rectangle.Size, InKey);
	FromKey(Rectangle.FillOpacity, InKey);
	FromKey(Rectangle.BrushStyle, InKey);
	FromKey(Rectangle.Desc, InKey);
	FromKey(Rectangle.SceneTransform, InKey);
	return Rectangle;
}

FEllipse MakeEllipse(int32 InKey)
{
	FEllipse Ellipse;
	FromKey(Ellipse.Center, InKey);
	FromKey(Ellipse.Radius, InKey);
	FromKey(Ellipse.FillOpacity, InKey);
	FromKey(Ellipse.BrushStyle, InKey);
	FromKey(Ellipse.Desc, InKey);
	FromKey(Ellipse.SceneTransform, InKey);
	return Ellipse;
}

FTriangle MakeTriangle(int32 InKey)
{
	FTriangle Triangle;
	FromKey(Triangle.Points[0], InKey);
	FromKey(Triangle.Points[1], InKey);
	FromKey(Triangle.Points[2], InKey);
	FromKey(Triangle.FillOpacity, InKey);
	FromKey(Triangle.BrushStyle, InKey);
	FromKey(Triangle.Desc, InKey);
	FromKey(Triangle.SceneTransform, InKey);
	return Triangle;
}

FArrow MakeArrow(int32 InKey)
{
	FArrow Arrow;
	Arrow.Properties = (InKey & 1) ? EDoodleArrowProperties::Bidirectional : EDoodleArrowProperties::None;
	FromKey(Arrow.Start, InKey);
	FromKey(Arrow.End, InKey);
	FromKey(Arrow.BrushStyle, InKey);
	FromKey(Arrow.Desc, InKey);
	FromKey(Arrow.SceneTransform, InKey);
	return Arrow;
}

FDoodleLines MakeLines()
{
	FDoodleLines Lines;
	Lines.AddLines({
		// Normal brush line
		{
			.Start = FVector2f(0.f, 0.f),
			.End   = FVector2f(100.f, 100.f),
			.BrushStyle = Private::MakeBrushStyle(Private::NormalBrushSize),
		},
		// Large brush line
		{
			.Start = FVector2f(100.f, 100.f),
			.End   = FVector2f(200.f, 200.f),
			.BrushStyle = Private::MakeBrushStyle(Private::LargeBrushSize),
		},
		// Zero brush size. No geometry
		{
			.Start = FVector2f(0.f, 0.f),
			.End   = FVector2f(200.f, 200.f),
			.BrushStyle = Private::MakeBrushStyle(Private::ZeroBrushSize),
		},
		// Start == End. No geometry
		{
			.Start = FVector2f(100.f, 100.f),
			.End   = FVector2f(100.f, 100.f),
			.BrushStyle = Private::MakeBrushStyle(Private::NormalBrushSize),
		}
	});
	return Lines;
}

FDoodleFreeLines MakeFreeLines()
{
	FDoodleFreeLines FreeLines;
	FreeLines.AddFreeLines({
		// Normal brush free line
		{
			.Points = { FVector2f(0.f, 0.f), FVector2f(50.f, 50.f), FVector2f(90.f, 90.f), FVector2f(150.f, 150.f) },
			.BrushStyle = Private::MakeBrushStyle(Private::NormalBrushSize),
		},
		// Normal brush "lasso""
		{
			.Points = { FVector2f(0.f, 0.f), FVector2f(50.f, 50.f), FVector2f(90.f, 90.f), FVector2f(0.f, 0.f) },
			.BrushStyle = Private::MakeBrushStyle(Private::NormalBrushSize),
		},
		// Large brush free line
		{
			.Points = { FVector2f(5.f, 5.f), FVector2f(55.f, 55.f), FVector2f(100.f, 100.f), FVector2f(200.f, 200.f) },
			.BrushStyle = Private::MakeBrushStyle(Private::LargeBrushSize),
		},
		// Large brush "lasso"
		{
			.Points = { FVector2f(5.f, 5.f), FVector2f(55.f, 55.f), FVector2f(100.f, 100.f), FVector2f(5.f, 5.f) },
			.BrushStyle = Private::MakeBrushStyle(Private::LargeBrushSize),
		},
		// Zero brush size. No geometry
		{
			.Points = { FVector2f(100.f, 0.f), FVector2f(100.f, 50.f), FVector2f(200.f, 100.f), FVector2f(300.f, 0.f) },
			.BrushStyle = Private::MakeBrushStyle(Private::ZeroBrushSize),
		},
		// Only 1 point free line. Draws a dot (i.e. two round caps joined together)
		{
			.Points = { FVector2f(25.f, 25.f) },
			.BrushStyle = Private::MakeBrushStyle(Private::NormalBrushSize),
		},
		// Empty free line. Invalid, no geometry.
		{
			.Points = {},
			.BrushStyle = Private::MakeBrushStyle(Private::NormalBrushSize),
		},
	});
	return FreeLines;
}

FDoodleLassos MakeLassos()
{
	FDoodleLassos Lassos;
	Lassos.AddLassos({
		// Normal brush convex lasso, with fill
		{
			.Points      = { FVector2f(0.f, 0.f), FVector2f(100.f, 0.f), FVector2f(100.f, 100.f), FVector2f(0.f, 100.f) },
			.FillOpacity = 0.25f,
			.BrushStyle  = Private::MakeBrushStyle(Private::NormalBrushSize),
		},
		// Normal brush concave lasso wound the other way around, with fill
		{
			.Points      = { FVector2f(0.f, 0.f), FVector2f(0.f, 100.f), FVector2f(50.f, 50.f), FVector2f(100.f, 100.f), FVector2f(100.f, 0.f) },
			.FillOpacity = 0.5f,
			.BrushStyle  = Private::MakeBrushStyle(Private::NormalBrushSize),
		},
		// Large brush lasso crossing over itself, with fill
		{
			.Points      = { FVector2f(0.f, 0.f), FVector2f(100.f, 100.f), FVector2f(100.f, 0.f), FVector2f(0.f, 100.f) },
			.FillOpacity = 0.25f,
			.BrushStyle  = Private::MakeBrushStyle(Private::LargeBrushSize),
		},
		// Normal brush lasso closing back on itself in the opposite direction, no fill
		{
			.Points      = { FVector2f(0.f, 0.f), FVector2f(100.f, 0.f), FVector2f(100.f, 4.f), FVector2f(0.f, 8.f) },
			.FillOpacity = 0.f,
			.BrushStyle  = Private::MakeBrushStyle(Private::NormalBrushSize),
		},
		// Collinear points, with fill. Encloses no area, so no fill geometry
		{
			.Points      = { FVector2f(0.f, 0.f), FVector2f(50.f, 50.f), FVector2f(100.f, 100.f) },
			.FillOpacity = 0.25f,
			.BrushStyle  = Private::MakeBrushStyle(Private::NormalBrushSize),
		},
		// Zero brush size. No geometry
		{
			.Points      = { FVector2f(0.f, 0.f), FVector2f(100.f, 0.f), FVector2f(100.f, 100.f) },
			.FillOpacity = 0.25f,
			.BrushStyle  = Private::MakeBrushStyle(Private::ZeroBrushSize),
		},
		// Only 2 points. Not enough to close a loop, no geometry
		{
			.Points     = { FVector2f(25.f, 25.f), FVector2f(125.f, 125.f) },
			.BrushStyle = Private::MakeBrushStyle(Private::NormalBrushSize),
		},
		// All points at the same position, with fill. No geometry
		{
			.Points      = { FVector2f(25.f, 25.f), FVector2f(25.f, 25.f), FVector2f(25.f, 25.f) },
			.FillOpacity = 0.25f,
			.BrushStyle  = Private::MakeBrushStyle(Private::NormalBrushSize),
		},
	});
	return Lassos;
}

FDoodleRectangles MakeRectangles()
{
	FDoodleRectangles Rectangles;
	Rectangles.AddRectangles({
		// Normal brush rect, with fill
		{
			.Point       = FVector2f(0.f, 0.f),
			.Size        = FVector2f(100.f, 100.f),
			.FillOpacity = 0.25f,
			.BrushStyle  = Private::MakeBrushStyle(Private::NormalBrushSize),
		},
		// Large brush rect, no fill
		{
			.Point       = FVector2f(100.f, 100.f),
			.Size        = FVector2f(200.f, 200.f),
			.FillOpacity = 0.f,
			.BrushStyle  = Private::MakeBrushStyle(Private::LargeBrushSize),
		},
		// Zero brush size. No geometry
		{
			.Point      = FVector2f(0.f, 0.f),
			.Size       = FVector2f(200.f, 200.f),
			.BrushStyle = Private::MakeBrushStyle(Private::ZeroBrushSize),
		},
		// Zero size. No geometry
		{
			.Point      = FVector2f(100.f, 100.f),
			.Size       = FVector2f(0.f, 0.f),
			.BrushStyle = Private::MakeBrushStyle(Private::NormalBrushSize),
		}
	});
	return Rectangles;
}

FDoodleEllipses MakeEllipses()
{
	FDoodleEllipses Ellipses;
	Ellipses.AddEllipses({
		// Normal brush ellipse, with fill
		{
			.Center      = FVector2f(0.f, 0.f),
			.Radius      = FVector2f(100.f, 100.f),
			.FillOpacity = 0.25f,
			.BrushStyle  = Private::MakeBrushStyle(Private::NormalBrushSize),
		},
		// Large brush ellipse, no fill
		{
			.Center      = FVector2f(100.f, 100.f),
			.Radius      = FVector2f(200.f, 200.f),
			.FillOpacity = 0.f,
			.BrushStyle  = Private::MakeBrushStyle(Private::LargeBrushSize),
		},
		// Zero brush size. No geometry
		{
			.Center     = FVector2f(0.f, 0.f),
			.Radius     = FVector2f(200.f, 200.f),
			.BrushStyle = Private::MakeBrushStyle(Private::ZeroBrushSize),
		},
		// Zero radius. No geometry
		{
			.Center     = FVector2f(100.f, 100.f),
			.Radius     = FVector2f(0.f, 0.f),
			.BrushStyle = Private::MakeBrushStyle(Private::NormalBrushSize),
		}
	});
	return Ellipses;
}

FDoodleTriangles MakeTriangles()
{
	FDoodleTriangles Triangles;
	Triangles.AddTriangles({
		// Normal brush triangle, with fill
		{
			.Points = { FVector2f(0.f, 0.f), FVector2f(100.f, 100.f), FVector2f(200.f, 200.f) },
			.FillOpacity = 0.25f,
			.BrushStyle = Private::MakeBrushStyle(Private::NormalBrushSize),
		},
		// Large brush triangle, no fill
		{
			.Points = { FVector2f(25.f, 25.f), FVector2f(125.f, 125.f), FVector2f(225.f, 225.f) },
			.FillOpacity = 0.f,
			.BrushStyle = Private::MakeBrushStyle(Private::LargeBrushSize),
		},
		// Zero brush size. No geometry
		{
			.Points = { FVector2f(50.f, 50.f), FVector2f(150.f, 150.f), FVector2f(250.f, 250.f) },
			.BrushStyle = Private::MakeBrushStyle(Private::ZeroBrushSize),
		},
		// Zero size. No geometry
		{
			.Points = { FVector2f(100.f, 100.f), FVector2f(100.f, 100.f), FVector2f(100.f, 100.f) },
			.BrushStyle = Private::MakeBrushStyle(Private::NormalBrushSize),
		}
	});
	return Triangles;
}

FDoodleArrows MakeArrows()
{
	FDoodleArrows Arrows;
	Arrows.AddArrows({
		// Normal brush unidirectional arrow
		{
			.Start      = FVector2f(0.f, 0.f),
			.End        = FVector2f(100.f, 100.f),
			.Properties = EDoodleArrowProperties::None,
			.BrushStyle = Private::MakeBrushStyle(Private::NormalBrushSize),
		},
		// Normal brush bidirectional arrow
		{
			.Start      = FVector2f(0.f, 0.f),
			.End        = FVector2f(300.f, 300.f),
			.Properties = EDoodleArrowProperties::Bidirectional,
			.BrushStyle = Private::MakeBrushStyle(Private::NormalBrushSize),
		},
		// Large brush unidirectional arrow
		{
			.Start      = FVector2f(200.f, 200.f),
			.End        = FVector2f(400.f, 400.f),
			.Properties = EDoodleArrowProperties::None,
			.BrushStyle = Private::MakeBrushStyle(Private::LargeBrushSize),
		},
		// Large brush bidirectional arrow
		{
			.Start      = FVector2f(100.f, 100.f),
			.End        = FVector2f(200.f, 200.f),
			.Properties = EDoodleArrowProperties::Bidirectional,
			.BrushStyle = Private::MakeBrushStyle(Private::LargeBrushSize),
		},
		// Zero brush size. No geometry
		{
			.Start = FVector2f(0.f, 0.f),
			.End   = FVector2f(200.f, 200.f),
			.Properties = EDoodleArrowProperties::Bidirectional,
			.BrushStyle = Private::MakeBrushStyle(Private::ZeroBrushSize),
		},
		// Start == End. No geometry
		{
			.Start = FVector2f(100.f, 100.f),
			.End   = FVector2f(100.f, 100.f),
			.Properties = EDoodleArrowProperties::Bidirectional,
			.BrushStyle = Private::MakeBrushStyle(Private::NormalBrushSize),
		}
	});
	return Arrows;
}

#if WITH_DEV_AUTOMATION_TESTS

TConstArrayView<int32> GetIndicesToRemove()
{
	static int32 Indices[] { 0, 3, 5 };
	return MakeArrayView(Indices, UE_ARRAY_COUNT(Indices));
}

TConstArrayView<int32> GetRemoveSwapRemainingIndices()
{
	static int32 Indices[] { 4, 1, 2, 6 };
	return MakeArrayView(Indices, UE_ARRAY_COUNT(Indices));
}

TConstArrayView<int32> GetRemoveSurvivingIndices()
{
	static int32 Indices[] { 1, 2, 4, 6 };
	return MakeArrayView(Indices, UE_ARRAY_COUNT(Indices));
}

namespace
{

bool TestArrayCounts(TNotNull<FAutomationTestBase*> InTest, const FDoodleBrushStyles& In, int32 InNum)
{
	bool bResult = true;
	bResult &= InTest->TestEqual(TEXT("BrushSizes match expected num"), In.GetBrushSizes().Num(), InNum);
	bResult &= InTest->TestEqual(TEXT("BrushColors match expected num"), In.GetBrushColors().Num(), InNum);
	return bResult;
}

bool TestArrayCounts(TNotNull<FAutomationTestBase*> InTest, const FDoodlePrimitiveDescs& In, int32 InNum)
{
	bool bResult = true;
	bResult &= InTest->TestEqual(TEXT("DrawOrders match expected num"), In.GetDrawOrders().Num(), InNum);
	bResult &= InTest->TestEqual(TEXT("PrimitiveIds match expected num"), In.GetPrimitiveIds().Num(), InNum);
	return bResult;
}

bool TestArrayCounts(TNotNull<FAutomationTestBase*> InTest, const FDoodleSceneTransforms& In, int32 InNum)
{
	return InTest->TestEqual(TEXT("Scene transform offsets match expected num"), In.GetOffsets().Num(), InNum);
}

} // Anonymous namespace

bool TestArrayCounts(TNotNull<FAutomationTestBase*> InTest, const FDoodleLines& In, int32 InExpectedNum)
{
	bool bResult = true;
	bResult &= InTest->TestEqual(TEXT("Line point groups of 2 match expected num"), In.GetAllPoints().Num(), InExpectedNum * 2);
	bResult &= TestArrayCounts(InTest, In.GetDescs(), InExpectedNum);
	bResult &= TestArrayCounts(InTest, In.GetBrushStyles(), InExpectedNum);
	bResult &= TestArrayCounts(InTest, In.GetSceneTransforms(), InExpectedNum);
	return bResult;
}

bool TestArrayCounts(TNotNull<FAutomationTestBase*> InTest, const FDoodleFreeLines& In, int32 InExpectedNum)
{
	bool bResult = true;
	bResult &= InTest->TestEqual(TEXT("Point ranges match expected num"), In.GetPointRanges().Num(), InExpectedNum);
	bResult &= TestArrayCounts(InTest, In.GetDescs(), InExpectedNum);
	bResult &= TestArrayCounts(InTest, In.GetBrushStyles(), InExpectedNum);
	bResult &= TestArrayCounts(InTest, In.GetSceneTransforms(), InExpectedNum);
	return bResult;
}

bool TestArrayCounts(TNotNull<FAutomationTestBase*> InTest, const FDoodleLassos& In, int32 InExpectedNum)
{
	bool bResult = true;
	bResult &= InTest->TestEqual(TEXT("Lasso point ranges match expected num"), In.GetPointRanges().Num(), InExpectedNum);
	bResult &= InTest->TestEqual(TEXT("Lasso fill opacities match expected num"), In.GetFillOpacities().Num(), InExpectedNum);
	bResult &= TestArrayCounts(InTest, In.GetDescs(), InExpectedNum);
	bResult &= TestArrayCounts(InTest, In.GetBrushStyles(), InExpectedNum);
	bResult &= TestArrayCounts(InTest, In.GetSceneTransforms(), InExpectedNum);
	return bResult;
}

bool TestArrayCounts(TNotNull<FAutomationTestBase*> InTest, const FDoodleEllipses& In, int32 InExpectedNum)
{
	bool bResult = true;
	bResult &= InTest->TestEqual(TEXT("Ellipse centers match expected num"), In.GetCenters().Num(), InExpectedNum);
	bResult &= InTest->TestEqual(TEXT("Ellipse radii match expected num"), In.GetRadii().Num(), InExpectedNum);
	bResult &= InTest->TestEqual(TEXT("Ellipse fill opacities match expected num"), In.GetFillOpacities().Num(), InExpectedNum);
	bResult &= TestArrayCounts(InTest, In.GetDescs(), InExpectedNum);
	bResult &= TestArrayCounts(InTest, In.GetBrushStyles(), InExpectedNum);
	bResult &= TestArrayCounts(InTest, In.GetSceneTransforms(), InExpectedNum);
	return bResult;
}

bool TestArrayCounts(TNotNull<FAutomationTestBase*> InTest, const FDoodleRectangles& In, int32 InExpectedNum)
{
	bool bResult = true;
	bResult &= InTest->TestEqual(TEXT("Rectangle points match expected num"), In.GetPoints().Num(), InExpectedNum);
	bResult &= InTest->TestEqual(TEXT("Rectangle sizes match expected num"), In.GetSizes().Num(), InExpectedNum);
	bResult &= InTest->TestEqual(TEXT("Rectangle fill opacities match expected num"), In.GetFillOpacities().Num(), InExpectedNum);
	bResult &= TestArrayCounts(InTest, In.GetDescs(), InExpectedNum);
	bResult &= TestArrayCounts(InTest, In.GetBrushStyles(), InExpectedNum);
	bResult &= TestArrayCounts(InTest, In.GetSceneTransforms(), InExpectedNum);
	return bResult;
}

bool TestArrayCounts(TNotNull<FAutomationTestBase*> InTest, const FDoodleTriangles& In, int32 InExpectedNum)
{
	bool bResult = true;
	bResult &= InTest->TestEqual(TEXT("Triangle point groups of 3 match expected num"), In.GetAllPoints().Num(), InExpectedNum * 3);
	bResult &= InTest->TestEqual(TEXT("Triangle fill opacities match expected num"), In.GetFillOpacities().Num(), InExpectedNum);
	bResult &= TestArrayCounts(InTest, In.GetDescs(), InExpectedNum);
	bResult &= TestArrayCounts(InTest, In.GetBrushStyles(), InExpectedNum);
	bResult &= TestArrayCounts(InTest, In.GetSceneTransforms(), InExpectedNum);
	return bResult;
}

bool TestArrayCounts(TNotNull<FAutomationTestBase*> InTest, const FDoodleArrows& In, int32 InExpectedNum)
{
	bool bResult = true;
	bResult &= InTest->TestEqual(TEXT("Arrow point groups of 2 match expected num"), In.GetAllPoints().Num(), InExpectedNum * 2);
	bResult &= InTest->TestEqual(TEXT("Arrow properties match expected num"), In.GetProperties().Num(), InExpectedNum);
	bResult &= TestArrayCounts(InTest, In.GetDescs(), InExpectedNum);
	bResult &= TestArrayCounts(InTest, In.GetBrushStyles(), InExpectedNum);
	bResult &= TestArrayCounts(InTest, In.GetSceneTransforms(), InExpectedNum);
	return bResult;
}

namespace
{

bool TestKeys(TNotNull<FAutomationTestBase*> InTest, const FDoodleBrushStyles& In, int32 InIndex, int32 InKey)
{
	bool bResult = true;
	const FBrushStyle BrushStyle = FromKey<FBrushStyle>(InKey);

	bResult &= InTest->TestEqual(*FString::Printf(TEXT("BrushSize at %d matches with key"), InIndex), In.GetBrushSizes()[InIndex], BrushStyle.Size);
	bResult &= InTest->TestTrue(*FString::Printf(TEXT("BrushColor at %d matches with key"), InIndex), In.GetBrushColors()[InIndex].Equals(BrushStyle.Color));

	return bResult;
}

bool TestKeys(TNotNull<FAutomationTestBase*> InTest, const FDoodlePrimitiveDescs& In, int32 InIndex, int32 InKey, TConstArrayView<FGuid> InOriginalIds)
{
	bool bResult = true;
	const FPrimitiveDesc Desc = FromKey<FPrimitiveDesc>(InKey);

	bResult &= InTest->TestEqual(*FString::Printf(TEXT("DrawOrder at %d matches with key"), InIndex), In.GetDrawOrders()[InIndex], Desc.DrawOrder);
	bResult &= InTest->TestEqual(*FString::Printf(TEXT("PrimitiveId at %d matches with key"), InIndex), In.GetPrimitiveIds()[InIndex], InOriginalIds[InKey]);

	return bResult;
}

bool TestKeys(TNotNull<FAutomationTestBase*> InTest, const FDoodleSceneTransforms& In, int32 InIndex, int32 InKey)
{
	const FPrimitiveSceneTransform SceneTransform = FromKey<FPrimitiveSceneTransform>(InKey);
	return InTest->TestEqual(*FString::Printf(TEXT("Scene transform offset at %d matches with key"), InIndex), In.GetOffsets()[InIndex], SceneTransform.Offset);
}

} // Anonymous namespace

bool TestCompareWithKey(TNotNull<FAutomationTestBase*> InTest, const FDoodleLines& In, TConstArrayView<FGuid> InOriginalIds, TFunctionRef<int32(int32)> InGetKey)
{
	bool bResult = true;
	const int32 Num = In.Num();

	for (int32 Index = 0; Index < Num; ++Index)
	{
		const int32 Key = InGetKey(Index);
		const FLine Line = MakeLine(Key);

		const TConstArrayView<FVector2f> Points = In.GetPoints(Index);
		bResult &= InTest->TestEqual(*FString::Printf(TEXT("Line point count at %d matches with key"), Index), Points.Num(), 2);

		if (Points.Num() == 2)
		{
			bResult &= InTest->TestEqual(*FString::Printf(TEXT("Line start at %d matches with key"), Index), Points[0], Line.Start);
			bResult &= InTest->TestEqual(*FString::Printf(TEXT("Line end at %d matches with key"), Index), Points[1], Line.End);
		}

		bResult &= TestKeys(InTest, In.GetDescs(), Index, Key, InOriginalIds);
		bResult &= TestKeys(InTest, In.GetBrushStyles(), Index, Key);
		bResult &= TestKeys(InTest, In.GetSceneTransforms(), Index, Key);
	}

	return bResult;
}

bool TestCompareWithKey(TNotNull<FAutomationTestBase*> InTest, const FDoodleFreeLines& In, TConstArrayView<FGuid> InOriginalIds, TFunctionRef<int32(int32)> InGetKey)
{
	bool bResult = true;
	const int32 Num = In.Num();

	for (int32 Index = 0; Index < Num; ++Index)
	{
		const int32 Key = InGetKey(Index);
		const FFreeLine FreeLine = MakeFreeLine(Key);

		const TConstArrayView<FVector2f> Points = In.GetPoints(Index);
		bResult &= InTest->TestEqual(*FString::Printf(TEXT("Free line point count at %d matches with key"), Index), Points.Num(), FreeLine.Points.Num());

		const int32 PointNum = FMath::Min(Points.Num(), FreeLine.Points.Num());
		for (int32 PointIndex = 0; PointIndex < PointNum; ++PointIndex)
		{
			bResult &= InTest->TestEqual(*FString::Printf(TEXT("Free line point %d at %d matches with key"), PointIndex, Index), Points[PointIndex], FreeLine.Points[PointIndex]);
		}

		bResult &= TestKeys(InTest, In.GetDescs(), Index, Key, InOriginalIds);
		bResult &= TestKeys(InTest, In.GetBrushStyles(), Index, Key);
		bResult &= TestKeys(InTest, In.GetSceneTransforms(), Index, Key);
	}

	return bResult;
}

bool TestCompareWithKey(TNotNull<FAutomationTestBase*> InTest, const FDoodleLassos& In, TConstArrayView<FGuid> InOriginalIds, TFunctionRef<int32(int32)> InGetKey)
{
	bool bResult = true;
	const int32 Num = In.Num();

	for (int32 Index = 0; Index < Num; ++Index)
	{
		const int32 Key = InGetKey(Index);
		const FLasso Lasso = MakeLasso(Key);

		const TConstArrayView<FVector2f> Points = In.GetPoints(Index);
		bResult &= InTest->TestEqual(*FString::Printf(TEXT("Lasso point count at %d matches with key"), Index), Points.Num(), Lasso.Points.Num());

		const int32 PointNum = FMath::Min(Points.Num(), Lasso.Points.Num());
		for (int32 PointIndex = 0; PointIndex < PointNum; ++PointIndex)
		{
			bResult &= InTest->TestEqual(*FString::Printf(TEXT("Lasso point %d at %d matches with key"), PointIndex, Index), Points[PointIndex], Lasso.Points[PointIndex]);
		}

		bResult &= InTest->TestEqual(*FString::Printf(TEXT("Lasso fill opacity at %d matches with key"), Index), In.GetFillOpacities()[Index], Lasso.FillOpacity);
		bResult &= TestKeys(InTest, In.GetDescs(), Index, Key, InOriginalIds);
		bResult &= TestKeys(InTest, In.GetBrushStyles(), Index, Key);
		bResult &= TestKeys(InTest, In.GetSceneTransforms(), Index, Key);
	}

	return bResult;
}

bool TestCompareWithKey(TNotNull<FAutomationTestBase*> InTest, const FDoodleEllipses& In, TConstArrayView<FGuid> InOriginalIds, TFunctionRef<int32(int32)> InGetKey)
{
	bool bResult = true;
	const int32 Num = In.Num();

	for (int32 Index = 0; Index < Num; ++Index)
	{
		const int32 Key = InGetKey(Index);
		const FEllipse Ellipse = MakeEllipse(Key);

		bResult &= InTest->TestEqual(*FString::Printf(TEXT("Ellipse center at %d matches with key"), Index), In.GetCenters()[Index], Ellipse.Center);
		bResult &= InTest->TestEqual(*FString::Printf(TEXT("Ellipse radius at %d matches with key"), Index), In.GetRadii()[Index], Ellipse.Radius);
		bResult &= InTest->TestEqual(*FString::Printf(TEXT("Ellipse fill opacity at %d matches with key"), Index), In.GetFillOpacities()[Index], Ellipse.FillOpacity);

		bResult &= TestKeys(InTest, In.GetDescs(), Index, Key, InOriginalIds);
		bResult &= TestKeys(InTest, In.GetBrushStyles(), Index, Key);
		bResult &= TestKeys(InTest, In.GetSceneTransforms(), Index, Key);
	}

	return bResult;
}

bool TestCompareWithKey(TNotNull<FAutomationTestBase*> InTest, const FDoodleRectangles& In, TConstArrayView<FGuid> InOriginalIds, TFunctionRef<int32(int32)> InGetKey)
{
	bool bResult = true;
	const int32 Num = In.Num();

	for (int32 Index = 0; Index < Num; ++Index)
	{
		const int32 Key = InGetKey(Index);
		const FRectangle Rectangle = MakeRectangle(Key);

		bResult &= InTest->TestEqual(*FString::Printf(TEXT("Rectangle point at %d matches with key"), Index), In.GetPoints()[Index], Rectangle.Point);
		bResult &= InTest->TestEqual(*FString::Printf(TEXT("Rectangle size at %d matches with key"), Index), In.GetSizes()[Index], Rectangle.Size);
		bResult &= InTest->TestEqual(*FString::Printf(TEXT("Rectangle fill opacity at %d matches with key"), Index), In.GetFillOpacities()[Index], Rectangle.FillOpacity);

		bResult &= TestKeys(InTest, In.GetDescs(), Index, Key, InOriginalIds);
		bResult &= TestKeys(InTest, In.GetBrushStyles(), Index, Key);
		bResult &= TestKeys(InTest, In.GetSceneTransforms(), Index, Key);
	}

	return bResult;
}

bool TestCompareWithKey(TNotNull<FAutomationTestBase*> InTest, const FDoodleTriangles& In, TConstArrayView<FGuid> InOriginalIds, TFunctionRef<int32(int32)> InGetKey)
{
	bool bResult = true;
	const int32 Num = In.Num();

	for (int32 Index = 0; Index < Num; ++Index)
	{
		const int32 Key = InGetKey(Index);
		const FTriangle Triangle = MakeTriangle(Key);

		const TConstArrayView<FVector2f> Points = In.GetPoints(Index);
		bResult &= InTest->TestEqual(*FString::Printf(TEXT("Triangle point count at %d matches with key"), Index), Points.Num(), 3);

		const int32 PointNum = FMath::Min(Points.Num(), 3);
		for (int32 PointIndex = 0; PointIndex < PointNum; ++PointIndex)
		{
			bResult &= InTest->TestEqual(*FString::Printf(TEXT("Triangle point %d at %d matches with key"), PointIndex, Index), Points[PointIndex], Triangle.Points[PointIndex]);
		}
		bResult &= InTest->TestEqual(*FString::Printf(TEXT("Triangle fill opacity at %d matches with key"), Index), In.GetFillOpacities()[Index], Triangle.FillOpacity);

		bResult &= TestKeys(InTest, In.GetDescs(), Index, Key, InOriginalIds);
		bResult &= TestKeys(InTest, In.GetBrushStyles(), Index, Key);
		bResult &= TestKeys(InTest, In.GetSceneTransforms(), Index, Key);
	}

	return bResult;
}

bool TestCompareWithKey(TNotNull<FAutomationTestBase*> InTest, const FDoodleArrows& In, TConstArrayView<FGuid> InOriginalIds, TFunctionRef<int32(int32)> InGetKey)
{
	bool bResult = true;
	const int32 Num = In.Num();

	for (int32 Index = 0; Index < Num; ++Index)
	{
		const int32 Key = InGetKey(Index);
		const FArrow Arrow = MakeArrow(Key);

		const TConstArrayView<FVector2f> Points = In.GetPoints(Index);
		bResult &= InTest->TestEqual(*FString::Printf(TEXT("Arrow point count at %d matches with key"), Index), Points.Num(), 2);

		if (Points.Num() == 2)
		{
			bResult &= InTest->TestEqual(*FString::Printf(TEXT("Arrow start at %d matches with key"), Index), Points[0], Arrow.Start);
			bResult &= InTest->TestEqual(*FString::Printf(TEXT("Arrow end at %d matches with key"), Index), Points[1], Arrow.End);
		}
		bResult &= InTest->TestTrue(*FString::Printf(TEXT("Arrow properties at %d matches with key"), Index), In.GetProperties()[Index] == Arrow.Properties);

		bResult &= TestKeys(InTest, In.GetDescs(), Index, Key, InOriginalIds);
		bResult &= TestKeys(InTest, In.GetBrushStyles(), Index, Key);
		bResult &= TestKeys(InTest, In.GetSceneTransforms(), Index, Key);
	}

	return bResult;
}

#endif // WITH_DEV_AUTOMATION_TESTS

} // Tests
} // UE::Doodle
