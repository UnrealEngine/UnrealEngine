// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/Array.h"
#include "Containers/BitArray.h"
#include "Math/Box.h"
#include "Math/RandomStream.h"
#include "Math/Sphere.h"
#include "Math/Vector.h"
#include "MeshPaintCullGrid.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MeshPaintingGpu::Tests
{
	/** Points spread over a box, each given to a random item, as a fragmented layout spreads the texels of a page. */
	struct FScatteredCullGridData
	{
		FScatteredCullGridData(const int32 InNumPositions, const int32 InNumItems, FBox3f const& InBounds, const int32 InSeed)
			: NumItems(InNumItems)
			, Bounds(InBounds)
		{
			FRandomStream Random(InSeed);
			const FVector3f Extent = InBounds.Max - InBounds.Min;
			for (int32 Index = 0; Index < InNumPositions; ++Index)
			{
				Positions.Add(InBounds.Min + FVector3f(Random.FRand(), Random.FRand(), Random.FRand()) * Extent);
				Items.Add(Random.RandRange(0, InNumItems - 1));
			}
		}

		FMeshPaintCullGrid Build() const
		{
			FMeshPaintCullGrid::FBuilder Builder(Bounds, NumItems, NumItems);
			for (int32 Index = 0; Index < Positions.Num(); ++Index)
			{
				Builder.AddItem(Items[Index], MakeArrayView(&Positions[Index], 1));
			}
			return Builder.Build();
		}

		/** The items with a point inside any of the spheres. */
		TBitArray<> ItemsInside(TConstArrayView<FSphere3f> InSpheres) const
		{
			TBitArray<> Inside(false, NumItems);
			for (int32 Index = 0; Index < Positions.Num(); ++Index)
			{
				for (FSphere3f const& Sphere : InSpheres)
				{
					if (FVector3f::DistSquared(Positions[Index], Sphere.Center) <= FMath::Square(Sphere.W))
					{
						Inside[Items[Index]] = true;
						break;
					}
				}
			}
			return Inside;
		}

		/** The items with a point within InDistance of the centre of any of the spheres. */
		TBitArray<> ItemsNear(TConstArrayView<FSphere3f> InSpheres, const float InDistance) const
		{
			TArray<FSphere3f> Grown;
			for (FSphere3f const& Sphere : InSpheres)
			{
				Grown.Emplace(Sphere.Center, InDistance);
			}
			return ItemsInside(Grown);
		}

		int32 NumItems = 0;
		FBox3f Bounds;
		TArray<FVector3f> Positions;
		TArray<int32> Items;
	};

	static TBitArray<> FindItemsInGrid(FMeshPaintCullGrid const& InGrid, TConstArrayView<FSphere3f> InSpheres)
	{
		TBitArray<> Found(false, InGrid.GetNumItems());
		InGrid.FindItems(InSpheres, Found);
		return Found;
	}

	/** How many set bits of InA are not set in InB. */
	static int32 CountBitsNotIn(TBitArray<> const& InA, TBitArray<> const& InB)
	{
		int32 NumMissing = 0;
		for (TConstSetBitIterator<> It(InA); It; ++It)
		{
			NumMissing += InB[It.GetIndex()] ? 0 : 1;
		}
		return NumMissing;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintCullGridNeverMissesTest, "Editor.MeshPainting.Gpu.CullGrid.NeverMisses", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintCullGridNeverMissesTest::RunTest(FString const& InParameters)
{
	using namespace UE::MeshPaintingGpu;
	const Tests::FScatteredCullGridData Data(4096, 256, FBox3f(FVector3f::ZeroVector, FVector3f(100.0f)), 1234);
	const FMeshPaintCullGrid Grid = Data.Build();

	// The reach of a query past its sphere: the diagonal of a padded cell.
	const float CellReach = (Grid.GetCellSize().X + 2.0f * Grid.GetCellPadding()) * UE_SQRT_3;

	FRandomStream Random(99);
	int32 NumInside = 0;
	int32 NumMissed = 0;
	int32 NumFar = 0;
	for (int32 Query = 0; Query < 200; ++Query)
	{
		const FSphere3f Sphere(FVector3f(Random.FRand(), Random.FRand(), Random.FRand()) * 100.0f, Random.FRandRange(0.5f, 30.0f));
		const TConstArrayView<FSphere3f> Spheres = MakeArrayView(&Sphere, 1);
		const TBitArray<> Found = Tests::FindItemsInGrid(Grid, Spheres);
		const TBitArray<> Inside = Data.ItemsInside(Spheres);
		NumInside += Inside.CountSetBits();
		NumMissed += Tests::CountBitsNotIn(Inside, Found);
		NumFar += Tests::CountBitsNotIn(Found, Data.ItemsNear(Spheres, Sphere.W + CellReach));
	}
	TestTrue(TEXT("The spheres hold points"), NumInside > 0);
	TestEqual(TEXT("Every item with a point inside a sphere is found"), NumMissed, 0);
	TestEqual(TEXT("Every found item has a point within a cell diagonal of the sphere"), NumFar, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintCullGridBatchTest, "Editor.MeshPainting.Gpu.CullGrid.Batch", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintCullGridBatchTest::RunTest(FString const& InParameters)
{
	using namespace UE::MeshPaintingGpu;
	const Tests::FScatteredCullGridData Data(4096, 256, FBox3f(FVector3f::ZeroVector, FVector3f(100.0f)), 1234);
	const FMeshPaintCullGrid Grid = Data.Build();

	// A stroke: spheres that follow each other, as the dabs of one batch do, and a stray one far from them.
	FRandomStream Random(7);
	int32 NumDifferent = 0;
	int32 NumFound = 0;
	for (int32 Query = 0; Query < 50; ++Query)
	{
		TArray<FSphere3f> Spheres;
		const FVector3f Start = FVector3f(Random.FRand(), Random.FRand(), Random.FRand()) * 100.0f;
		const FVector3f Step = FVector3f(Random.FRandRange(-1.0f, 1.0f), Random.FRandRange(-1.0f, 1.0f), Random.FRandRange(-1.0f, 1.0f));
		const float Radius = Random.FRandRange(1.0f, 12.0f);
		for (int32 Index = 0; Index < 64; ++Index)
		{
			Spheres.Emplace(Start + Step * (float)Index, Radius);
		}
		Spheres.Emplace(FVector3f(Random.FRand(), Random.FRand(), Random.FRand()) * 100.0f, Radius);

		const TBitArray<> Batch = Tests::FindItemsInGrid(Grid, Spheres);
		TBitArray<> OneByOne(false, Grid.GetNumItems());
		for (FSphere3f const& Sphere : Spheres)
		{
			Grid.FindItems(MakeArrayView(&Sphere, 1), OneByOne);
		}
		NumFound += Batch.CountSetBits();
		NumDifferent += (Batch == OneByOne) ? 0 : 1;
	}
	TestTrue(TEXT("The batches find items"), NumFound > 0);
	TestEqual(TEXT("A batch finds the items its spheres find one by one"), NumDifferent, 0);

	TBitArray<> Untouched(false, Grid.GetNumItems());
	Grid.FindItems(TConstArrayView<FSphere3f>(), Untouched);
	TestEqual(TEXT("An empty batch finds nothing"), Untouched.CountSetBits(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintCullGridOutsideAndHugeTest, "Editor.MeshPainting.Gpu.CullGrid.OutsideAndHuge", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintCullGridOutsideAndHugeTest::RunTest(FString const& InParameters)
{
	using namespace UE::MeshPaintingGpu;
	Tests::FScatteredCullGridData Data(2048, 128, FBox3f(FVector3f::ZeroVector, FVector3f(100.0f)), 5);
	// Half of the items have no point, as the pages of a texture no triangle covers.
	for (int32& Item : Data.Items)
	{
		Item &= ~1;
	}
	const FMeshPaintCullGrid Grid = Data.Build();

	const FSphere3f Outside(FVector3f(1050.0f, 50.0f, 50.0f), 5.0f);
	TestEqual(TEXT("A sphere outside the bounds finds nothing"), Tests::FindItemsInGrid(Grid, MakeArrayView(&Outside, 1)).CountSetBits(), 0);

	const FSphere3f Huge(FVector3f(50.0f), 1.0e6f);
	const TBitArray<> All = Tests::FindItemsInGrid(Grid, MakeArrayView(&Huge, 1));
	TestEqual(TEXT("A sphere around everything finds every item that has a point"), All.CountSetBits(), 64);
	int32 NumOdd = 0;
	for (TConstSetBitIterator<> It(All); It; ++It)
	{
		NumOdd += It.GetIndex() & 1;
	}
	TestEqual(TEXT("An item without a point is never found"), NumOdd, 0);

	const FSphere3f FarAway(FVector3f(1.0e30f), 1.0f);
	TestEqual(TEXT("A sphere very far away finds nothing"), Tests::FindItemsInGrid(Grid, MakeArrayView(&FarAway, 1)).CountSetBits(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintCullGridCellsTest, "Editor.MeshPainting.Gpu.CullGrid.Cells", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintCullGridCellsTest::RunTest(FString const& InParameters)
{
	using namespace UE::MeshPaintingGpu;

	// The cell count follows the reachable items, between the two limits.
	{
		const FBox3f Bounds(FVector3f::ZeroVector, FVector3f(100.0f, 50.0f, 10.0f));
		const FVector3f Position(1.0f, 1.0f, 1.0f);
		FMeshPaintCullGrid::FBuilder FewBuilder(Bounds, 4, 4);
		FewBuilder.AddItem(0, MakeArrayView(&Position, 1));
		const FMeshPaintCullGrid Few = FewBuilder.Build();
		TestEqual(TEXT("Few items still get the fewest cells along the longest axis"), Few.GetNumCells().X, FMeshPaintCullGrid::MinCellsAlongLongestAxis);
		TestEqual(TEXT("A shorter axis gets fewer cells"), Few.GetNumCells().Y, FMeshPaintCullGrid::MinCellsAlongLongestAxis / 2);

		FMeshPaintCullGrid::FBuilder ManyBuilder(Bounds, 1 << 20, 1 << 20);
		ManyBuilder.AddItem(0, MakeArrayView(&Position, 1));
		const FMeshPaintCullGrid Many = ManyBuilder.Build();
		TestEqual(TEXT("Many items get no more than the most cells along the longest axis"), Many.GetNumCells().X, FMeshPaintCullGrid::MaxCellsAlongLongestAxis);
		TestEqual(TEXT("Only the cells with a point are kept"), Many.GetNumNonEmptyCells(), 1);
	}

	// A flat mesh.
	{
		const FBox3f Bounds(FVector3f(0.0f, 0.0f, 5.0f), FVector3f(100.0f, 100.0f, 5.0f));
		FMeshPaintCullGrid::FBuilder Builder(Bounds, 4, 4);
		const FVector3f Positions[] = { FVector3f(10.0f, 10.0f, 5.0f), FVector3f(90.0f, 90.0f, 5.0f) };
		Builder.AddItem(1, MakeArrayView(&Positions[0], 1));
		Builder.AddItem(3, MakeArrayView(&Positions[1], 1));
		const FMeshPaintCullGrid Grid = Builder.Build();
		TestEqual(TEXT("A flat grid has one cell in Z"), Grid.GetNumCells().Z, 1);
		const FSphere3f Sphere(FVector3f(10.0f, 10.0f, 5.0f), 1.0f);
		const TBitArray<> Found = Tests::FindItemsInGrid(Grid, MakeArrayView(&Sphere, 1));
		TestTrue(TEXT("A flat grid finds the item under the sphere"), Found[1]);
		TestFalse(TEXT("A flat grid does not find the item at the other end"), Found[3]);
	}

	// A mesh that is one point.
	{
		const FVector3f Position(3.0f, 4.0f, 5.0f);
		FMeshPaintCullGrid::FBuilder Builder(FBox3f(Position, Position), 1, 1);
		Builder.AddItem(0, MakeArrayView(&Position, 1));
		const FMeshPaintCullGrid Grid = Builder.Build();
		TestTrue(TEXT("A point grid has one cell"), Grid.GetNumCells() == FIntVector(1, 1, 1));
		const FSphere3f Sphere(Position, 0.5f);
		TestTrue(TEXT("A point grid finds its item"), Tests::FindItemsInGrid(Grid, MakeArrayView(&Sphere, 1))[0]);
	}

	// An item listed many times in a cell is kept once.
	{
		const FBox3f Bounds(FVector3f::ZeroVector, FVector3f(100.0f));
		const FVector3f Single(10.0f, 10.0f, 10.0f);
		FMeshPaintCullGrid::FBuilder SingleBuilder(Bounds, 4, 4);
		SingleBuilder.AddItem(2, MakeArrayView(&Single, 1));
		const FMeshPaintCullGrid SingleGrid = SingleBuilder.Build();

		FMeshPaintCullGrid::FBuilder ManyBuilder(Bounds, 4, 4);
		for (int32 Index = 0; Index < 64; ++Index)
		{
			const FVector3f Position = Single + FVector3f(0.01f * (float)Index, 0.0f, 0.0f);
			ManyBuilder.AddItem(2, MakeArrayView(&Position, 1));
			// Another item in between, so the repeats are not next to each other.
			const FVector3f Other(90.0f, 90.0f, 90.0f);
			ManyBuilder.AddItem(3, MakeArrayView(&Other, 1));
		}
		const uint32 Cell = ManyBuilder.GetCell(Single);
		const uint32 Cells[] = { Cell, Cell, Cell };
		ManyBuilder.AddItemCells(2, Cells);
		const FMeshPaintCullGrid ManyGrid = ManyBuilder.Build();
		TestEqual(TEXT("Two items in two cells give two cells"), ManyGrid.GetNumNonEmptyCells(), 2);
		const FSphere3f Sphere(Single, 1.0f);
		const TBitArray<> Found = Tests::FindItemsInGrid(ManyGrid, MakeArrayView(&Sphere, 1));
		TestTrue(TEXT("The item listed many times is found"), Found[2]);
		TestFalse(TEXT("The item of the other cell is not"), Found[3]);
		TestTrue(TEXT("The single position grid is not empty"), SingleGrid.GetMemorySize() > 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintCullGridFarFromOriginTest, "Editor.MeshPainting.Gpu.CullGrid.FarFromOrigin", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintCullGridFarFromOriginTest::RunTest(FString const& InParameters)
{
	using namespace UE::MeshPaintingGpu;

	// A mesh whose local bounds are far from its local origin: the float step of the coordinates is larger than the padding
	// of a cell, so a query has to work relative to the bounds.
	const FVector3f Origin(1.0e6f, -2.0e6f, 5.0e5f);
	for (const float BoxSize : { 100.0f, 1.0f })
	{
		const Tests::FScatteredCullGridData Data(1024, 64, FBox3f(Origin, Origin + FVector3f(BoxSize)), 77);
		const FMeshPaintCullGrid Grid = Data.Build();
		FRandomStream Random(3);
		int32 NumMissed = 0;
		int32 NumInside = 0;
		for (int32 Query = 0; Query < 100; ++Query)
		{
			// On a point of the mesh, the corners of the bounds included, with a radius down to nothing.
			const FVector3f Centre = (Query < 8)
				? FVector3f((Query & 1) ? Data.Bounds.Max.X : Data.Bounds.Min.X, (Query & 2) ? Data.Bounds.Max.Y : Data.Bounds.Min.Y, (Query & 4) ? Data.Bounds.Max.Z : Data.Bounds.Min.Z)
				: Data.Positions[Random.RandRange(0, Data.Positions.Num() - 1)];
			const FSphere3f Sphere(Centre, Random.FRandRange(0.0f, 0.2f) * BoxSize);
			const TConstArrayView<FSphere3f> Spheres = MakeArrayView(&Sphere, 1);
			const TBitArray<> Inside = Data.ItemsInside(Spheres);
			NumInside += Inside.CountSetBits();
			NumMissed += Tests::CountBitsNotIn(Inside, Tests::FindItemsInGrid(Grid, Spheres));
		}
		TestTrue(FString::Printf(TEXT("Box of %.0f far from the origin: the spheres hold points"), BoxSize), NumInside > 0);
		TestEqual(FString::Printf(TEXT("Box of %.0f far from the origin: every item with a point inside a sphere is found"), BoxSize), NumMissed, 0);
	}

	// A mesh authored very small.
	{
		const float BoxSize = 1.0e-4f;
		const Tests::FScatteredCullGridData Data(1024, 64, FBox3f(FVector3f::ZeroVector, FVector3f(BoxSize)), 4321);
		const FMeshPaintCullGrid Grid = Data.Build();
		TestTrue(TEXT("A tiny bounds still gets its cells"), Grid.GetNumCells().GetMax() >= FMeshPaintCullGrid::MinCellsAlongLongestAxis);
		const FSphere3f Sphere(Data.Positions[0], BoxSize * 0.05f);
		const TConstArrayView<FSphere3f> Spheres = MakeArrayView(&Sphere, 1);
		const TBitArray<> Found = Tests::FindItemsInGrid(Grid, Spheres);
		TestEqual(TEXT("A tiny bounds: every item with a point inside the sphere is found"), Tests::CountBitsNotIn(Data.ItemsInside(Spheres), Found), 0);
		TestTrue(TEXT("A tiny bounds: a small sphere does not find every item"), Found.CountSetBits() < 64);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
