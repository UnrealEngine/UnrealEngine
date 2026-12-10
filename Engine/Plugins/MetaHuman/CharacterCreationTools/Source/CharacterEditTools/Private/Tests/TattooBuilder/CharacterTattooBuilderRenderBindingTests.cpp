// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Sort.h"
#include "HAL/PlatformTime.h"
#include "Math/Float16.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderLiveGeometry.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

/**
 * The runtime render binding (FCharacterTattooBuilderRenderBinding) on synthetic surface data and render buffers, no assets.
 * The live render buffer of another DDC producer is the same content in another vertex / triangle / corner order with quantised UV0.
 */
namespace UE::CharacterEditTools::Tattoo::Tests::RenderBinding
{
	/** A grid surface data: (CellsX + 1) x (CellsY + 1) vertices, 2 triangles per cell; optionally a crease at column CellsX / 2 whose
	 *  vertices are duplicated with the same position and UV0 (split by normals: the right cells use the copies). Stored order = identity. */
	UCharacterTattooBuilderSurfaceData* MakeGrid(int32 InCellsX, int32 InCellsY, bool bInCrease)
	{
		check(InCellsX > 0 && InCellsY > 0);
		UCharacterTattooBuilderSurfaceData* Data = NewObject<UCharacterTattooBuilderSurfaceData>(GetTransientPackage(), NAME_None, RF_Transient);
		auto VertexOf = [InCellsX](int32 InX, int32 InY) { return InY * (InCellsX + 1) + InX; };
		for (int32 Y = 0; Y <= InCellsY; ++Y)
		{
			for (int32 X = 0; X <= InCellsX; ++X)
			{
				Data->Positions.Add(FVector3f(X * 1.5f, Y * 1.5f, FMath::Sin(X * 0.3f) * 2.f));
				Data->Normals.Add(FVector3f(0.f, 0.f, 1.f));
				// UVs inside (0.05, 0.95): away from the grid-cell edges at 0.
				Data->UV0s.Add(FVector2f(0.05f + 0.9f * X / InCellsX, 0.05f + 0.9f * Y / InCellsY));
			}
		}
		const int32 Crease = InCellsX / 2;
		TArray<int32> CopyOfRow;
		if (bInCrease)
		{
			for (int32 Y = 0; Y <= InCellsY; ++Y)
			{
				const int32 Source = VertexOf(Crease, Y);
				// Copies first: Add must not take an element of the array it grows.
				const FVector3f Position = Data->Positions[Source];
				const FVector2f UV = Data->UV0s[Source];
				CopyOfRow.Add(Data->Positions.Add(Position));
				Data->Normals.Add(FVector3f(0.6f, 0.f, 0.8f));
				Data->UV0s.Add(UV);
			}
		}
		auto Corner = [&](int32 InX, int32 InY, int32 InCellX)
		{
			return bInCrease && InX == Crease && InCellX >= Crease ? CopyOfRow[InY] : VertexOf(InX, InY);
		};
		for (int32 Y = 0; Y < InCellsY; ++Y)
		{
			for (int32 X = 0; X < InCellsX; ++X)
			{
				Data->Indices.Append({ Corner(X, Y, X), Corner(X + 1, Y, X), Corner(X + 1, Y + 1, X) });
				Data->Indices.Append({ Corner(X, Y, X), Corner(X + 1, Y + 1, X), Corner(X, Y + 1, X) });
			}
		}
		for (int32 Vertex = 0; Vertex < Data->Positions.Num(); ++Vertex)
		{
			Data->RenderVertexIndices.Add(Vertex);
		}
		for (int32 Triangle = 0; Triangle < Data->Indices.Num() / 3; ++Triangle)
		{
			Data->TriangleIds.Add(Triangle);
		}
		Data->TopologyRevision = TEXT("render-binding-grid");
		return Data;
	}

	/** A live render section of InData in another producer's order. */
	struct FLiveSection
	{
		TArray<FVector2f> UV0s;
		TArray<FVector3f> Positions;
		TArray<int32> Corners;
		TArray<int32> TriangleIds;
		/** Per surface vertex: its render vertex (the expected binding). */
		TArray<int32> RenderOfVertex;
		/** Per surface triangle: its live triangle id. */
		TArray<int32> TriangleIdOfTriangle;
	};

	/**
	 * InData's content as a render buffer: bInPermute = random vertex and triangle order and corner rotation (seeded), else the stored
	 * order; bInHalfUVs = UV0 rounded to half precision (live UVs are quantised); triangle ids start at InBaseTriangle; InExtraVertices
	 * render vertices of other sections come first.
	 */
	FLiveSection MakeLive(TNotNull<const UCharacterTattooBuilderSurfaceData*> InData, bool bInPermute, bool bInHalfUVs, int32 InSeed, int32 InBaseTriangle = 0,
		int32 InExtraVertices = 0)
	{
		FRandomStream Random(InSeed);
		FLiveSection Live;
		const int32 NumVertices = InData->Positions.Num();
		const int32 NumTriangles = InData->Indices.Num() / 3;
		TArray<int32> VertexOrder;
		TArray<int32> TriangleOrder;
		for (int32 Index = 0; Index < NumVertices; ++Index)
		{
			VertexOrder.Add(Index);
		}
		for (int32 Index = 0; Index < NumTriangles; ++Index)
		{
			TriangleOrder.Add(Index);
		}
		if (bInPermute)
		{
			for (int32 Index = NumVertices - 1; Index > 0; --Index)
			{
				VertexOrder.Swap(Index, Random.RandRange(0, Index));
			}
			for (int32 Index = NumTriangles - 1; Index > 0; --Index)
			{
				TriangleOrder.Swap(Index, Random.RandRange(0, Index));
			}
		}
		// VertexOrder[Render - Extra] = surface vertex.
		Live.RenderOfVertex.SetNum(NumVertices);
		Live.UV0s.Init(FVector2f(-5.f, -5.f), InExtraVertices);
		Live.Positions.Init(FVector3f::ZeroVector, InExtraVertices);
		for (int32 Render = 0; Render < NumVertices; ++Render)
		{
			const int32 Vertex = VertexOrder[Render];
			Live.RenderOfVertex[Vertex] = InExtraVertices + Render;
			const FVector2f UV = InData->UV0s[Vertex];
			Live.UV0s.Add(bInHalfUVs ? FVector2f(FFloat16(UV.X).GetFloat(), FFloat16(UV.Y).GetFloat()) : UV);
			Live.Positions.Add(InData->Positions[Vertex]);
		}
		Live.TriangleIdOfTriangle.SetNum(NumTriangles);
		for (int32 Slot = 0; Slot < NumTriangles; ++Slot)
		{
			const int32 Triangle = TriangleOrder[Slot];
			const int32 Rotation = bInPermute ? Random.RandRange(0, 2) : 0;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				Live.Corners.Add(Live.RenderOfVertex[InData->Indices[Triangle * 3 + (Corner + Rotation) % 3]]);
			}
			Live.TriangleIds.Add(InBaseTriangle + Slot);
			Live.TriangleIdOfTriangle[Triangle] = InBaseTriangle + Slot;
		}
		return Live;
	}

	double MedianMs(TArray<double> InSamples)
	{
		Algo::Sort(InSamples);
		return InSamples.IsEmpty() ? 0.0 : InSamples[InSamples.Num() / 2];
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderCoreRenderBindingTest, "CharacterCreationTools.TattooBuilder.Core.RenderBinding",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderCoreRenderBindingTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo;
	using namespace UE::CharacterEditTools::Tattoo::Tests::RenderBinding;
	const FText MeshName = FText::FromString(TEXT("/Test/SKM_RenderBinding"));

	// Identity input (stored order, half-precision UV0): bIdentity, nothing remapped.
	{
		const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Data(MakeGrid(12, 9, false));
		const FLiveSection Live = MakeLive(Data.Get(), /*bInPermute*/ false, /*bInHalfUVs*/ true, 1);
		FCharacterTattooBuilderRenderBinding Binding;
		FText Error;
		TestTrue(FString::Printf(TEXT("Identity: binds (%s)"), *Error.ToString()), ResolveRenderBinding(Live.UV0s, Live.Corners, Live.TriangleIds, Data.Get(), MeshName, Binding, Error));
		TestTrue(TEXT("Identity: bIdentity"), Binding.bIdentity);
		TestEqual(TEXT("Identity: nothing remapped"), Binding.NumRemappedVertices, 0);
		TestTrue(TEXT("Identity: the stored order"), Binding.RenderVertexOfVertex == Data->RenderVertexIndices && Binding.RenderTriangleOfTriangle == Data->TriangleIds);
		TestNotEqual(TEXT("Identity: keyed"), Binding.Key, uint64(0));
	}

	// Another producer's order: random vertex and triangle permutation, rotated corners, half-precision UV0, other sections' vertices first.
	{
		const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Data(MakeGrid(17, 13, false));
		const FLiveSection Live = MakeLive(Data.Get(), /*bInPermute*/ true, /*bInHalfUVs*/ true, 36, /*InBaseTriangle*/ 40, /*InExtraVertices*/ 25);
		FCharacterTattooBuilderRenderBinding Binding;
		FText Error;
		if (TestTrue(FString::Printf(TEXT("Permuted: binds (%s)"), *Error.ToString()), ResolveRenderBinding(Live.UV0s, Live.Corners, Live.TriangleIds, Data.Get(), MeshName, Binding, Error)))
		{
			TestFalse(TEXT("Permuted: not identity"), Binding.bIdentity);
			TestTrue(TEXT("Permuted: the exact bijection"), Binding.RenderVertexOfVertex == Live.RenderOfVertex);
			TestTrue(TEXT("Permuted: every surface triangle on its live triangle"), Binding.RenderTriangleOfTriangle == Live.TriangleIdOfTriangle);
			int32 Moved = 0;
			for (int32 Vertex = 0; Vertex < Data->Positions.Num(); ++Vertex)
			{
				Moved += Live.RenderOfVertex[Vertex] != Data->RenderVertexIndices[Vertex] ? 1 : 0;
			}
			TestEqual(TEXT("Permuted: the vertices off their stored render vertex are counted as remapped"), Binding.NumRemappedVertices, Moved);
			int32 Exact = 0;
			for (int32 Vertex = 0; Vertex < Data->Positions.Num(); ++Vertex)
			{
				Exact += Live.Positions[Binding.RenderVertexOfVertex[Vertex]] == Data->Positions[Vertex] ? 1 : 0;
			}
			TestEqual(TEXT("Permuted: positions gathered through the binding are exact"), Exact, Data->Positions.Num());
		}
	}

	// UV-duplicate vertices (a crease: same position and UV0, split by normals): resolved by topology.
	{
		const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Data(MakeGrid(10, 8, true));
		const FLiveSection Live = MakeLive(Data.Get(), /*bInPermute*/ true, /*bInHalfUVs*/ true, 77);
		FCharacterTattooBuilderRenderBinding Binding;
		FText Error;
		if (TestTrue(FString::Printf(TEXT("Crease: binds (%s)"), *Error.ToString()), ResolveRenderBinding(Live.UV0s, Live.Corners, Live.TriangleIds, Data.Get(), MeshName, Binding, Error)))
		{
			TestTrue(TEXT("Crease: the duplicates are told apart by their triangles"), Binding.RenderVertexOfVertex == Live.RenderOfVertex);
			TestTrue(TEXT("Crease: every surface triangle on its live triangle"), Binding.RenderTriangleOfTriangle == Live.TriangleIdOfTriangle);
		}
	}

	// A single anchored corner plus winding uniquely pairs two vertices with the same UV0.
	{
		const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Data(NewObject<UCharacterTattooBuilderSurfaceData>(GetTransientPackage(), NAME_None, RF_Transient));
		Data->Positions.Append({ FVector3f(0.f, 0.f, 0.f), FVector3f(1.f, 0.f, 0.f), FVector3f(0.f, 1.f, 0.f) });
		Data->Normals.Init(FVector3f(0.f, 0.f, 1.f), 3);
		Data->UV0s.Append({ FVector2f(0.1f, 0.1f), FVector2f(0.5f, 0.5f), FVector2f(0.5f, 0.5f) });
		Data->Indices.Append({ 0, 1, 2 });
		const TArray<FVector2f> LiveUVs = { FVector2f(0.1f, 0.1f), FVector2f(0.5f, 0.5f), FVector2f(0.5f, 0.5f) };
		const TArray<int32> LiveCorners = { 0, 1, 2 };
		const TArray<int32> LiveTriangleIds = { 0 };
		const TArray<int32> ExpectedRenderVertices = { 0, 1, 2 };
		FCharacterTattooBuilderRenderBinding Binding;
		FText Error;
		if (TestTrue(FString::Printf(TEXT("One corner: binds (%s)"), *Error.ToString()),
			ResolveRenderBinding(LiveUVs, LiveCorners, LiveTriangleIds, Data.Get(), MeshName, Binding, Error)))
		{
			TestTrue(TEXT("One corner: winding resolves both ambiguous vertices"), Binding.RenderVertexOfVertex == ExpectedRenderVertices);
		}
	}

	// A fully ambiguous UV set is seeded from its smallest candidate list and propagated without branching.
	{
		const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Data(NewObject<UCharacterTattooBuilderSurfaceData>(GetTransientPackage(), NAME_None, RF_Transient));
		Data->Positions.Append({ FVector3f(0.f, 0.f, 0.f), FVector3f(1.f, 0.f, 0.f), FVector3f(0.f, 1.f, 0.f) });
		Data->Normals.Init(FVector3f(0.f, 0.f, 1.f), 3);
		Data->UV0s.Init(FVector2f(0.5f, 0.5f), 3);
		Data->Indices.Append({ 0, 1, 2 });
		const TArray<FVector2f> LiveUVs = { FVector2f(0.5f, 0.5f), FVector2f(0.5f, 0.5f), FVector2f(0.5f, 0.5f) };
		const TArray<int32> LiveCorners = { 0, 1, 2 };
		const TArray<int32> LiveTriangleIds = { 0 };
		FCharacterTattooBuilderRenderBinding Binding;
		FText Error;
		if (TestTrue(FString::Printf(TEXT("All ambiguous: bounded seed binds (%s)"), *Error.ToString()),
			ResolveRenderBinding(LiveUVs, LiveCorners, LiveTriangleIds, Data.Get(), MeshName, Binding, Error)))
		{
			TestEqual(TEXT("All ambiguous: one result per surface vertex"), Binding.RenderVertexOfVertex.Num(), 3);
			TestTrue(TEXT("All ambiguous: the seed produces a one-to-one map"), Binding.RenderVertexOfVertex[0] != Binding.RenderVertexOfVertex[1]
				&& Binding.RenderVertexOfVertex[0] != Binding.RenderVertexOfVertex[2] && Binding.RenderVertexOfVertex[1] != Binding.RenderVertexOfVertex[2]);
			TestTrue(TEXT("All ambiguous: the winding-preserving live triangle is recorded"), Binding.RenderTriangleOfTriangle == LiveTriangleIds);
		}
	}

	// A flipped or a removed triangle: the topology differs.
	{
		const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Data(MakeGrid(9, 7, false));
		FLiveSection Flipped = MakeLive(Data.Get(), /*bInPermute*/ true, /*bInHalfUVs*/ true, 5);
		Swap(Flipped.Corners[30], Flipped.Corners[31]);
		FCharacterTattooBuilderRenderBinding Binding;
		FText Error;
		TestFalse(TEXT("Flipped triangle: refused"), ResolveRenderBinding(Flipped.UV0s, Flipped.Corners, Flipped.TriangleIds, Data.Get(), MeshName, Binding, Error));
		TestTrue(FString::Printf(TEXT("Flipped triangle: 'The topology differs.' (%s)"), *Error.ToString()), Error.ToString().Contains(TEXT("The topology differs.")));
		TestTrue(TEXT("Flipped triangle: no partial binding"), Binding.RenderVertexOfVertex.IsEmpty());

		FLiveSection Removed = MakeLive(Data.Get(), /*bInPermute*/ true, /*bInHalfUVs*/ true, 6);
		Removed.Corners.RemoveAt(Removed.Corners.Num() - 3, 3);
		Removed.TriangleIds.Pop();
		Error = FText::GetEmpty();
		TestFalse(TEXT("Removed triangle: refused"), ResolveRenderBinding(Removed.UV0s, Removed.Corners, Removed.TriangleIds, Data.Get(), MeshName, Binding, Error));
		TestTrue(FString::Printf(TEXT("Removed triangle: 'The topology differs.' (%s)"), *Error.ToString()), Error.ToString().Contains(TEXT("The topology differs.")));

		// Same corners, one vertex's UV0 moved beyond the tolerance: unmatched.
		FLiveSection Moved = MakeLive(Data.Get(), /*bInPermute*/ true, /*bInHalfUVs*/ false, 7);
		Moved.UV0s[Moved.RenderOfVertex[11]] += FVector2f(0.01f, 0.f);
		Error = FText::GetEmpty();
		TestFalse(TEXT("Moved UV0: refused"), ResolveRenderBinding(Moved.UV0s, Moved.Corners, Moved.TriangleIds, Data.Get(), MeshName, Binding, Error));
		TestTrue(FString::Printf(TEXT("Moved UV0: 'The topology differs.' (%s)"), *Error.ToString()), Error.ToString().Contains(TEXT("The topology differs.")));
	}

	// CPU cost (one-off per mesh): ~2390 vertices (the reference face skin) and ~20k vertices, remap and identity fast path.
	{
		struct FSize
		{
			int32 CellsX;
			int32 CellsY;
		};
		const FSize Sizes[] = { { 51, 45 }, { 140, 140 } };
		TArray<FString> Parts;
		for (const FSize& Size : Sizes)
		{
			const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Data(MakeGrid(Size.CellsX, Size.CellsY, false));
			const FLiveSection Permuted = MakeLive(Data.Get(), /*bInPermute*/ true, /*bInHalfUVs*/ true, 99);
			const FLiveSection Same = MakeLive(Data.Get(), /*bInPermute*/ false, /*bInHalfUVs*/ true, 99);
			TArray<double> RemapMs;
			TArray<double> IdentityMs;
			bool bAllBound = true;
			for (int32 Run = 0; Run < 5; ++Run)
			{
				FCharacterTattooBuilderRenderBinding Binding;
				FText Error;
				double Start = FPlatformTime::Seconds();
				bAllBound &= ResolveRenderBinding(Permuted.UV0s, Permuted.Corners, Permuted.TriangleIds, Data.Get(), MeshName, Binding, Error) && !Binding.bIdentity;
				RemapMs.Add((FPlatformTime::Seconds() - Start) * 1000.0);
				Start = FPlatformTime::Seconds();
				bAllBound &= ResolveRenderBinding(Same.UV0s, Same.Corners, Same.TriangleIds, Data.Get(), MeshName, Binding, Error) && Binding.bIdentity;
				IdentityMs.Add((FPlatformTime::Seconds() - Start) * 1000.0);
			}
			TestTrue(FString::Printf(TEXT("Timing grid of %d vertices binds"), Data->Positions.Num()), bAllBound);
			Parts.Add(FString::Printf(TEXT("%d vertices / %d triangles: remap %.3f ms, identity %.3f ms"), Data->Positions.Num(), Data->Indices.Num() / 3,
				MedianMs(RemapMs), MedianMs(IdentityMs)));
		}
		AddInfo(FString::Printf(TEXT("RenderBinding bind ms: %s (median of 5, CPU, game thread)"), *FString::Join(Parts, TEXT("; "))));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
