// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "DoodleScene.h"
#include "DoodleSceneFunctions.h"
#include "DoodleView.h"
#include "Erasers/DoodleEllipseEraser.h"
#include "Erasers/DoodleEraser.h"
#include "Erasers/DoodleFreeLineEraser.h"
#include "Erasers/DoodleLassoEraser.h"
#include "Erasers/DoodleLineEraser.h"
#include "Erasers/DoodleRectangleEraser.h"
#include "Geometry/DoodleGeo.h"
#include "Geometry/DoodleGeoCoverage.h"
#include "Geometry/DoodleGeoScene.h"
#include "Math/Box2D.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Primitives/DoodleEllipse.h"
#include "Primitives/DoodleFreeLine.h"
#include "Primitives/DoodleLasso.h"
#include "Primitives/DoodleLine.h"
#include "Primitives/DoodleRectangle.h"
#include "Primitives/DoodleTriangle.h"
#include "Serialization/Archive.h"
#include "Templates/Function.h"
#include "UObject/Class.h"
#include "UObject/PropertyPortFlags.h"

namespace UE::Doodle
{
namespace Tests
{
namespace Private
{
namespace
{

/** Adds a straight free line between the given points, returning its id */
FGuid AddFreeLine(FDoodleScene& InOutScene, FVector2f InStart, FVector2f InEnd, float InSize, uint32 InDrawOrder)
{
	const int32 Index = InOutScene.FreeLines.AddFreeLine(
		{
			.Stroke = { .Points = { InStart, InEnd } },
			.BrushStyle = { .Size = InSize, .Color = FLinearColor::White },
			.Desc = { .DrawOrder = InDrawOrder },
		});
	return InOutScene.FreeLines.GetPrimitiveIds()[Index];
}

/** Erases the area along the given points from each of the given primitives, with one new eraser */
bool Erase(FDoodleScene& InOutScene, TConstArrayView<FVector2f> InPoints, const FEraserStyle& InStyle, const TArray<FGuid>& InPrimitiveIds)
{
	FErasePath Path{ .Points = TArray<FVector2f>(InPoints) };
	Path.Runs.Reserve(InPrimitiveIds.Num());
	for (const FGuid& PrimitiveId : InPrimitiveIds)
	{
		Path.Runs.Add(FEraseRun{ .PrimitiveId = PrimitiveId, .PointCount = InPoints.Num() });
	}
	return ErasePrimitives(InOutScene, FGuid::NewGuid(), Path, InStyle);
}

/** Erases the area along the given points from each of the given primitives, with a new hard eraser */
bool Erase(FDoodleScene& InOutScene, TConstArrayView<FVector2f> InPoints, float InSize, const TArray<FGuid>& InPrimitiveIds)
{
	return Erase(InOutScene, InPoints, FEraserStyle{ .Size = InSize }, InPrimitiveIds);
}

/** Makes a scene with the straight line between the given points */
FDoodleScene MakeLine(FVector2f InStart, FVector2f InEnd)
{
	FDoodleScene Shapes;
	Shapes.Lines.AddLine({ .Start = InStart, .End = InEnd });
	return Shapes;
}

/** Makes a scene with the rectangle between the given corners */
FDoodleScene MakeRectangle(FVector2f InMin, FVector2f InMax)
{
	FDoodleScene Shapes;
	Shapes.Rectangles.AddRectangle({ .Point = InMin, .Size = InMax - InMin });
	return Shapes;
}

/** Makes a scene with the ellipse that fits between the given corners */
FDoodleScene MakeEllipse(FVector2f InMin, FVector2f InMax)
{
	FDoodleScene Shapes;
	Shapes.Ellipses.AddEllipse({ .Center = (InMin + InMax) * 0.5f, .Radius = (InMax - InMin) * 0.5f });
	return Shapes;
}

/** Makes a scene with the triangle with the given corners */
FDoodleScene MakeTriangle(FVector2f InA, FVector2f InB, FVector2f InC)
{
	FDoodleScene Shapes;
	Shapes.Triangles.AddTriangle({ .Points = { InA, InB, InC } });
	return Shapes;
}

/** Makes a scene with the lasso along the given points */
FDoodleScene MakeLasso(TConstArrayView<FVector2f> InPoints)
{
	FDoodleScene Shapes;
	Shapes.Lassos.AddLasso({ .Stroke = { .Points = TArray<FVector2f>(InPoints) } });
	return Shapes;
}

/** Makes a scene with a line, a lasso, an ellipse, a rectangle and a triangle between the given corners */
FDoodleScene MakeShapes(FVector2f InMin, FVector2f InMax)
{
	const FVector2f Center = (InMin + InMax) * 0.5f;

	FDoodleScene Shapes;
	Shapes.Lines.AddLine({ .Start = InMin, .End = InMax });
	Shapes.Lassos.AddLasso({ .Stroke = { .Points = { InMin, FVector2f(InMax.X, InMin.Y), Center, FVector2f(InMin.X, InMax.Y) } } });
	Shapes.Ellipses.AddEllipse({ .Center = Center, .Radius = (InMax - InMin) * 0.5f });
	Shapes.Rectangles.AddRectangle({ .Point = InMin, .Size = InMax - InMin });
	Shapes.Triangles.AddTriangle({ .Points = { FVector2f(InMin.X, InMax.Y), InMax, FVector2f(Center.X, InMin.Y) } });
	return Shapes;
}

/** Erases the shapes of the given scene from each of the given primitives, with one new eraser for each shape */
bool EraseArea(FDoodleScene& InOutScene, const FDoodleScene& InShapes, const FEraserStyle& InStyle, const TArray<FGuid>& InPrimitiveIds)
{
	return EraseShapes(InOutScene, FGuid::NewGuid(), InPrimitiveIds, InShapes, InStyle);
}

/** Erases the shapes of the given scene from each of the given primitives, with one new eraser for each shape. The erasers have size 2, full hardness and the given opacity. */
bool EraseArea(FDoodleScene& InOutScene, const FDoodleScene& InShapes, float InOpacity, const TArray<FGuid>& InPrimitiveIds)
{
	return EraseArea(InOutScene, InShapes, FEraserStyle{ .Size = 2.f, .Tip = { .Opacity = InOpacity } }, InPrimitiveIds);
}

/** Makes the points of a lasso that circles the given center twice, first at the outer radius and then at the inner radius */
TArray<FVector2f> MakeDoubleLoop(FVector2f InCenter, float InOuterRadius, float InInnerRadius)
{
	constexpr int32 PointsPerLoop = 16;

	TArray<FVector2f> Points;
	Points.Reserve(2 * PointsPerLoop);
	for (int32 PointIndex = 0; PointIndex < 2 * PointsPerLoop; ++PointIndex)
	{
		const float Angle = UE_TWO_PI * static_cast<float>(PointIndex) / static_cast<float>(PointsPerLoop);
		const float Radius = PointIndex < PointsPerLoop ? InOuterRadius : InInnerRadius;
		Points.Add(InCenter + Radius * FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)));
	}
	return Points;
}

/** Returns whether the erase data lists an entry of the given kind */
bool HasEntryOfKind(const FGeometryPrimitiveErase& InErase, int32 InKind)
{
	return Algo::AnyOf(InErase.Entries,
		[InKind](int32 InEntry)
		{
			return FGeometryPrimitiveErase::GetEntryKind(InEntry) == InKind;
		});
}

/** Builds the geometry, erase data and placement of a scene */
struct FBuiltScene
{
	void Build(const FDoodleScene& InScene)
	{
		GatherGeometryScenePrimitives(Primitives, InScene);
		BuildGeometryScene(GeometryScene, GeometryCache, Primitives, InScene, FGeometryOptions());
		BuildGeometrySceneErase(GeometryErase, GeometryCache, Primitives, InScene);
		PlaceGeometryScenePrimitives(Placement, GeometryScene, Primitives, InScene);
	}

	/** Builds only the erase data again */
	void BuildErase(const FDoodleScene& InScene)
	{
		BuildGeometrySceneErase(GeometryErase, GeometryCache, Primitives, InScene);
	}

	/** Index of the primitive with the given id */
	int32 IndexOf(const FGuid& InId) const
	{
		return Primitives.Ids.IndexOfByKey(InId);
	}

	/** Whether the primitive with the given id is erased fully at the given point of its own space */
	bool IsErasedAt(const FGuid& InId, FVector2f InPoint) const
	{
		return IsErased(GeometryErase, IndexOf(InId), InPoint);
	}

	/** How much of the primitive with the given id is left at the given point of its own space */
	float GetVisibilityAt(const FGuid& InId, FVector2f InPoint) const
	{
		return GetEraseVisibility(GeometryErase, IndexOf(InId), InPoint);
	}

	/** Ids of the primitives overlapping a small box around the given point */
	TSet<FGuid> GetPrimitivesAt(FVector2f InPoint) const
	{
		return GetPrimitivesIn(FBox2f::BuildAABB(InPoint, FVector2f(1.f)));
	}

	/** Ids of the primitives whose shown geometry overlaps the given box */
	TSet<FGuid> GetPrimitivesIn(const FBox2f& InBox) const
	{
		TSet<FGuid> Ids;
		ForEachOverlappingPrimitive(GeometryScene, GeometryErase, Placement, Primitives, InBox,
			[&Ids](const FGuid& InId)
			{
				Ids.Add(InId);
				return true;
			});
		return Ids;
	}

	FGeometryPrimitives Primitives;
	FGeometryCache GeometryCache;
	FGeometryScene GeometryScene;
	FGeometrySceneErase GeometryErase;
	FGeometryScenePlacement Placement;
};

/** Returns whether both builds erase the same parts of the primitive at the given index. They can list its entries in a different order. */
bool ErasesSameParts(const FBuiltScene& InA, const FBuiltScene& InB, int32 InPrimitiveIndex)
{
	const FGeometryPrimitiveErase* const EraseA = InA.GeometryErase.Primitives[InPrimitiveIndex].Get();
	const FGeometryPrimitiveErase* const EraseB = InB.GeometryErase.Primitives[InPrimitiveIndex].Get();
	if (!EraseA || !EraseB)
	{
		return EraseA == EraseB;
	}

	const bool bSameGrid = EraseA->Origin == EraseB->Origin
		&& EraseA->CellSize == EraseB->CellSize
		&& EraseA->Width == EraseB->Width
		&& EraseA->Height == EraseB->Height;
	if (!bSameGrid || EraseA->Points.Num() != EraseB->Points.Num() || EraseA->Strokes.Num() != EraseB->Strokes.Num())
	{
		return false;
	}

	for (int32 CellIndex = 0; CellIndex < EraseA->Width * EraseA->Height; ++CellIndex)
	{
		if (EraseA->IsCellErased(CellIndex) != EraseB->IsCellErased(CellIndex)
			|| EraseA->GetCellEntries(CellIndex).Num() != EraseB->GetCellEntries(CellIndex).Num())
		{
			return false;
		}
	}

	// Below half of one 8-bit step, the visibility depends on the order of the strokes
	constexpr float MinVisibility = 0.5f * (1.f / 255.f);
	constexpr float Tolerance = 1e-5f;

	const FBox2f Bounds = InA.GeometryCache.Entries[InPrimitiveIndex].Mesh.Bounds;
	const FIntPoint SampleCount(FMath::CeilToInt(Bounds.GetSize().X), FMath::CeilToInt(Bounds.GetSize().Y));
	for (int32 SampleY = 0; SampleY < SampleCount.Y; ++SampleY)
	{
		for (int32 SampleX = 0; SampleX < SampleCount.X; ++SampleX)
		{
			const FVector2f Point = Bounds.Min + FVector2f(static_cast<float>(SampleX) + 0.5f, static_cast<float>(SampleY) + 0.5f);
			if (IsErased(InA.GeometryErase, InPrimitiveIndex, Point) != IsErased(InB.GeometryErase, InPrimitiveIndex, Point))
			{
				return false;
			}

			const float VisibilityA = GetEraseVisibility(InA.GeometryErase, InPrimitiveIndex, Point);
			const float VisibilityB = GetEraseVisibility(InB.GeometryErase, InPrimitiveIndex, Point);
			const bool bBothHidden = VisibilityA < MinVisibility && VisibilityB < MinVisibility;
			if (!bBothHidden && !FMath::IsNearlyEqual(VisibilityA, VisibilityB, Tolerance))
			{
				return false;
			}
		}
	}
	return true;
}

} // Anonymous namespace
} // Private

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersSceneDataTest, "VirtualProduction.Doodle.Erasers.SceneData", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersSceneDataTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;
	const FGuid LineA = Private::AddFreeLine(Scene, FVector2f(0.f, 10.f), FVector2f(100.f, 10.f), 10.f, 1);
	const FGuid LineB = Private::AddFreeLine(Scene, FVector2f(0.f, 50.f), FVector2f(100.f, 50.f), 10.f, 2);
	Scene.MarkDirty();

	constexpr float EraserSize = 20.f;
	const FVector2f Path[] = { FVector2f(50.f, 0.f), FVector2f(50.f, 30.f) };

	bool bResult = true;
	bResult &= TestFalse(TEXT("Erasing primitives the scene doesn't have changes nothing"), Private::Erase(Scene, Path, EraserSize, { FGuid::NewGuid() }));
	bResult &= TestEqual(TEXT("No eraser without anything to erase"), Scene.Erasers.Num(), 0);

	const FGuid GeometryChangeId = Scene.GetGeometryChangeId();
	const FGuid EraseChangeId = Scene.GetEraseChangeId();
	const FGuid TransformChangeId = Scene.GetTransformChangeId();

	bResult &= TestTrue(TEXT("Erasing the first line changes the scene"), Private::Erase(Scene, Path, EraserSize, { LineA }));
	bResult &= TestTrue(TEXT("Erasing keeps the geometry change id"), Scene.GetGeometryChangeId() == GeometryChangeId);
	bResult &= TestTrue(TEXT("Erasing keeps the transform change id"), Scene.GetTransformChangeId() == TransformChangeId);
	bResult &= TestTrue(TEXT("Erasing changes the erase change id"), Scene.GetEraseChangeId() != EraseChangeId);

	// Many points along a straight path
	TArray<FVector2f> MultiPointPath;
	for (float Y = 40.f; Y <= 60.f; Y += 2.5f)
	{
		MultiPointPath.Add(FVector2f(50.f, Y));
	}

	Private::Erase(Scene, MultiPointPath, EraserSize, { LineB });
	const FDoodleFreeLineErasers& FreeLineErasers = Scene.Erasers.FreeLines;
	bResult &= TestEqual(TEXT("One eraser per drag"), Scene.Erasers.Num(), 2);
	bResult &= TestTrue(TEXT("The second placement erases the second line"), FreeLineErasers.GetPlacements().GetPrimitiveIds()[1] == LineB);
	bResult &= TestEqual(TEXT("A straight path keeps only its ends"), FreeLineErasers.GetPoints(1).Num(), 2);

	// A straight path along the second line whose width swells in the middle
	FErasePath SwellingPath;
	for (float X = 10.f; X <= 90.f; X += 10.f)
	{
		SwellingPath.Points.Add(FVector2f(X, 50.f));
		SwellingPath.Scales.Add(X == 50.f ? 1.5f : 1.f);
	}
	SwellingPath.Runs.Add(FEraseRun{ .PrimitiveId = LineB, .PointCount = SwellingPath.Points.Num() });

	ErasePrimitives(Scene, FGuid::NewGuid(), SwellingPath, FEraserStyle{ .Size = EraserSize });
	bResult &= TestTrue(TEXT("Simplifying keeps the point where only the width changes"), FreeLineErasers.GetStrokeScales(2).Contains(1.5f));
	bResult &= TestTrue(TEXT("An eraser without a style erases fully, with a hard edge"), FreeLineErasers.GetStyle(2).Tip.IsHard());

	// One soft stroke over both lines
	Private::Erase(Scene, Path, FEraserStyle{ .Size = EraserSize, .Tip = { .Opacity = 0.5f, .Hardness = 0.25f } }, { LineA, LineB });
	bResult &= TestEqual(TEXT("A stroke over two lines adds one eraser"), FreeLineErasers.Num(), 4);
	bResult &= TestTrue(TEXT("The eraser is placed on both lines"), FreeLineErasers.GetPlacements().Num() == 5
		&& FreeLineErasers.GetPlacements().GetEraserIndices()[3] == 3
		&& FreeLineErasers.GetPlacements().GetEraserIndices()[4] == 3);
	bResult &= TestTrue(TEXT("Both placements share the eraser's points"), FreeLineErasers.GetPlacementPoints(3).GetData() == FreeLineErasers.GetPlacementPoints(4).GetData());
	bResult &= TestEqual(TEXT("The eraser keeps the stroke's opacity"), FreeLineErasers.GetStyle(3).Tip.Opacity, 0.5f);
	bResult &= TestEqual(TEXT("The eraser keeps the stroke's hardness"), FreeLineErasers.GetStyle(3).Tip.Hardness, 0.25f);

	bResult &= TestFalse(TEXT("An eraser with no opacity changes nothing"), Private::Erase(Scene, Path, FEraserStyle{ .Size = EraserSize, .Tip = { .Opacity = 0.f } }, { LineA }));

	Private::Erase(Scene, Path, FEraserStyle{ .Size = EraserSize, .Tip = { .Opacity = 2.f, .Hardness = -1.f } }, { LineB });
	bResult &= TestTrue(TEXT("Styles are kept between 0 and 1"), FreeLineErasers.GetStyle(4).Tip.Opacity == 1.f && FreeLineErasers.GetStyle(4).Tip.Hardness == 0.f);

	// The first eraser is only placed on the first line. The soft stroke's eraser is placed on both.
	RemovePrimitives(Scene, { LineA });
	bResult &= TestEqual(TEXT("Removing a line removes the erasers placed only on it"), Scene.Erasers.Num(), 4);
	bResult &= TestTrue(TEXT("The placements left erase the second line"), Algo::AllOf(FreeLineErasers.GetPlacements().GetPrimitiveIds(),
		[LineB](const FGuid& InId)
		{
			return InId == LineB;
		}));
	bResult &= TestTrue(TEXT("The placements left use the erasers left"), TArray<int32>(FreeLineErasers.GetPlacements().GetEraserIndices()) == TArray<int32>{ 0, 1, 2, 3 });
	bResult &= TestEqual(TEXT("The erasers left keep their paths"), FreeLineErasers.GetPoints(0).Num(), 2);
	bResult &= TestEqual(TEXT("The erasers left keep their styles"), FreeLineErasers.GetStyle(2).Tip.Opacity, 0.5f);

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersOldSaveTest, "VirtualProduction.Doodle.Erasers.OldSave", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersOldSaveTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;
	const FGuid LineA = Private::AddFreeLine(Scene, FVector2f(0.f, 10.f), FVector2f(100.f, 10.f), 10.f, 1);
	const FGuid LineB = Private::AddFreeLine(Scene, FVector2f(0.f, 50.f), FVector2f(100.f, 50.f), 10.f, 2);

	// Older saves keep the free line erasers in arrays of their own, with one eraser for each erased primitive. This save has no hardnesses.
	const FString OldErasers = FString::Printf(TEXT("(Ids=(%s,%s),PrimitiveIds=(%s,%s),BrushSizes=(20.0,10.0),Opacities=(1.0,0.5),")
		TEXT("Strokes=(PointRanges=(0,2),Points=((X=50.0,Y=0.0),(X=50.0,Y=20.0),(X=40.0,Y=50.0),(X=60.0,Y=50.0)),StrokeRanges=(0,0)))"),
		*FGuid::NewGuid().ToString(), *FGuid::NewGuid().ToString(), *LineA.ToString(), *LineB.ToString());

	const UScriptStruct* const ErasersStruct = FDoodleErasers::StaticStruct();
	if (!TestNotNull(TEXT("The older erasers are imported"), ErasersStruct->ImportText(*OldErasers, &Scene.Erasers, nullptr, PPF_UseDeprecatedProperties, nullptr, ErasersStruct->GetName())))
	{
		return false;
	}

	FArchive Loading;
	Loading.SetIsLoading(true);
	Scene.Erasers.PostSerialize(Loading);

	const FDoodleFreeLineErasers& Erasers = Scene.Erasers.FreeLines;
	bool bResult = TestTrue(TEXT("Each older eraser is placed on its primitive"), TArray<FGuid>(Erasers.GetPlacements().GetPrimitiveIds()) == TArray<FGuid>{ LineA, LineB });
	bResult &= TestTrue(TEXT("An older eraser keeps its size and opacity, and erases with a hard edge without a saved hardness"), Erasers.Num() == 2
		&& Erasers.GetStyle(1).Size == 10.f
		&& Erasers.GetStyle(1).Tip.Opacity == 0.5f
		&& Erasers.GetStyle(1).Tip.Hardness == 1.f);

	Private::FBuiltScene Built;
	Built.Build(Scene);
	bResult &= TestTrue(TEXT("An older eraser erases its primitive along its whole path"), Built.IsErasedAt(LineA, FVector2f(50.f, 14.f)));

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersRunsTest, "VirtualProduction.Doodle.Erasers.Runs", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersRunsTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;
	// The second line is moved onto the first one
	const FGuid LineA = Private::AddFreeLine(Scene, FVector2f(0.f, 30.f), FVector2f(100.f, 30.f), 10.f, 1);
	const FGuid LineB = Private::AddFreeLine(Scene, FVector2f(0.f, 25.f), FVector2f(100.f, 25.f), 10.f, 2);
	OffsetPrimitives(Scene, FScenePrimitiveIndices::Find(Scene, { LineB }), FVector2f(0.f, 5.f));

	// A straight path along the lines, with a point every 10 units. The first line has two runs, and the second line has one run between them.
	FErasePath Path;
	for (int32 PointIndex = 0; PointIndex <= 10; ++PointIndex)
	{
		Path.Points.Add(FVector2f(PointIndex * 10.f, 30.f));
	}
	Path.Runs =
		{
			FEraseRun{ .PrimitiveId = LineA, .FirstPoint = 0, .PointCount = 4 },
			FEraseRun{ .PrimitiveId = LineB, .FirstPoint = 2, .PointCount = 6 },
			FEraseRun{ .PrimitiveId = LineA, .FirstPoint = 7, .PointCount = 4 },
			FEraseRun{ .PrimitiveId = FGuid::NewGuid(), .FirstPoint = 0, .PointCount = 11 },
			FEraseRun{ .PrimitiveId = LineB, .FirstPoint = 9, .PointCount = 4 },
		};

	bool bResult = TestTrue(TEXT("Erasing the runs changes the scene"), ErasePrimitives(Scene, FGuid::NewGuid(), Path, FEraserStyle{ .Size = 20.f }));

	const FDoodleFreeLineErasers& Erasers = Scene.Erasers.FreeLines;
	if (!TestEqual(TEXT("One eraser for the whole path"), Erasers.Num(), 1)
		|| !TestEqual(TEXT("One placement for each run on a primitive of the scene, inside the path"), Erasers.GetPlacements().Num(), 3))
	{
		return false;
	}

	// The cuts are at points 0, 2, 3, 7 and 10. Every piece between them is straight.
	const TConstArrayView<FVector2f> Points = Erasers.GetPoints(0);
	bResult &= TestEqual(TEXT("The eraser keeps only the ends of the runs"), Points.Num(), 5);

	const TConstArrayView<FVector2f> FirstRun = Erasers.GetPlacementPoints(0);
	const TConstArrayView<FVector2f> MiddleRun = Erasers.GetPlacementPoints(1);
	const TConstArrayView<FVector2f> LastRun = Erasers.GetPlacementPoints(2);
	bResult &= TestTrue(TEXT("The first run keeps its ends and the cut inside it"), FirstRun.Num() == 3 && FirstRun[0] == Path.Points[0] && FirstRun[1] == Path.Points[2] && FirstRun[2] == Path.Points[3]);
	bResult &= TestTrue(TEXT("The middle run keeps its ends and the cut inside it"), MiddleRun.Num() == 3 && MiddleRun[0] == Path.Points[2] && MiddleRun[1] == Path.Points[3] && MiddleRun[2] == Path.Points[7]);
	bResult &= TestTrue(TEXT("The last run keeps its ends"), LastRun.Num() == 2 && LastRun[0] == Path.Points[7] && LastRun[1] == Path.Points[10]);
	bResult &= TestTrue(TEXT("Runs that overlap share their points"), MiddleRun.GetData() == FirstRun.GetData() + 1);
	bResult &= TestTrue(TEXT("Each placement keeps its primitive's offset"), Erasers.GetPlacements().GetPrimitiveOffsets()[1] == FVector2f(0.f, 5.f) && Erasers.GetPlacements().GetPrimitiveOffsets()[2] == FVector2f::ZeroVector);

	Private::FBuiltScene Built;
	Built.Build(Scene);

	bResult &= TestTrue(TEXT("The first line is erased under its first run"), Built.IsErasedAt(LineA, FVector2f(10.f, 30.f)));
	bResult &= TestFalse(TEXT("The gap between the runs of the first line is left alone"), Built.IsErasedAt(LineA, FVector2f(50.f, 30.f)));
	bResult &= TestTrue(TEXT("The first line is erased under its last run"), Built.IsErasedAt(LineA, FVector2f(90.f, 30.f)));
	bResult &= TestTrue(TEXT("The moved line is erased under its run, in its own space"), Built.IsErasedAt(LineB, FVector2f(50.f, 25.f)));
	bResult &= TestFalse(TEXT("The moved line isn't erased past its run"), Built.IsErasedAt(LineB, FVector2f(95.f, 25.f)));

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersRunGapsTest, "VirtualProduction.Doodle.Erasers.RunGaps", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersRunGapsTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;
	const FGuid Line = Private::AddFreeLine(Scene, FVector2f(0.f, 30.f), FVector2f(200.f, 30.f), 40.f, 1);

	// The path runs along the line with a point every 20 units, but leaves the line between its two runs. The second run is half as wide.
	FErasePath Path;
	for (int32 PointIndex = 0; PointIndex <= 10; ++PointIndex)
	{
		const bool bInGap = PointIndex >= 4 && PointIndex <= 6;
		Path.Points.Add(FVector2f(PointIndex * 20.f, bInGap ? 100.f + PointIndex * 10.f : 30.f));
		Path.Scales.Add(PointIndex < 7 ? 1.f : 0.5f);
	}
	Path.Runs =
		{
			FEraseRun{ .PrimitiveId = Line, .FirstPoint = 0, .PointCount = 4 },
			FEraseRun{ .PrimitiveId = Line, .FirstPoint = 7, .PointCount = 4 },
		};
	ErasePrimitives(Scene, FGuid::NewGuid(), Path, FEraserStyle{ .Size = 20.f });

	Private::FBuiltScene Built;
	Built.Build(Scene);

	bool bResult = TestEqual(TEXT("The eraser keeps no point of the gap between the runs"), Scene.Erasers.FreeLines.GetAllPoints().Num(), 4);
	bResult &= TestFalse(TEXT("The gap between the runs isn't erased"), Built.IsErasedAt(Line, FVector2f(100.f, 30.f)));
	bResult &= TestTrue(TEXT("The second run erases along its points"), Built.IsErasedAt(Line, FVector2f(170.f, 33.f)));
	bResult &= TestFalse(TEXT("The second run is only as wide as its scales"), Built.IsErasedAt(Line, FVector2f(170.f, 37.f)));

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersErasedAreaTest, "VirtualProduction.Doodle.Erasers.ErasedArea", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersErasedAreaTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;
	const FGuid Line = Private::AddFreeLine(Scene, FVector2f(0.f, 10.f), FVector2f(100.f, 10.f), 10.f, 1);

	// Along the line, from light to full pressure. The radius grows from 1 to 7.5.
	const FErasePath TaperedPath
		{
			.Points = { FVector2f(20.f, 10.f), FVector2f(80.f, 10.f) },
			.Scales = { 0.2f, 1.5f },
			.Runs = { FEraseRun{ .PrimitiveId = Line, .PointCount = 2 } },
		};
	ErasePrimitives(Scene, FGuid::NewGuid(), TaperedPath, FEraserStyle{ .Size = 10.f });

	Private::FBuiltScene Built;
	Built.Build(Scene);

	bool bResult = true;
	bResult &= TestTrue(TEXT("Erased under the path"), Built.IsErasedAt(Line, FVector2f(50.f, 10.f)));
	bResult &= TestFalse(TEXT("Not erased before the start of the path"), Built.IsErasedAt(Line, FVector2f(15.f, 10.f)));
	bResult &= TestFalse(TEXT("Not erased past the end of the path"), Built.IsErasedAt(Line, FVector2f(90.f, 10.f)));
	bResult &= TestFalse(TEXT("A light press erases a thin area"), Built.IsErasedAt(Line, FVector2f(20.f, 13.f)));
	bResult &= TestTrue(TEXT("A full press erases a wide area"), Built.IsErasedAt(Line, FVector2f(80.f, 13.f)));

	// The erase data is in the line's own space, so moving the line keeps it.
	const TSharedPtr<const FGeometryPrimitiveErase> EraseBeforeMove = Built.GeometryErase.Primitives[Built.IndexOf(Line)];

	const FVector2f Offset(0.f, 100.f);
	OffsetPrimitives(Scene, FScenePrimitiveIndices::Find(Scene, { Line }), Offset);
	Built.Build(Scene);

	bResult &= TestTrue(TEXT("Moving the line keeps its erase data"), EraseBeforeMove.IsValid() && Built.GeometryErase.Primitives[Built.IndexOf(Line)] == EraseBeforeMove);
	bResult &= TestTrue(TEXT("The moved line is still erased under the path"), Built.IsErasedAt(Line, FVector2f(50.f, 10.f)));

	Private::Erase(Scene, { FVector2f(95.f, 100.f), FVector2f(95.f, 120.f) }, 10.f, { Line });
	Built.Build(Scene);
	bResult &= TestTrue(TEXT("Erasing the moved line erases where it is now"), Built.IsErasedAt(Line, FVector2f(95.f, 10.f)));

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersHitTestTest, "VirtualProduction.Doodle.Erasers.HitTest", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersHitTestTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;

	// Erased all over, by a path wider than the line
	const FGuid ErasedLine = Private::AddFreeLine(Scene, FVector2f(0.f, 10.f), FVector2f(100.f, 10.f), 10.f, 1);
	Private::Erase(Scene, { FVector2f(-20.f, 10.f), FVector2f(120.f, 10.f) }, 40.f, { ErasedLine });

	// A wide line with a hole in its middle
	const FGuid Line = Private::AddFreeLine(Scene, FVector2f(0.f, 100.f), FVector2f(400.f, 100.f), 40.f, 2);
	Private::Erase(Scene, { FVector2f(200.f, 100.f) }, 20.f, { Line });

	Private::FBuiltScene Built;
	Built.Build(Scene);

	bool bResult = true;
	bResult &= TestFalse(TEXT("Clicking a fully erased line doesn't select it"), Built.GetPrimitivesAt(FVector2f(50.f, 10.f)).Contains(ErasedLine));
	bResult &= TestFalse(TEXT("A box around a line erased all over doesn't select it"), Built.GetPrimitivesIn(FBox2f(FVector2f(-50.f, -40.f), FVector2f(150.f, 60.f))).Contains(ErasedLine));

	bResult &= TestFalse(TEXT("Clicking the hole doesn't select the line"), Built.GetPrimitivesAt(FVector2f(200.f, 100.f)).Contains(Line));
	bResult &= TestTrue(TEXT("Clicking next to the hole does"), Built.GetPrimitivesAt(FVector2f(200.f, 115.f)).Contains(Line));
	bResult &= TestTrue(TEXT("A box over part of the line and the hole selects it"), Built.GetPrimitivesIn(FBox2f(FVector2f(0.f, 95.f), FVector2f(400.f, 105.f))).Contains(Line));
	bResult &= TestTrue(TEXT("A box around all of the line selects it"), Built.GetPrimitivesIn(FBox2f(FVector2f(-50.f, 50.f), FVector2f(450.f, 150.f))).Contains(Line));

	// The erase data is in the line's own space, so the hole moves with the line
	const FVector2f Offset(50.f, 0.f);
	OffsetPrimitives(Scene, FScenePrimitiveIndices::Find(Scene, { Line }), Offset);
	Built.Build(Scene);

	bResult &= TestFalse(TEXT("Clicking the moved hole doesn't select the line"), Built.GetPrimitivesAt(FVector2f(200.f, 100.f) + Offset).Contains(Line));
	bResult &= TestTrue(TEXT("Clicking where the hole was does"), Built.GetPrimitivesAt(FVector2f(200.f, 100.f)).Contains(Line));

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersCellsTest, "VirtualProduction.Doodle.Erasers.Cells", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersCellsTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;

	// A line wide enough for its erase data to have several rows of cells
	const FGuid Line = Private::AddFreeLine(Scene, FVector2f(0.f, 50.f), FVector2f(100.f, 50.f), 100.f, 1);

	// One straight segment across the whole line, so that its box covers every cell
	Private::Erase(Scene, { FVector2f(-100.f, -100.f), FVector2f(300.f, 300.f) }, 10.f, { Line });

	Private::FBuiltScene Built;
	Built.Build(Scene);

	const FGeometryPrimitiveErase* const Erase = Built.GeometryErase.Primitives[Built.IndexOf(Line)].Get();
	if (!TestNotNull(TEXT("The line has erase data"), Erase))
	{
		return false;
	}

	bool bResult = TestTrue(TEXT("The line's erase data has several rows of cells"), Erase->Height > 2);

	int32 ReachedCellCount = 0;
	for (int32 CellIndex = 0; CellIndex < Erase->Width * Erase->Height; ++CellIndex)
	{
		ReachedCellCount += Erase->IsCellErased(CellIndex) || !Erase->GetCellEntries(CellIndex).IsEmpty() ? 1 : 0;
	}
	bResult &= TestTrue(TEXT("Only the cells near the segment list it"), ReachedCellCount < Erase->Width * Erase->Height);

	// Close to the edge of the erased area on both sides, across the borders of the cells the segment crosses
	bool bErasedAlongPath = true;
	for (float X = 10.f; X <= 90.f; X += 1.f)
	{
		bErasedAlongPath &= Built.IsErasedAt(Line, FVector2f(X + 3.4f, X - 3.4f));
		bErasedAlongPath &= Built.IsErasedAt(Line, FVector2f(X - 3.4f, X + 3.4f));
	}
	bResult &= TestTrue(TEXT("Erased all along the path"), bErasedAlongPath);
	bResult &= TestFalse(TEXT("Whole away from the path"), Built.IsErasedAt(Line, FVector2f(20.f, 50.f)));

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersEraseDataTest, "VirtualProduction.Doodle.Erasers.EraseData", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersEraseDataTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;
	const FGuid ErasedLine = Private::AddFreeLine(Scene, FVector2f(0.f, 10.f), FVector2f(100.f, 10.f), 10.f, 1);
	const FGuid MissedLine = Private::AddFreeLine(Scene, FVector2f(0.f, 50.f), FVector2f(100.f, 50.f), 10.f, 2);
	const FGuid TappedLine = Private::AddFreeLine(Scene, FVector2f(0.f, 90.f), FVector2f(100.f, 90.f), 10.f, 3);
	const FGuid SmallTappedLine = Private::AddFreeLine(Scene, FVector2f(0.f, 130.f), FVector2f(100.f, 130.f), 10.f, 4);

	Private::Erase(Scene, { FVector2f(-20.f, 10.f), FVector2f(120.f, 10.f) }, 40.f, { ErasedLine });

	Private::FBuiltScene Built;
	Built.Build(Scene);

	// Just off the corner of the line's bounds. The disk's box overlaps the bounds, but the disk erases none of the line.
	const FBox2f MissedBounds = Built.GeometryCache.Entries[Built.IndexOf(MissedLine)].Mesh.Bounds;
	constexpr float EraserRadius = 10.f;
	Private::Erase(Scene, { MissedBounds.Min - FVector2f(EraserRadius * 1.2f * UE_HALF_SQRT_2) }, EraserRadius * 2.f, { MissedLine });
	Built.BuildErase(Scene);

	// Returns whether every cell of the erased line is erased all over. Such cells list no segments.
	auto HasOnlyErasedCells = [&Built, &ErasedLine]()
		{
			const FGeometryPrimitiveErase* const Erase = Built.GeometryErase.Primitives[Built.IndexOf(ErasedLine)].Get();
			if (!Erase || !Erase->Entries.IsEmpty())
			{
				return false;
			}
			for (int32 CellIndex = 0; CellIndex < Erase->Width * Erase->Height; ++CellIndex)
			{
				if (!Erase->IsCellErased(CellIndex))
				{
					return false;
				}
			}
			return true;
		};

	bool bResult = true;
	bResult &= TestTrue(TEXT("A line erased all over has only fully erased cells, which list no segments"), HasOnlyErasedCells());
	bResult &= TestTrue(TEXT("A line erased all over is fully erased"), Built.GeometryErase.PrimitiveEraseStates[Built.IndexOf(ErasedLine)] == EGeometryEraseState::Erased);
	bResult &= TestTrue(TEXT("A line that nothing erases is shown"), Built.GeometryErase.PrimitiveEraseStates[Built.IndexOf(MissedLine)] == EGeometryEraseState::Shown);

	// A sample on the edge of the line can land just past its bounds, for example through the rasterizer's snapping
	const FBox2f ErasedBounds = Built.GeometryCache.Entries[Built.IndexOf(ErasedLine)].Mesh.Bounds;
	bResult &= TestTrue(TEXT("Just past the corner of an erased line reads as erased"), Built.IsErasedAt(ErasedLine, ErasedBounds.Min - FVector2f(0.01f)));
	bResult &= TestTrue(TEXT("Just past the far corner too"), Built.IsErasedAt(ErasedLine, ErasedBounds.Max + FVector2f(0.01f)));

	Private::Erase(Scene, { FVector2f(-20.f, 12.f), FVector2f(120.f, 12.f) }, 40.f, { ErasedLine });
	Built.BuildErase(Scene);

	bResult &= TestTrue(TEXT("Erasing over the erased line keeps only fully erased cells"), HasOnlyErasedCells());

	// As thin as an eraser gets
	const FBox2f TappedBounds = Built.GeometryCache.Entries[Built.IndexOf(TappedLine)].Mesh.Bounds;
	const FVector2f TapPoint = TappedBounds.Min + FVector2f(50.25f, 5.25f);
	Private::Erase(Scene, { TapPoint }, 0.5f, { TappedLine });
	Built.BuildErase(Scene);

	bResult &= TestTrue(TEXT("The thinnest tap still erases"), Built.IsErasedAt(TappedLine, TapPoint));

	// Away from the corners of the line's triangles and of its cells, which are 4 wide from the corner of the bounds
	const FBox2f SmallTappedBounds = Built.GeometryCache.Entries[Built.IndexOf(SmallTappedLine)].Mesh.Bounds;
	const FVector2f SmallTapPoint = SmallTappedBounds.Min + FVector2f(70.4f, 5.2f);
	Private::Erase(Scene, { SmallTapPoint }, 0.5f, { SmallTappedLine });
	Built.BuildErase(Scene);

	bResult &= TestTrue(TEXT("A small tap away from the corners still erases"), Built.IsErasedAt(SmallTappedLine, SmallTapPoint));
	bResult &= TestTrue(TEXT("A line with a small tap has erased parts, so drawing tests it at each sample")
		, Built.GeometryErase.PrimitiveEraseStates[Built.IndexOf(SmallTappedLine)] == EGeometryEraseState::Any);

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersNarrowingTest, "VirtualProduction.Doodle.Erasers.Narrowing", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersNarrowingTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;
	const FGuid Line = Private::AddFreeLine(Scene, FVector2f(0.f, 50.f), FVector2f(100.f, 50.f), 100.f, 1);

	Private::FBuiltScene Built;
	Built.Build(Scene);

	// Cells are 4 wide from the corner of the bounds. The path starts below a cell.
	// Near the cell's middle the path is much narrower than near the cell's corner.
	const FVector2f CellCorner = Built.GeometryCache.Entries[Built.IndexOf(Line)].Mesh.Bounds.Min + FVector2f(40.f, 40.f);
	const FVector2f Start = CellCorner + FVector2f(0.5f, -9.8f);
	const FVector2f End = Start + FVector2f(7.f, 0.f);
	constexpr float BrushRadius = 10.f;
	constexpr float EndScale = 0.05f;
	const FErasePath Path
		{
			.Points = { Start, End },
			.Scales = { 1.f, EndScale },
			.Runs = { FEraseRun{ .PrimitiveId = Line, .PointCount = 2 } },
		};
	ErasePrimitives(Scene, FGuid::NewGuid(), Path, FEraserStyle{ .Size = BrushRadius * 2.f });
	Built.BuildErase(Scene);

	// Everywhere within the radius at the closest point of the path, clear of the edge
	constexpr float Step = 0.1f;
	constexpr int32 StepCount = 240;
	bool bErasedUnderPath = true;
	for (int32 StepY = 0; StepY <= StepCount; ++StepY)
	{
		for (int32 StepX = 0; StepX <= StepCount; ++StepX)
		{
			const FVector2f Point = Start + FVector2f(static_cast<float>(StepX), static_cast<float>(StepY)) * Step - FVector2f(BrushRadius + 2.f);
			const float Alpha = FMath::Clamp((Point.X - Start.X) / (End.X - Start.X), 0.f, 1.f);
			const float Radius = BrushRadius * FMath::Lerp(1.f, EndScale, Alpha);
			if (FVector2f::Distance(Point, FMath::Lerp(Start, End, Alpha)) < Radius - 0.01f)
			{
				bErasedUnderPath &= Built.IsErasedAt(Line, Point);
			}
		}
	}
	return TestTrue(TEXT("Erased everywhere under a path that narrows quickly"), bErasedUnderPath);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersThinGapTest, "VirtualProduction.Doodle.Erasers.ThinGap", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersThinGapTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;
	const FGuid Line = Private::AddFreeLine(Scene, FVector2f(0.f, 50.f), FVector2f(100.f, 50.f), 100.f, 1);

	Private::FBuiltScene Built;
	Built.Build(Scene);

	// Two erasers cover all of the line but a gap across it, far thinner than a pixel. It is away from the borders of the cells, which are 4 wide.
	const FBox2f Bounds = Built.GeometryCache.Entries[Built.IndexOf(Line)].Mesh.Bounds;
	const float GapBottom = Bounds.Min.Y + 50.37f;
	const float GapTop = GapBottom + 0.02f;

	constexpr float EraserRadius = 300.f;
	const float Left = Bounds.Min.X - EraserRadius;
	const float Right = Bounds.Max.X + EraserRadius;

	Private::Erase(Scene, { FVector2f(Left, GapBottom - EraserRadius), FVector2f(Right, GapBottom - EraserRadius) }, EraserRadius * 2.f, { Line });
	Private::Erase(Scene, { FVector2f(Left, GapTop + EraserRadius), FVector2f(Right, GapTop + EraserRadius) }, EraserRadius * 2.f, { Line });

	Built.BuildErase(Scene);

	const FVector2f GapPoint(Bounds.Min.X + 70.21f, 0.5f * (GapBottom + GapTop));

	bool bResult = true;
	bResult &= TestFalse(TEXT("The gap between the erasers is shown"), Built.IsErasedAt(Line, GapPoint));
	bResult &= TestTrue(TEXT("The line with a gap is both shown and erased"), Built.GeometryErase.PrimitiveEraseStates[Built.IndexOf(Line)] == EGeometryEraseState::Any);
	bResult &= TestTrue(TEXT("A marquee around the whole line selects it"), Built.GetPrimitivesIn(Bounds.ExpandBy(10.f)).Contains(Line));
	bResult &= TestTrue(TEXT("Clicking the gap selects the line"), Built.GetPrimitivesAt(GapPoint).Contains(Line));
	bResult &= TestTrue(TEXT("An eraser over the gap finds the line"), Built.GetPrimitivesIn(FBox2f::BuildAABB(GapPoint + FVector2f(0.f, 6.f), FVector2f(10.f))).Contains(Line));
	bResult &= TestFalse(TEXT("Clicking next to the gap doesn't select the line"), Built.GetPrimitivesAt(GapPoint + FVector2f(0.f, 10.f)).Contains(Line));

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersAddedTest, "VirtualProduction.Doodle.Erasers.Added", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersAddedTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;

	// A line wide enough for its erase data to have several cells
	const FGuid WideLine = Private::AddFreeLine(Scene, FVector2f(0.f, 50.f), FVector2f(300.f, 50.f), 100.f, 1);
	const FGuid OtherLine = Private::AddFreeLine(Scene, FVector2f(0.f, 200.f), FVector2f(100.f, 200.f), 10.f, 2);

	Private::Erase(Scene, { FVector2f(20.f, 20.f), FVector2f(150.f, 80.f) }, 10.f, { WideLine });

	Private::FBuiltScene Built;
	Built.Build(Scene);

	// The erase data built on top of the last build has to match a build from nothing
	auto MatchesNewBuild = [this, &Scene, &Built](const TCHAR* InWhat)
		{
			Private::FBuiltScene NewBuild;
			NewBuild.Build(Scene);

			const FGeometrySceneErase& Added = Built.GeometryErase;
			const FGeometrySceneErase& New = NewBuild.GeometryErase;
			bool bSame = Added.PrimitiveEraseStates == New.PrimitiveEraseStates
				&& Added.Primitives.Num() == New.Primitives.Num();

			for (int32 PrimitiveIndex = 0; bSame && PrimitiveIndex < Added.Primitives.Num(); ++PrimitiveIndex)
			{
				bSame = Private::ErasesSameParts(Built, NewBuild, PrimitiveIndex);
			}
			return TestTrue(InWhat, bSame);
		};

	bool bResult = true;

	// Across the first eraser
	Private::Erase(Scene, { FVector2f(100.f, 20.f), FVector2f(100.f, 80.f) }, 10.f, { WideLine });
	Built.BuildErase(Scene);
	bResult &= MatchesNewBuild(TEXT("Adding an eraser gives the same erase data as building it from every eraser"));

	const FDoodleScene SceneBefore = Scene;

	Private::Erase(Scene, { FVector2f(60.f, 20.f), FVector2f(60.f, 80.f) }, FEraserStyle{ .Size = 10.f, .Tip = { .Opacity = 0.5f, .Hardness = 0.5f } }, { WideLine });
	Built.BuildErase(Scene);
	bResult &= MatchesNewBuild(TEXT("Adding a soft eraser gives the same erase data too"));

	// Many erasers over the same cells, one at a time
	for (int32 StrokeIndex = 0; StrokeIndex < 6; ++StrokeIndex)
	{
		const float X = 64.f + 4.f * static_cast<float>(StrokeIndex);
		Private::Erase(Scene, { FVector2f(X, 20.f), FVector2f(X, 80.f) }, 10.f, { WideLine });
		Built.BuildErase(Scene);
	}
	bResult &= MatchesNewBuild(TEXT("Adding many erasers over the same cells gives the same erase data too"));

	// Many soft erasers over the same cells, one at a time
	for (int32 StrokeIndex = 0; StrokeIndex < 6; ++StrokeIndex)
	{
		const float X = 104.f + 4.f * static_cast<float>(StrokeIndex);
		Private::Erase(Scene, { FVector2f(X, 20.f), FVector2f(X, 80.f) }, FEraserStyle{ .Size = 10.f, .Tip = { .Opacity = 0.5f, .Hardness = 0.5f } }, { WideLine });
		Built.BuildErase(Scene);
	}
	bResult &= MatchesNewBuild(TEXT("Adding many soft erasers over the same cells gives the same erase data too"));

	// Wide enough to erase all of cells the earlier erasers reached
	Private::Erase(Scene, { FVector2f(40.f, 50.f), FVector2f(80.f, 50.f) }, 120.f, { WideLine });
	Built.BuildErase(Scene);
	bResult &= MatchesNewBuild(TEXT("Adding a wide eraser over the others gives the same erase data too"));

	// Thinner than the others
	Private::Erase(Scene, { FVector2f(200.f, 50.f), FVector2f(260.f, 50.f) }, 4.f, { WideLine });
	Built.BuildErase(Scene);
	bResult &= MatchesNewBuild(TEXT("Adding a thinner eraser gives the same erase data too"));

	Private::Erase(Scene, { FVector2f(270.f, 50.f), FVector2f(290.f, 50.f) }, FEraserStyle{ .Size = 4.f, .Tip = { .Opacity = 0.5f, .Hardness = 0.5f } }, { WideLine });
	Built.BuildErase(Scene);
	bResult &= MatchesNewBuild(TEXT("Adding a thinner soft eraser gives the same erase data too"));

	Private::EraseArea(Scene, Private::MakeRectangle(FVector2f(150.f, 30.f), FVector2f(190.f, 70.f)), 1.f, { WideLine });
	Built.BuildErase(Scene);
	bResult &= MatchesNewBuild(TEXT("Adding an area eraser gives the same erase data too"));

	Private::EraseArea(Scene, Private::MakeEllipse(FVector2f(170.f, 20.f), FVector2f(230.f, 80.f)), 0.5f, { WideLine });
	Private::EraseArea(Scene, Private::MakeTriangle(FVector2f(240.f, 20.f), FVector2f(220.f, 80.f), FVector2f(280.f, 80.f)), 1.f, { WideLine });
	Built.BuildErase(Scene);
	bResult &= MatchesNewBuild(TEXT("Adding a partial area eraser and another area eraser at once gives the same erase data too"));

	// These shapes reach cells that the wide eraser didn't erase, so they add entries
	Private::EraseArea(Scene, Private::MakeLasso(Private::MakeDoubleLoop(FVector2f(310.f, 50.f), 30.f, 20.f)), 0.5f, { WideLine });
	Built.BuildErase(Scene);
	bResult &= MatchesNewBuild(TEXT("Adding a lasso eraser gives the same erase data too"));

	Private::EraseArea(Scene, Private::MakeEllipse(FVector2f(290.f, 20.f), FVector2f(340.f, 80.f)), FEraserStyle{ .Size = 10.f, .Tip = { .Opacity = 0.5f, .Hardness = 0.5f } }, { WideLine });
	Private::EraseArea(Scene, Private::MakeLasso(Private::MakeDoubleLoop(FVector2f(250.f, 50.f), 25.f, 15.f)), FEraserStyle{ .Size = 6.f, .Tip = { .Hardness = 0.5f } }, { WideLine });
	Built.BuildErase(Scene);
	bResult &= MatchesNewBuild(TEXT("Adding area erasers with a soft edge gives the same erase data too"));

	Private::EraseArea(Scene, Private::MakeRectangle(FVector2f(120.f, 10.f), FVector2f(160.f, 40.f)), FEraserStyle{ .Size = 8.f, .Tip = { .Opacity = 0.5f, .Hardness = 0.5f } }, { WideLine });
	Private::EraseArea(Scene, Private::MakeRectangle(FVector2f(200.f, 60.f), FVector2f(230.f, 90.f)), FEraserStyle{ .Size = 12.f, .Tip = { .Hardness = 0.5f } }, { WideLine });
	Built.BuildErase(Scene);
	bResult &= MatchesNewBuild(TEXT("Adding rectangle erasers with a soft edge gives the same erase data too"));

	Private::EraseArea(Scene, Private::MakeLine(FVector2f(300.f, 10.f), FVector2f(340.f, 90.f)), FEraserStyle{ .Size = 6.f, .Tip = { .Opacity = 0.5f, .Hardness = 0.5f } }, { WideLine });
	Built.BuildErase(Scene);
	bResult &= MatchesNewBuild(TEXT("Adding a straight line eraser gives the same erase data too"));

	Private::Erase(Scene, { FVector2f(50.f, 190.f), FVector2f(50.f, 210.f) }, 10.f, { OtherLine });
	Built.BuildErase(Scene);
	bResult &= MatchesNewBuild(TEXT("Erasing another line gives the same erase data too"));
	bResult &= TestTrue(TEXT("The other line is erased under its eraser"), Built.IsErasedAt(OtherLine, FVector2f(50.f, 200.f)));

	// Removes the last erasers
	Scene = SceneBefore;
	Built.BuildErase(Scene);
	bResult &= MatchesNewBuild(TEXT("Removing the last erasers gives the same erase data too"));

	// Changing a line's geometry builds its cache entry anew, which has to get the erase data back
	Scene.FreeLines.SetPoints(Scene.FreeLines.GetPrimitiveIds().IndexOfByKey(WideLine), { FVector2f(0.f, 50.f), FVector2f(400.f, 50.f) });
	Scene.MarkDirty();
	Built.Build(Scene);
	bResult &= TestTrue(TEXT("A line whose geometry changed stays erased"), Built.IsErasedAt(WideLine, FVector2f(100.f, 50.f)));

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersUndoThenEraseTest, "VirtualProduction.Doodle.Erasers.UndoThenErase", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersUndoThenEraseTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;
	const FGuid Line = Private::AddFreeLine(Scene, FVector2f(0.f, 10.f), FVector2f(100.f, 10.f), 10.f, 1);
	const FDoodleScene SceneBefore = Scene;

	Private::Erase(Scene, { FVector2f(20.f, 0.f), FVector2f(20.f, 20.f) }, 10.f, { Line });

	Private::FBuiltScene Built;
	Built.Build(Scene);

	// Undoes the erase and erases elsewhere before the next build, so the line has as many placements as at the last build
	Scene = SceneBefore;
	Private::Erase(Scene, { FVector2f(80.f, 0.f), FVector2f(80.f, 20.f) }, 10.f, { Line });
	Built.BuildErase(Scene);

	bool bResult = TestFalse(TEXT("The undone eraser doesn't erase the line"), Built.IsErasedAt(Line, FVector2f(20.f, 10.f)));
	bResult &= TestTrue(TEXT("The new eraser erases the line"), Built.IsErasedAt(Line, FVector2f(80.f, 10.f)));

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersPartialTest, "VirtualProduction.Doodle.Erasers.Partial", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersPartialTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;
	const FGuid Line = Private::AddFreeLine(Scene, FVector2f(0.f, 10.f), FVector2f(200.f, 10.f), 10.f, 1);

	// Across the line, at half opacity with a hard edge
	const FEraserStyle HalfStyle{ .Size = 20.f, .Tip = { .Opacity = 0.5f } };
	Private::Erase(Scene, { FVector2f(50.f, 0.f), FVector2f(50.f, 20.f) }, HalfStyle, { Line });

	Private::FBuiltScene Built;
	Built.Build(Scene);

	constexpr float Tolerance = 0.01f;
	bool bResult = TestEqual(TEXT("A stroke at half opacity leaves half of the line"), Built.GetVisibilityAt(Line, FVector2f(50.f, 10.f)), 0.5f, Tolerance);
	bResult &= TestEqual(TEXT("Away from the stroke the line is whole"), Built.GetVisibilityAt(Line, FVector2f(100.f, 10.f)), 1.f, Tolerance);
	bResult &= TestFalse(TEXT("A partly erased spot isn't fully erased"), Built.IsErasedAt(Line, FVector2f(50.f, 10.f)));
	bResult &= TestTrue(TEXT("A partly erased spot can still be selected"), Built.GetPrimitivesAt(FVector2f(50.f, 10.f)).Contains(Line));

	// Along the line, over the first stroke
	Private::Erase(Scene, { FVector2f(40.f, 10.f), FVector2f(60.f, 10.f) }, HalfStyle, { Line });

	// Goes back over itself
	Private::Erase(Scene, { FVector2f(150.f, 10.f), FVector2f(180.f, 10.f), FVector2f(155.f, 10.f) }, HalfStyle, { Line });
	Built.BuildErase(Scene);

	bResult &= TestEqual(TEXT("Two strokes over one spot leave a quarter"), Built.GetVisibilityAt(Line, FVector2f(50.f, 10.f)), 0.25f, Tolerance);
	bResult &= TestEqual(TEXT("Where only the second stroke is, half is left"), Built.GetVisibilityAt(Line, FVector2f(65.f, 10.f)), 0.5f, Tolerance);
	bResult &= TestEqual(TEXT("A stroke that goes back over itself doesn't erase more"), Built.GetVisibilityAt(Line, FVector2f(165.f, 10.f)), 0.5f, Tolerance);

	// One drag that crosses the line twice gives it two runs
	const FErasePath CrossingPath
		{
			.Points = { FVector2f(90.f, 0.f), FVector2f(90.f, 20.f), FVector2f(85.f, 20.f), FVector2f(95.f, 0.f) },
			.Runs =
				{
					FEraseRun{ .PrimitiveId = Line, .FirstPoint = 0, .PointCount = 2 },
					FEraseRun{ .PrimitiveId = Line, .FirstPoint = 2, .PointCount = 2 },
				},
		};
	ErasePrimitives(Scene, FGuid::NewGuid(), CrossingPath, HalfStyle);
	Built.BuildErase(Scene);

	bResult &= TestEqual(TEXT("Where two runs of one drag overlap, they erase as one stroke"), Built.GetVisibilityAt(Line, FVector2f(90.f, 10.f)), 0.5f, Tolerance);

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersSoftTest, "VirtualProduction.Doodle.Erasers.Soft", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersSoftTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;
	const FGuid Line = Private::AddFreeLine(Scene, FVector2f(0.f, 50.f), FVector2f(300.f, 50.f), 60.f, 1);

	// A dot of radius 10 that erases fully out to half its radius, then fades out to its edge
	Private::Erase(Scene, { FVector2f(50.f, 50.f) }, FEraserStyle{ .Size = 20.f, .Tip = { .Hardness = 0.5f } }, { Line });

	// A dot that fades out from its middle
	Private::Erase(Scene, { FVector2f(150.f, 50.f) }, FEraserStyle{ .Size = 20.f, .Tip = { .Hardness = 0.f } }, { Line });

	// A thin hard dot, away from the soft strokes
	Private::Erase(Scene, { FVector2f(290.f, 50.f) }, 2.f, { Line });

	Private::FBuiltScene Built;
	Built.Build(Scene);

	constexpr float Tolerance = 0.02f;
	bool bResult = TestTrue(TEXT("The full-opacity middle is fully erased"), Built.IsErasedAt(Line, FVector2f(50.f, 50.f)));
	bResult &= TestFalse(TEXT("The full-opacity middle can't be selected"), Built.GetPrimitivesAt(FVector2f(50.f, 50.f)).Contains(Line));
	bResult &= TestEqual(TEXT("Halfway through the fade, half of the line is left"), Built.GetVisibilityAt(Line, FVector2f(57.5f, 50.f)), 0.5f, Tolerance);
	bResult &= TestTrue(TEXT("Where it fades, the line can still be selected"), Built.GetPrimitivesAt(FVector2f(57.5f, 50.f)).Contains(Line));
	bResult &= TestEqual(TEXT("Past the edge the line is whole"), Built.GetVisibilityAt(Line, FVector2f(61.f, 50.f)), 1.f, Tolerance);

	// With no hardness, it erases fully only exactly on its path
	bResult &= TestFalse(TEXT("Without a full-opacity middle, nothing next to the path is fully erased"), Built.IsErasedAt(Line, FVector2f(151.f, 50.f)));
	bResult &= TestEqual(TEXT("It fades out from its middle"), Built.GetVisibilityAt(Line, FVector2f(155.f, 50.f)), 0.5f, Tolerance);

	Private::Erase(Scene, { FVector2f(230.f, 0.f), FVector2f(230.f, 100.f) }, FEraserStyle{ .Size = 100.f, .Tip = { .Opacity = 0.5f, .Hardness = 0.5f } }, { Line });
	Built.BuildErase(Scene);

	// Its radius is 50 and its hardness 0.5, so it fades from 25 to 50 away from its path. At 37.5 away, it hides a quarter of the line.
	bResult &= TestEqual(TEXT("Halfway through a wide soft stroke's fade, three quarters of the line are left"), Built.GetVisibilityAt(Line, FVector2f(267.5f, 50.f)), 0.75f, Tolerance);

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersAreaDataTest, "VirtualProduction.Doodle.Erasers.AreaData", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersAreaDataTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;
	const FGuid LineA = Private::AddFreeLine(Scene, FVector2f(0.f, 10.f), FVector2f(100.f, 10.f), 10.f, 1);
	const FGuid LineB = Private::AddFreeLine(Scene, FVector2f(0.f, 50.f), FVector2f(100.f, 50.f), 10.f, 2);
	Scene.MarkDirty();

	const FVector2f BoxMin(40.f, 0.f);
	const FVector2f BoxMax(60.f, 60.f);
	const FDoodleScene Rectangle = Private::MakeRectangle(BoxMin, BoxMax);

	bool bResult = true;
	bResult &= TestFalse(TEXT("A scene without shapes erases nothing"), Private::EraseArea(Scene, FDoodleScene(), 1.f, { LineA }));
	bResult &= TestFalse(TEXT("A lasso of one point erases nothing"), Private::EraseArea(Scene, Private::MakeLasso({ BoxMin }), 1.f, { LineA }));
	bResult &= TestFalse(TEXT("A rectangle without height erases nothing"), Private::EraseArea(Scene, Private::MakeRectangle(BoxMin, FVector2f(BoxMax.X, BoxMin.Y)), 1.f, { LineA }));
	bResult &= TestFalse(TEXT("A line with no length erases nothing"), Private::EraseArea(Scene, Private::MakeLine(BoxMin, BoxMin), 1.f, { LineA }));
	bResult &= TestFalse(TEXT("A triangle with no area erases nothing"), Private::EraseArea(Scene, Private::MakeTriangle(BoxMin, BoxMin, BoxMin), 1.f, { LineA }));
	bResult &= TestFalse(TEXT("An area with no opacity changes nothing"), Private::EraseArea(Scene, Rectangle, 0.f, { LineA }));
	bResult &= TestFalse(TEXT("Erasing primitives the scene doesn't have changes nothing"), Private::EraseArea(Scene, Rectangle, 1.f, { FGuid::NewGuid() }));
	bResult &= TestEqual(TEXT("Erasing nothing adds no eraser"), Scene.Erasers.Num(), 0);

	const FGuid EraseChangeId = Scene.GetEraseChangeId();
	bResult &= TestTrue(TEXT("Erasing a rectangle from both lines changes the scene"), Private::EraseArea(Scene, Rectangle, 0.5f, { LineA, LineB }));
	bResult &= TestTrue(TEXT("Erasing changes the erase change id"), Scene.GetEraseChangeId() != EraseChangeId);
	const FDoodleRectangleErasers& Rectangles = Scene.Erasers.Rectangles;
	if (!TestEqual(TEXT("A rectangle over two lines gives one rectangle eraser"), Rectangles.Num(), 1)
		|| !TestEqual(TEXT("The rectangle eraser is placed on each line"), Rectangles.GetPlacements().Num(), 2))
	{
		return false;
	}

	bResult &= TestTrue(TEXT("Both placements use the rectangle eraser"), Rectangles.GetPlacements().GetEraserIndices()[0] == 0 && Rectangles.GetPlacements().GetEraserIndices()[1] == 0);
	bResult &= TestTrue(TEXT("The eraser keeps the rectangle"), Rectangles.GetPoints()[0] == BoxMin && Rectangles.GetSizes()[0] == BoxMax - BoxMin);
	bResult &= TestEqual(TEXT("The eraser keeps the opacity"), Rectangles.GetStyle(0).Tip.Opacity, 0.5f);

	const FEraserStyle SoftStyle{ .Size = 10.f, .Tip = { .Opacity = 0.75f, .Hardness = 0.25f } };
	Private::EraseArea(Scene, Private::MakeEllipse(BoxMin, BoxMax), SoftStyle, { LineA });
	if (!TestEqual(TEXT("An ellipse gives an ellipse eraser"), Scene.Erasers.Ellipses.Num(), 1))
	{
		return false;
	}

	bResult &= TestEqual(TEXT("An area eraser keeps the eraser's size"), Scene.Erasers.Ellipses.GetStyle(0).Size, SoftStyle.Size);
	bResult &= TestEqual(TEXT("An area eraser keeps the eraser's hardness"), Scene.Erasers.Ellipses.GetStyle(0).Tip.Hardness, SoftStyle.Tip.Hardness);

	Private::Erase(Scene, { FVector2f(50.f, 0.f), FVector2f(50.f, 20.f) }, 10.f, { LineA });
	bResult &= TestEqual(TEXT("A path gives a path eraser"), Scene.Erasers.FreeLines.Num(), 1);

	Private::EraseArea(Scene, Private::MakeLine(FVector2f(45.f, 0.f), FVector2f(55.f, 20.f)), 1.f, { LineA });
	if (!TestEqual(TEXT("A straight line gives a line eraser"), Scene.Erasers.Lines.Num(), 1))
	{
		return false;
	}

	bResult &= TestTrue(TEXT("The line eraser keeps the line's ends"), Scene.Erasers.Lines.GetPoints(0)[0] == FVector2f(45.f, 0.f) && Scene.Erasers.Lines.GetPoints(0)[1] == FVector2f(55.f, 20.f));

	RemovePrimitives(Scene, { LineB });
	bResult &= TestEqual(TEXT("Removing a line keeps the erasers placed on the other line"), Scene.Erasers.Num(), 4);
	if (!TestEqual(TEXT("One rectangle placement is left"), Rectangles.GetPlacements().Num(), 1))
	{
		return false;
	}

	bResult &= TestTrue(TEXT("The rectangle placement left erases the other line"), Rectangles.GetPlacements().GetPrimitiveIds()[0] == LineA);
	bResult &= TestEqual(TEXT("The rectangle eraser keeps its style"), Rectangles.GetStyle(0).Tip.Opacity, 0.5f);

	RemovePrimitives(Scene, { LineA });
	bResult &= TestEqual(TEXT("Removing the last line removes every eraser"), Scene.Erasers.Num(), 0);

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersAreaRemovedTest, "VirtualProduction.Doodle.Erasers.AreaRemoved", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersAreaRemovedTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;
	const FGuid LineA = Private::AddFreeLine(Scene, FVector2f(0.f, 10.f), FVector2f(100.f, 10.f), 10.f, 1);
	const FGuid LineB = Private::AddFreeLine(Scene, FVector2f(0.f, 50.f), FVector2f(100.f, 50.f), 10.f, 2);

	// The first shapes are placed only on the first line. The later shapes are placed on both lines.
	const FDoodleScene LaterShapes = Private::MakeShapes(FVector2f(50.f, 0.f), FVector2f(90.f, 60.f));
	Private::EraseArea(Scene, Private::MakeShapes(FVector2f(10.f, 0.f), FVector2f(30.f, 20.f)), 0.5f, { LineA });
	Private::EraseArea(Scene, LaterShapes, 0.5f, { LineA, LineB });

	RemovePrimitives(Scene, { LineA });
	bool bResult = TestEqual(TEXT("Removing a line removes the shape erasers placed only on it"), Scene.Erasers.Num(), 5);

	// This scene has the same second line, and only the later shapes erase it
	FDoodleScene LaterScene;
	const FGuid LaterLine = Private::AddFreeLine(LaterScene, FVector2f(0.f, 50.f), FVector2f(100.f, 50.f), 10.f, 2);
	Private::EraseArea(LaterScene, LaterShapes, 0.5f, { LaterLine });

	Private::FBuiltScene Built;
	Built.Build(Scene);
	Private::FBuiltScene LaterBuilt;
	LaterBuilt.Build(LaterScene);
	bResult &= TestTrue(TEXT("The shape erasers left erase the second line as the later shapes alone do"), Private::ErasesSameParts(Built, LaterBuilt, 0));

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersAppendTest, "VirtualProduction.Doodle.Erasers.Append", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersAppendTest::RunTest(const FString& InParameters)
{
	// Adds a line at the given height, and erases it with a path and with every shape
	auto AddErasedLine = [](FDoodleScene& InOutScene, float InY, uint32 InDrawOrder)
		{
			const FGuid Line = Private::AddFreeLine(InOutScene, FVector2f(0.f, InY), FVector2f(100.f, InY), 40.f, InDrawOrder);
			Private::Erase(InOutScene, { FVector2f(10.f, InY - 20.f), FVector2f(10.f, InY + 20.f) }, FEraserStyle{ .Size = 10.f, .Tip = { .Opacity = 0.5f } }, { Line });
			Private::EraseArea(InOutScene, Private::MakeShapes(FVector2f(20.f, InY - 15.f), FVector2f(80.f, InY + 15.f)), 0.5f, { Line });
		};

	FDoodleScene Scene;
	AddErasedLine(Scene, 20.f, 1);
	FDoodleScene OtherScene;
	AddErasedLine(OtherScene, 80.f, 2);
	AppendPrimitives(Scene, MoveTemp(OtherScene));

	// This scene gets the same lines and erasers without appending
	FDoodleScene SameScene;
	AddErasedLine(SameScene, 20.f, 1);
	AddErasedLine(SameScene, 80.f, 2);

	Private::FBuiltScene Built;
	Built.Build(Scene);
	Private::FBuiltScene SameBuilt;
	SameBuilt.Build(SameScene);

	bool bResult = TestTrue(TEXT("Appending a scene keeps the erasers of the line already there"), Private::ErasesSameParts(Built, SameBuilt, 0));
	bResult &= TestTrue(TEXT("Appending a scene keeps its erasers on its line"), Private::ErasesSameParts(Built, SameBuilt, 1));

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersAreaTest, "VirtualProduction.Doodle.Erasers.Area", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersAreaTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;

	// This line is wide enough to cover every shape that erases it
	const FGuid Line = Private::AddFreeLine(Scene, FVector2f(0.f, 100.f), FVector2f(400.f, 100.f), 200.f, 1);

	// A rectangle covers this line all over
	const FGuid CoveredLine = Private::AddFreeLine(Scene, FVector2f(0.f, 300.f), FVector2f(100.f, 300.f), 10.f, 2);

	Private::EraseArea(Scene, Private::MakeRectangle(FVector2f(100.f, 50.f), FVector2f(200.f, 150.f)), 1.f, { Line });
	Private::EraseArea(Scene, Private::MakeEllipse(FVector2f(260.f, 70.f), FVector2f(340.f, 130.f)), 1.f, { Line });
	Private::EraseArea(Scene, Private::MakeTriangle(FVector2f(30.f, 180.f), FVector2f(90.f, 180.f), FVector2f(60.f, 130.f)), 1.f, { Line });
	Private::EraseArea(Scene, Private::MakeLasso(Private::MakeDoubleLoop(FVector2f(420.f, 100.f), 40.f, 30.f)), 1.f, { Line });
	Private::EraseArea(Scene, Private::MakeRectangle(FVector2f(-50.f, 250.f), FVector2f(150.f, 350.f)), 1.f, { CoveredLine });

	// The eraser's size is 2, so the straight line erases 1 unit around it
	Private::EraseArea(Scene, Private::MakeLine(FVector2f(150.f, 20.f), FVector2f(250.f, 20.f)), 1.f, { Line });

	// A lasso along a straight line simplifies to two points, and its brush still erases along it
	Private::EraseArea(Scene, Private::MakeLasso({ FVector2f(150.f, 185.f), FVector2f(200.f, 185.f), FVector2f(250.f, 185.f) }), 1.f, { Line });

	Private::FBuiltScene Built;
	Built.Build(Scene);

	bool bResult = true;
	bResult &= TestTrue(TEXT("The line is erased along a straight lasso"), Built.IsErasedAt(Line, FVector2f(200.f, 185.f)));
	bResult &= TestFalse(TEXT("The line isn't erased beside a straight lasso"), Built.IsErasedAt(Line, FVector2f(200.f, 187.f)));

	bResult &= TestTrue(TEXT("The line is erased along the straight line"), Built.IsErasedAt(Line, FVector2f(200.f, 20.f)));
	bResult &= TestTrue(TEXT("The line is erased at the straight line's round end"), Built.IsErasedAt(Line, FVector2f(250.5f, 20.f)));
	bResult &= TestFalse(TEXT("The line isn't erased past the straight line's end"), Built.IsErasedAt(Line, FVector2f(252.f, 20.f)));
	bResult &= TestFalse(TEXT("The line isn't erased beside the straight line"), Built.IsErasedAt(Line, FVector2f(200.f, 22.f)));

	bResult &= TestTrue(TEXT("The line is erased inside the rectangle"), Built.IsErasedAt(Line, FVector2f(150.f, 100.f)));
	bResult &= TestTrue(TEXT("The line is erased just inside the rectangle's edge"), Built.IsErasedAt(Line, FVector2f(100.5f, 100.f)));
	bResult &= TestFalse(TEXT("The line isn't erased just outside the rectangle's edge"), Built.IsErasedAt(Line, FVector2f(99.5f, 100.f)));
	bResult &= TestFalse(TEXT("The line isn't erased between the shapes"), Built.IsErasedAt(Line, FVector2f(230.f, 100.f)));

	bResult &= TestTrue(TEXT("The line is erased in the middle of the ellipse"), Built.IsErasedAt(Line, FVector2f(300.f, 100.f)));
	bResult &= TestTrue(TEXT("The line is erased just inside the ellipse's edge"), Built.IsErasedAt(Line, FVector2f(338.f, 100.f)));
	bResult &= TestFalse(TEXT("The line isn't erased in the corner of the ellipse's box"), Built.IsErasedAt(Line, FVector2f(338.f, 72.f)));

	bResult &= TestTrue(TEXT("The line is erased inside the triangle"), Built.IsErasedAt(Line, FVector2f(60.f, 165.f)));
	bResult &= TestFalse(TEXT("The line isn't erased beside the triangle's tip"), Built.IsErasedAt(Line, FVector2f(40.f, 140.f)));

	bResult &= TestTrue(TEXT("The line is erased where a lasso goes around twice"), Built.IsErasedAt(Line, FVector2f(420.f, 100.f)));
	bResult &= TestTrue(TEXT("The line is erased where the lasso goes around once"), Built.IsErasedAt(Line, FVector2f(455.f, 100.f)));
	bResult &= TestFalse(TEXT("The line isn't erased outside the lasso"), Built.IsErasedAt(Line, FVector2f(470.f, 100.f)));

	const FGeometryPrimitiveErase* const Erase = Built.GeometryErase.Primitives[Built.IndexOf(Line)].Get();
	if (!TestNotNull(TEXT("The line has erase data"), Erase))
	{
		return false;
	}

	bResult &= TestFalse(TEXT("Hard shapes at full opacity erase the cells inside them, so no entry covers a cell"), Private::HasEntryOfKind(*Erase, FGeometryPrimitiveErase::CoverEntry));
	bResult &= TestTrue(TEXT("The rectangle lists its box in the cells along its edges"), Private::HasEntryOfKind(*Erase, FGeometryPrimitiveErase::BoxEntry));
	bResult &= TestTrue(TEXT("The middle of the rectangle is in an erased cell"), Erase->IsCellErased(Erase->GetCellIndex(FVector2f(150.f, 100.f))));
	bResult &= TestTrue(TEXT("A cell whose edge the rectangle's edge runs along is erased too"), Erase->IsCellErased(Erase->GetCellIndex(FVector2f(101.f, 100.f))));
	bResult &= TestFalse(TEXT("A cell the rectangle's edge crosses isn't erased"), Erase->IsCellErased(Erase->GetCellIndex(FVector2f(150.f, 51.f))));

	bResult &= TestFalse(TEXT("Clicking inside an area doesn't select the line"), Built.GetPrimitivesAt(FVector2f(150.f, 100.f)).Contains(Line));
	bResult &= TestTrue(TEXT("Clicking outside the areas selects the line"), Built.GetPrimitivesAt(FVector2f(230.f, 100.f)).Contains(Line));
	bResult &= TestFalse(TEXT("A box around a line covered by an area doesn't select it"), Built.GetPrimitivesIn(FBox2f(FVector2f(-50.f, 250.f), FVector2f(150.f, 350.f))).Contains(CoveredLine));

	// The erase data is in the line's own space, so the areas move with the line
	const FVector2f Offset(0.f, 1000.f);
	OffsetPrimitives(Scene, FScenePrimitiveIndices::Find(Scene, { Line }), Offset);
	Built.Build(Scene);
	bResult &= TestTrue(TEXT("The moved line is still erased inside the rectangle"), Built.IsErasedAt(Line, FVector2f(150.f, 100.f)));

	Private::EraseArea(Scene, Private::MakeRectangle(FVector2f(220.f, 1090.f), FVector2f(240.f, 1110.f)), 1.f, { Line });
	Built.Build(Scene);
	bResult &= TestTrue(TEXT("Erasing the moved line erases where it is now"), Built.IsErasedAt(Line, FVector2f(230.f, 100.f)));

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersAreaMovedTest, "VirtualProduction.Doodle.Erasers.AreaMoved", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersAreaMovedTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;
	const FGuid Line = Private::AddFreeLine(Scene, FVector2f(0.f, 100.f), FVector2f(400.f, 100.f), 200.f, 1);

	// The line moves before it is erased, so each placement keeps the line's offset
	const FVector2f Offset(0.f, 1000.f);
	OffsetPrimitives(Scene, FScenePrimitiveIndices::Find(Scene, { Line }), Offset);

	Private::EraseArea(Scene, Private::MakeLine(FVector2f(20.f, 20.f) + Offset, FVector2f(80.f, 20.f) + Offset), 1.f, { Line });
	Private::EraseArea(Scene, Private::MakeLasso(Private::MakeDoubleLoop(FVector2f(150.f, 100.f) + Offset, 40.f, 30.f)), 1.f, { Line });
	Private::EraseArea(Scene, Private::MakeEllipse(FVector2f(220.f, 70.f) + Offset, FVector2f(280.f, 130.f) + Offset), 1.f, { Line });
	Private::EraseArea(Scene, Private::MakeTriangle(FVector2f(310.f, 130.f) + Offset, FVector2f(390.f, 130.f) + Offset, FVector2f(350.f, 70.f) + Offset), 1.f, { Line });

	Private::FBuiltScene Built;
	Built.Build(Scene);

	// The line's erase data is in its own space, without the offset
	bool bResult = TestTrue(TEXT("A line eraser erases the moved line where it is now"), Built.IsErasedAt(Line, FVector2f(50.f, 20.f)));
	bResult &= TestTrue(TEXT("A lasso eraser erases the moved line where it is now"), Built.IsErasedAt(Line, FVector2f(150.f, 100.f)));
	bResult &= TestTrue(TEXT("An ellipse eraser erases the moved line where it is now"), Built.IsErasedAt(Line, FVector2f(250.f, 100.f)));
	bResult &= TestTrue(TEXT("A triangle eraser erases the moved line where it is now"), Built.IsErasedAt(Line, FVector2f(350.f, 115.f)));

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersAreaPartialTest, "VirtualProduction.Doodle.Erasers.AreaPartial", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersAreaPartialTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;
	const FGuid Line = Private::AddFreeLine(Scene, FVector2f(0.f, 100.f), FVector2f(400.f, 100.f), 200.f, 1);

	Private::EraseArea(Scene, Private::MakeRectangle(FVector2f(100.f, 50.f), FVector2f(200.f, 150.f)), 0.5f, { Line });

	Private::FBuiltScene Built;
	Built.Build(Scene);

	constexpr float Tolerance = 0.01f;
	bool bResult = TestEqual(TEXT("A rectangle at half opacity leaves half of the line inside it"), Built.GetVisibilityAt(Line, FVector2f(150.f, 100.f)), 0.5f, Tolerance);
	bResult &= TestEqual(TEXT("Just inside its edge, half is left too"), Built.GetVisibilityAt(Line, FVector2f(100.5f, 100.f)), 0.5f, Tolerance);
	bResult &= TestEqual(TEXT("Just outside its edge, the line is whole"), Built.GetVisibilityAt(Line, FVector2f(99.5f, 100.f)), 1.f, Tolerance);
	bResult &= TestFalse(TEXT("A partly erased area isn't fully erased"), Built.IsErasedAt(Line, FVector2f(150.f, 100.f)));
	bResult &= TestTrue(TEXT("A partly erased area can still be selected"), Built.GetPrimitivesAt(FVector2f(150.f, 100.f)).Contains(Line));

	const FGeometryPrimitiveErase* const Erase = Built.GeometryErase.Primitives[Built.IndexOf(Line)].Get();
	if (!TestNotNull(TEXT("The line has erase data"), Erase))
	{
		return false;
	}

	const TConstArrayView<int32> MiddleEntries = Erase->GetCellEntries(Erase->GetCellIndex(FVector2f(150.f, 100.f)));
	bResult &= TestTrue(TEXT("A cell inside the area lists one entry that covers it"), MiddleEntries.Num() == 1 && FGeometryPrimitiveErase::GetEntryKind(MiddleEntries[0]) == FGeometryPrimitiveErase::CoverEntry);

	// This rectangle covers the right half of the first one
	Private::EraseArea(Scene, Private::MakeRectangle(FVector2f(150.f, 50.f), FVector2f(250.f, 150.f)), 0.5f, { Line });
	Built.BuildErase(Scene);

	bResult &= TestEqual(TEXT("Two areas over one spot leave a quarter"), Built.GetVisibilityAt(Line, FVector2f(175.f, 100.f)), 0.25f, Tolerance);
	bResult &= TestEqual(TEXT("Half of the line is left under only the first area"), Built.GetVisibilityAt(Line, FVector2f(125.f, 100.f)), 0.5f, Tolerance);
	bResult &= TestEqual(TEXT("Half of the line is left under only the second area"), Built.GetVisibilityAt(Line, FVector2f(225.f, 100.f)), 0.5f, Tolerance);

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersAreaSoftTest, "VirtualProduction.Doodle.Erasers.AreaSoft", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersAreaSoftTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;
	const FGuid Line = Private::AddFreeLine(Scene, FVector2f(0.f, 100.f), FVector2f(400.f, 100.f), 200.f, 1);

	// The eraser's radius is 10 and its hardness 0.5, so the area fades in over the first 5 units inside its outline
	const FEraserStyle SoftStyle{ .Size = 20.f, .Tip = { .Hardness = 0.5f } };
	Private::EraseArea(Scene, Private::MakeRectangle(FVector2f(100.f, 50.f), FVector2f(200.f, 150.f)), SoftStyle, { Line });

	const FEraserStyle PartialStyle{ .Size = 20.f, .Tip = { .Opacity = 0.5f, .Hardness = 0.5f } };
	Private::EraseArea(Scene, Private::MakeRectangle(FVector2f(260.f, 50.f), FVector2f(360.f, 150.f)), PartialStyle, { Line });

	Private::FBuiltScene Built;
	Built.Build(Scene);

	constexpr float Tolerance = 0.02f;
	bool bResult = TestTrue(TEXT("The line is erased inside the rectangle"), Built.IsErasedAt(Line, FVector2f(150.f, 100.f)));
	bResult &= TestTrue(TEXT("The line is erased fully past the fade"), Built.IsErasedAt(Line, FVector2f(106.f, 100.f)));
	bResult &= TestEqual(TEXT("Halfway through the fade, half of the line is left"), Built.GetVisibilityAt(Line, FVector2f(102.5f, 100.f)), 0.5f, Tolerance);
	bResult &= TestTrue(TEXT("The line can still be selected where it fades"), Built.GetPrimitivesAt(FVector2f(102.5f, 100.f)).Contains(Line));
	bResult &= TestEqual(TEXT("Just outside the rectangle, the line is whole"), Built.GetVisibilityAt(Line, FVector2f(99.f, 100.f)), 1.f, Tolerance);

	// The fade depends on the distance to the closest edge, so its corners are square like the rectangle's
	bResult &= TestEqual(TEXT("Halfway through the fade at a corner, half of the line is left"), Built.GetVisibilityAt(Line, FVector2f(102.5f, 52.5f)), 0.5f, Tolerance);
	bResult &= TestTrue(TEXT("The line is erased fully past the fade at a corner"), Built.IsErasedAt(Line, FVector2f(106.f, 56.f)));

	bResult &= TestEqual(TEXT("A rectangle at half opacity leaves half of the line inside it"), Built.GetVisibilityAt(Line, FVector2f(310.f, 100.f)), 0.5f, Tolerance);
	bResult &= TestEqual(TEXT("Halfway through its fade, three quarters are left"), Built.GetVisibilityAt(Line, FVector2f(262.5f, 100.f)), 0.75f, Tolerance);
	bResult &= TestEqual(TEXT("Just outside it, the line is whole"), Built.GetVisibilityAt(Line, FVector2f(259.f, 100.f)), 1.f, Tolerance);
	bResult &= TestFalse(TEXT("A rectangle at half opacity erases nothing fully"), Built.IsErasedAt(Line, FVector2f(310.f, 100.f)));

	const FGeometryPrimitiveErase* const Erase = Built.GeometryErase.Primitives[Built.IndexOf(Line)].Get();
	if (!TestNotNull(TEXT("The line has erase data"), Erase))
	{
		return false;
	}

	bResult &= TestTrue(TEXT("A soft rectangle lists its box"), Private::HasEntryOfKind(*Erase, FGeometryPrimitiveErase::BoxEntry));
	bResult &= TestTrue(TEXT("A cell past the fade is erased"), Erase->IsCellErased(Erase->GetCellIndex(FVector2f(150.f, 100.f))));
	bResult &= TestFalse(TEXT("A cell in the fade isn't erased"), Erase->IsCellErased(Erase->GetCellIndex(FVector2f(101.f, 100.f))));

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersSharedLassoTest, "VirtualProduction.Doodle.Erasers.SharedLasso", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersSharedLassoTest::RunTest(const FString& InParameters)
{
	// The second line is moved, so its placement has a different offset from the first line's placement
	const FVector2f Offset(30.f, -20.f);
	auto AddLines = [&Offset](FDoodleScene& InOutScene)
		{
			const FGuid LineA = Private::AddFreeLine(InOutScene, FVector2f(100.f, 100.f), FVector2f(300.f, 100.f), 60.f, 1);
			const FGuid LineB = Private::AddFreeLine(InOutScene, FVector2f(100.f, 100.f), FVector2f(300.f, 100.f), 60.f, 2);
			OffsetPrimitives(InOutScene, FScenePrimitiveIndices::Find(InOutScene, { LineB }), Offset);
			return TArray<FGuid>{ LineA, LineB };
		};

	// The lasso crosses itself, so its fill has extra points where its edges cross
	const FVector2f LassoPoints[] = { FVector2f(150.f, 60.f), FVector2f(200.f, 70.f), FVector2f(250.f, 140.f), FVector2f(250.f, 60.f), FVector2f(200.f, 130.f), FVector2f(150.f, 140.f) };
	const FEraserStyle Style{ .Size = 4.f, .Tip = { .Opacity = 0.5f, .Hardness = 0.5f } };

	FDoodleScene SharedScene;
	const TArray<FGuid> SharedLines = AddLines(SharedScene);
	Private::EraseArea(SharedScene, Private::MakeLasso(LassoPoints), Style, SharedLines);

	FDoodleScene SeparateScene;
	const TArray<FGuid> SeparateLines = AddLines(SeparateScene);
	for (const FGuid& Line : SeparateLines)
	{
		Private::EraseArea(SeparateScene, Private::MakeLasso(LassoPoints), Style, { Line });
	}

	Private::FBuiltScene Shared;
	Shared.Build(SharedScene);
	Private::FBuiltScene Separate;
	Separate.Build(SeparateScene);

	bool bResult = TestTrue(TEXT("One lasso over both lines is kept once"), SharedScene.Erasers.Lassos.Num() == 1 && SharedScene.Erasers.Lassos.GetPlacements().Num() == 2);

	// The samples cover the lines, which are 60 wide, in their own space
	for (int32 LineIndex = 0; LineIndex < SharedLines.Num(); ++LineIndex)
	{
		bool bErased = false;
		bool bSame = true;
		for (float Y = 70.5f; Y < 130.f; Y += 1.f)
		{
			for (float X = 70.5f; X < 330.f; X += 1.f)
			{
				const float SharedVisibility = Shared.GetVisibilityAt(SharedLines[LineIndex], FVector2f(X, Y));
				const float SeparateVisibility = Separate.GetVisibilityAt(SeparateLines[LineIndex], FVector2f(X, Y));
				bErased |= SharedVisibility < 1.f;
				bSame &= FMath::IsNearlyEqual(SharedVisibility, SeparateVisibility, 1e-4f);
			}
		}

		bResult &= TestTrue(FString::Printf(TEXT("Line %d is erased"), LineIndex), bErased);
		bResult &= TestTrue(FString::Printf(TEXT("One lasso over both lines erases line %d as a lasso of its own does"), LineIndex), bSame);
	}
	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersAreaCoverageTest, "VirtualProduction.Doodle.Erasers.AreaCoverage", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersAreaCoverageTest::RunTest(const FString& InParameters)
{
	constexpr float BrushSize = 12.f;
	const FIntPoint TargetSize(200, 200);
	const FBrushStyle BrushStyle{ .Size = BrushSize, .Color = FLinearColor::White };
	const FViewTransform IdentityTransform(FViewTransform::FDirectArguments
		{
			.ViewBox = { .Position = FVector2f::ZeroVector, .Size = FVector2f(1920.f, 1080.f) },
		});

	// The points are off the pixel grid, so that no edge runs through a pixel's center
	const FVector2f BoxMin(40.3f, 50.7f);
	const FVector2f BoxMax(150.1f, 140.4f);
	const TArray<FVector2f> TrianglePoints = { FVector2f(95.2f, 30.6f), FVector2f(30.4f, 170.3f), FVector2f(170.8f, 160.1f) };
	const TArray<FVector2f> LassoPoints =
		{
			FVector2f(40.3f, 60.2f), FVector2f(100.6f, 30.1f), FVector2f(165.2f, 70.9f), FVector2f(130.7f, 110.3f),
			FVector2f(170.4f, 165.8f), FVector2f(90.1f, 140.6f), FVector2f(35.8f, 170.2f), FVector2f(60.9f, 110.4f),
		};

	bool bResult = true;

	// Each shape is drawn filled over a line that covers the whole target, and an eraser with the same shape and size erases both.
	// The round brush of an ellipse, triangle or lasso eraser can reach less than a pixel past the drawn border, so it may erase a pixel next to a covered one.
	auto TestShape = [this, &bResult, &IdentityTransform, TargetSize, BrushSize](const TCHAR* InName, bool bInRoundBrush, TFunctionRef<FGuid(FDoodleScene&)> InAddShape)
		{
			FDoodleScene Scene;
			const FGuid Background = Private::AddFreeLine(Scene, FVector2f(-50.f, 100.f), FVector2f(250.f, 100.f), 400.f, 1);
			const FGuid Shape = InAddShape(Scene);

			TArray<FPrimitiveCoverage> Coverages;
			if (!TestTrue(FString::Printf(TEXT("The %s has a coverage"), InName), BuildPrimitiveCoverages(Coverages, Scene, TArray<FGuid>{ Shape })))
			{
				bResult = false;
				return;
			}

			TArray<bool> CoversInside;
			const TArray<FPixelMask> Masks = RasterizeCoverages(Coverages, IdentityTransform, TargetSize, CoversInside);

			FDoodleScene EraserShapes;
			InAddShape(EraserShapes);
			Private::EraseArea(Scene, EraserShapes, FEraserStyle{ .Size = BrushSize }, { Background, Shape });

			Private::FBuiltScene Built;
			Built.Build(Scene);

			auto IsNextToCovered = [&Masks](int32 InX, int32 InY)
				{
					for (int32 OffsetY = -1; OffsetY <= 1; ++OffsetY)
					{
						for (int32 OffsetX = -1; OffsetX <= 1; ++OffsetX)
						{
							if (Masks[0].IsCovered(FIntPoint(InX + OffsetX, InY + OffsetY)))
							{
								return true;
							}
						}
					}
					return false;
				};

			int32 ShownShapePixels = 0;
			int32 ShownCoveredPixels = 0;
			int32 ErasedUncoveredPixels = 0;
			for (int32 Y = 0; Y < TargetSize.Y; ++Y)
			{
				for (int32 X = 0; X < TargetSize.X; ++X)
				{
					const FVector2f PixelCenter(static_cast<float>(X) + 0.5f, static_cast<float>(Y) + 0.5f);
					const bool bCovered = Masks[0].IsCovered(FIntPoint(X, Y));
					const bool bBackgroundErased = Built.IsErasedAt(Background, PixelCenter);

					ShownShapePixels += bCovered && !Built.IsErasedAt(Shape, PixelCenter) ? 1 : 0;
					ShownCoveredPixels += bCovered && !bBackgroundErased ? 1 : 0;
					const bool bAllowedPastCoverage = bInRoundBrush && IsNextToCovered(X, Y);
					ErasedUncoveredPixels += !bCovered && bBackgroundErased && !bAllowedPastCoverage ? 1 : 0;
				}
			}

			bResult &= TestTrue(FString::Printf(TEXT("The drawn %s covers some pixels"), InName), Masks[0].GetCoveredCount() > 0);
			bResult &= TestEqual(FString::Printf(TEXT("The %s eraser erases all of the drawn %s"), InName, InName), ShownShapePixels, 0);
			bResult &= TestEqual(FString::Printf(TEXT("The %s eraser erases the line wherever the drawn %s covers it"), InName, InName), ShownCoveredPixels, 0);
			bResult &= TestEqual(FString::Printf(TEXT("The %s eraser erases nothing of the line that the drawn %s doesn't cover"), InName, InName), ErasedUncoveredPixels, 0);
		};

	TestShape(TEXT("ellipse"), /*bInRoundBrush*/true,
		[&BoxMin, &BoxMax, &BrushStyle](FDoodleScene& InOutScene)
		{
			const int32 Index = InOutScene.Ellipses.AddEllipse(
				{
					.Center = (BoxMin + BoxMax) * 0.5f,
					.Radius = (BoxMax - BoxMin) * 0.5f,
					.FillOpacity = 1.f,
					.BrushStyle = BrushStyle,
					.Desc = { .DrawOrder = 2 },
				});
			return InOutScene.Ellipses.GetPrimitiveIds()[Index];
		});

	TestShape(TEXT("rectangle"), /*bInRoundBrush*/false,
		[&BoxMin, &BoxMax, &BrushStyle](FDoodleScene& InOutScene)
		{
			const int32 Index = InOutScene.Rectangles.AddRectangle(
				{
					.Point = BoxMin,
					.Size = BoxMax - BoxMin,
					.FillOpacity = 1.f,
					.BrushStyle = BrushStyle,
					.Desc = { .DrawOrder = 2 },
				});
			return InOutScene.Rectangles.GetPrimitiveIds()[Index];
		});

	TestShape(TEXT("triangle"), /*bInRoundBrush*/true,
		[&TrianglePoints, &BrushStyle](FDoodleScene& InOutScene)
		{
			const int32 Index = InOutScene.Triangles.AddTriangle(
				{
					.Points = { TrianglePoints[0], TrianglePoints[1], TrianglePoints[2] },
					.FillOpacity = 1.f,
					.BrushStyle = BrushStyle,
					.Desc = { .DrawOrder = 2 },
				});
			return InOutScene.Triangles.GetPrimitiveIds()[Index];
		});

	TestShape(TEXT("lasso"), /*bInRoundBrush*/true,
		[&LassoPoints, &BrushStyle](FDoodleScene& InOutScene)
		{
			const int32 Index = InOutScene.Lassos.AddLasso(
				{
					.Stroke = { .Points = LassoPoints },
					.FillOpacity = 1.f,
					.BrushStyle = BrushStyle,
					.Desc = { .DrawOrder = 2 },
				});
			return InOutScene.Lassos.GetPrimitiveIds()[Index];
		});

	return bResult;
}

} // Tests
} // UE::Doodle

#endif // WITH_DEV_AUTOMATION_TESTS
