// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/AllOf.h"
#include "Algo/Count.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "DoodleScene.h"
#include "DoodleSceneFunctions.h"
#include "Geometry/DoodleGeo.h"
#include "Geometry/DoodleGeoScene.h"
#include "Math/Box2D.h"
#include "Math/Color.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Primitives/DoodleEraser.h"
#include "Primitives/DoodleFreeLine.h"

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

/** Erases the area along the given points from each of the given primitives, with an eraser of its own */
bool Erase(FDoodleScene& InOutScene, TConstArrayView<FVector2f> InPoints, float InSize, const TArray<FGuid>& InPrimitiveIds)
{
	TArray<FErasePath> Paths;
	for (const FGuid& PrimitiveId : InPrimitiveIds)
	{
		Paths.Add(FErasePath
			{
				.PrimitiveId = PrimitiveId,
				.Points = TArray<FVector2f>(InPoints),
			});
	}
	return ErasePrimitives(InOutScene, FGuid::NewGuid(), Paths, InSize);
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

	/** Whether the primitive with the given id is erased at the given point of its own space */
	bool IsErasedAt(const FGuid& InId, FVector2f InPoint) const
	{
		return IsErased(GeometryErase, IndexOf(InId), InPoint);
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

	/** Hash of the erasers the cached erase data of the primitive with the given id was built with */
	uint32 GetEraseHash(const FGuid& InId) const
	{
		return GeometryCache.Entries[IndexOf(InId)].EraseHash;
	}

	FGeometryPrimitives Primitives;
	FGeometryCache GeometryCache;
	FGeometryScene GeometryScene;
	FGeometrySceneErase GeometryErase;
	FGeometryScenePlacement Placement;
};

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
	bResult &= TestEqual(TEXT("One entry per erased path"), Scene.Erasers.Num(), 2);
	bResult &= TestTrue(TEXT("The second entry erases the second line"), Scene.Erasers.GetPrimitiveIds()[1] == LineB);
	bResult &= TestEqual(TEXT("A straight path keeps only its ends"), Scene.Erasers.GetPoints(1).Num(), 2);

	// A straight path along the second line whose width swells in the middle
	FErasePath SwellingPath{ .PrimitiveId = LineB };
	for (float X = 10.f; X <= 90.f; X += 10.f)
	{
		SwellingPath.Points.Add(FVector2f(X, 50.f));
		SwellingPath.Scales.Add(X == 50.f ? 1.5f : 1.f);
	}

	ErasePrimitives(Scene, FGuid::NewGuid(), MakeArrayView(&SwellingPath, 1), EraserSize);
	bResult &= TestTrue(TEXT("Simplifying keeps the point where only the width changes"), Scene.Erasers.GetStrokeScales(2).Contains(1.5f));

	RemovePrimitives(Scene, { LineA });
	bResult &= TestEqual(TEXT("Removing a line removes its entries"), Scene.Erasers.Num(), 2);
	bResult &= TestTrue(TEXT("The entries left erase the second line"), Algo::AllOf(Scene.Erasers.GetPrimitiveIds(),
		[LineB](const FGuid& InId)
		{
			return InId == LineB;
		}));
	bResult &= TestEqual(TEXT("The entries left keep their paths"), Scene.Erasers.GetPoints(0).Num(), 2);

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
			.PrimitiveId = Line,
			.Points = { FVector2f(20.f, 10.f), FVector2f(80.f, 10.f) },
			.Scales = { 0.2f, 1.5f },
		};
	ErasePrimitives(Scene, FGuid::NewGuid(), MakeArrayView(&TaperedPath, 1), 10.f);

	Private::FBuiltScene Built;
	Built.Build(Scene);

	bool bResult = true;
	bResult &= TestTrue(TEXT("Erased under the path"), Built.IsErasedAt(Line, FVector2f(50.f, 10.f)));
	bResult &= TestFalse(TEXT("Not erased before the start of the path"), Built.IsErasedAt(Line, FVector2f(15.f, 10.f)));
	bResult &= TestFalse(TEXT("Not erased past the end of the path"), Built.IsErasedAt(Line, FVector2f(90.f, 10.f)));
	bResult &= TestFalse(TEXT("A light press erases a thin area"), Built.IsErasedAt(Line, FVector2f(20.f, 13.f)));
	bResult &= TestTrue(TEXT("A full press erases a wide area"), Built.IsErasedAt(Line, FVector2f(80.f, 13.f)));

	// The erase data is in the line's own space, so moving the line keeps it
	const uint32 EraseHash = Built.GetEraseHash(Line);

	const FVector2f Offset(0.f, 100.f);
	OffsetPrimitives(Scene, { Line }, Offset);
	Built.Build(Scene);

	bResult &= TestEqual(TEXT("Moving the line keeps its erase hash"), Built.GetEraseHash(Line), EraseHash);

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
	OffsetPrimitives(Scene, { Line }, Offset);
	Built.Build(Scene);

	bResult &= TestFalse(TEXT("Clicking the moved hole doesn't select the line"), Built.GetPrimitivesAt(FVector2f(200.f, 100.f) + Offset).Contains(Line));
	bResult &= TestTrue(TEXT("Clicking where the hole was does"), Built.GetPrimitivesAt(FVector2f(200.f, 100.f)).Contains(Line));

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersTilesTest, "VirtualProduction.Doodle.Erasers.Tiles", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersTilesTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;

	// A line wide enough for its erase field to have several rows of tiles
	const FGuid Line = Private::AddFreeLine(Scene, FVector2f(0.f, 50.f), FVector2f(100.f, 50.f), 100.f, 1);

	// One straight segment across the whole line, so that its box covers every tile
	Private::Erase(Scene, { FVector2f(-100.f, -100.f), FVector2f(300.f, 300.f) }, 10.f, { Line });

	Private::FBuiltScene Built;
	Built.Build(Scene);

	bool bResult = true;

	const FGeometryEraseField& Field = Built.GeometryErase.PrimitiveFields[Built.IndexOf(Line)];
	bResult &= TestTrue(TEXT("The line's erase field has several rows of tiles"), Field.Height > 2);

	const int32 ReachedTileCount = Algo::CountIf(Built.GeometryErase.TileSlots, [](int32 InSlot) { return InSlot != FGeometryEraseField::ShownTile; });
	bResult &= TestTrue(TEXT("Only the tiles near the segment hold erase data"), ReachedTileCount < Field.Width * Field.Height);

	// Close to the edge of the erased area on both sides, across the borders of the tiles the segment crosses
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersFieldDataTest, "VirtualProduction.Doodle.Erasers.FieldData", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersFieldDataTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;
	const FGuid ErasedLine = Private::AddFreeLine(Scene, FVector2f(0.f, 10.f), FVector2f(100.f, 10.f), 10.f, 1);
	const FGuid MissedLine = Private::AddFreeLine(Scene, FVector2f(0.f, 50.f), FVector2f(100.f, 50.f), 10.f, 2);
	const FGuid TappedLine = Private::AddFreeLine(Scene, FVector2f(0.f, 90.f), FVector2f(100.f, 90.f), 10.f, 3);

	Private::Erase(Scene, { FVector2f(-20.f, 10.f), FVector2f(120.f, 10.f) }, 40.f, { ErasedLine });

	Private::FBuiltScene Built;
	Built.Build(Scene);

	// Just off the corner of the line's bounds. The disk's box overlaps the bounds, but the disk erases none of the line.
	const FBox2f MissedBounds = Built.GeometryScene.PrimitiveLocalBoundingBoxes[Built.IndexOf(MissedLine)];
	constexpr float EraserRadius = 10.f;
	Private::Erase(Scene, { MissedBounds.Min - FVector2f(EraserRadius * 1.2f * UE_HALF_SQRT_2) }, EraserRadius * 2.f, { MissedLine });
	Built.BuildErase(Scene);

	auto HasOnlyErasedTiles = [&Built]()
		{
			const TConstArrayView<int32> TileSlots = Built.GeometryErase.TileSlots;
			return !TileSlots.IsEmpty() && Algo::AllOf(TileSlots, [](int32 InSlot) { return InSlot == FGeometryEraseField::ErasedTile; });
		};

	bool bResult = true;
	bResult &= TestTrue(TEXT("A line erased all over has only fully erased tiles"), HasOnlyErasedTiles());
	bResult &= TestEqual(TEXT("Fully erased tiles keep no values"), Built.GeometryErase.TileValues.Num(), 0);
	bResult &= TestEqual(TEXT("A line that nothing erases has no erase field"), Built.GeometryErase.PrimitiveFields[Built.IndexOf(MissedLine)].Width, 0);

	// A sample on the edge of the line can land just past its bounds, for example through the rasterizer's snapping
	const FBox2f ErasedBounds = Built.GeometryScene.PrimitiveLocalBoundingBoxes[Built.IndexOf(ErasedLine)];
	bResult &= TestTrue(TEXT("Just past the corner of an erased line reads as erased"), Built.IsErasedAt(ErasedLine, ErasedBounds.Min - FVector2f(0.01f)));
	bResult &= TestTrue(TEXT("Just past the far corner too"), Built.IsErasedAt(ErasedLine, ErasedBounds.Max + FVector2f(0.01f)));

	// As wide as the first eraser, so it adds to the field built before
	Private::Erase(Scene, { FVector2f(-20.f, 12.f), FVector2f(120.f, 12.f) }, 40.f, { ErasedLine });
	Built.BuildErase(Scene);

	bResult &= TestTrue(TEXT("Erasing over the erased line keeps only fully erased tiles"), HasOnlyErasedTiles());
	bResult &= TestEqual(TEXT("Erasing over the erased line keeps no values"), Built.GeometryErase.TileValues.Num(), 0);

	// As thin as an eraser gets. The field's points are 0.5 apart here, so the tap is in the middle between 4 points, and its own radius reaches none of them.
	const FBox2f TappedBounds = Built.GeometryScene.PrimitiveLocalBoundingBoxes[Built.IndexOf(TappedLine)];
	const FVector2f TapPoint = TappedBounds.Min + FVector2f(50.25f, 5.25f);
	Private::Erase(Scene, { TapPoint }, 0.5f, { TappedLine });
	Built.BuildErase(Scene);

	bResult &= TestTrue(TEXT("The thinnest tap still erases"), Built.IsErasedAt(TappedLine, TapPoint));

	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleErasersAddedTest, "VirtualProduction.Doodle.Erasers.Added", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleErasersAddedTest::RunTest(const FString& InParameters)
{
	FDoodleScene Scene;

	// A line wide enough for its erase field to have several tiles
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
			bool bSame = Added.TileSlots == New.TileSlots
				&& Added.TileValues == New.TileValues
				&& Added.PrimitiveEraseStates == New.PrimitiveEraseStates
				&& Added.PrimitiveFields.Num() == New.PrimitiveFields.Num();

			for (int32 FieldIndex = 0; bSame && FieldIndex < Added.PrimitiveFields.Num(); ++FieldIndex)
			{
				const FGeometryEraseField& AddedField = Added.PrimitiveFields[FieldIndex];
				const FGeometryEraseField& NewField = New.PrimitiveFields[FieldIndex];
				bSame = AddedField.Origin == NewField.Origin
					&& AddedField.Spacing == NewField.Spacing
					&& AddedField.Width == NewField.Width
					&& AddedField.Height == NewField.Height;
			}
			return TestTrue(InWhat, bSame);
		};

	bool bResult = true;

	// Across the first eraser
	Private::Erase(Scene, { FVector2f(100.f, 20.f), FVector2f(100.f, 80.f) }, 10.f, { WideLine });
	Built.BuildErase(Scene);
	bResult &= MatchesNewBuild(TEXT("Adding an eraser gives the same field as building it from every eraser"));

	const FDoodleScene SceneBefore = Scene;

	// Thinner than the others, so that the field needs closer points
	Private::Erase(Scene, { FVector2f(200.f, 50.f), FVector2f(260.f, 50.f) }, 4.f, { WideLine });
	Built.BuildErase(Scene);
	bResult &= MatchesNewBuild(TEXT("Adding a thinner eraser gives the same field too"));

	Private::Erase(Scene, { FVector2f(50.f, 190.f), FVector2f(50.f, 210.f) }, 10.f, { OtherLine });
	Built.BuildErase(Scene);
	bResult &= MatchesNewBuild(TEXT("Erasing another line gives the same fields too"));
	bResult &= TestTrue(TEXT("The other line is erased under its eraser"), Built.IsErasedAt(OtherLine, FVector2f(50.f, 200.f)));

	// Removes the last two erasers
	Scene = SceneBefore;
	Built.BuildErase(Scene);
	bResult &= MatchesNewBuild(TEXT("Removing the last erasers gives the same fields too"));

	// Changing a line's geometry builds its cache entry anew, which has to get the erase data back
	Scene.FreeLines.SetPoints(Scene.FreeLines.GetPrimitiveIds().IndexOfByKey(WideLine), { FVector2f(0.f, 50.f), FVector2f(400.f, 50.f) });
	Scene.MarkDirty();
	Built.Build(Scene);
	bResult &= TestTrue(TEXT("A line whose geometry changed stays erased"), Built.IsErasedAt(WideLine, FVector2f(100.f, 50.f)));

	return bResult;
}

} // Tests
} // UE::Doodle

#endif // WITH_DEV_AUTOMATION_TESTS
