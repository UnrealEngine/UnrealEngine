// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/Array.h"
#include "Containers/BitArray.h"
#include "CoreTypes.h"
#include "HAL/UnrealMemory.h"
#include "Math/Box.h"
#include "Math/Box2D.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Math/RandomStream.h"
#include "Math/Sphere.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "MeshPaintGpuUtils.h"
#include "MeshPaintPositionSource.h"
#include "MeshPaintSampleList.h"
#include "MeshPaintUVAtlas.h"
#include "Misc/AutomationTest.h"
#include "Tests/MeshPaintGpuTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MeshPaintingGpu::Tests
{
	/** Quads in planes of constant z, each with a UV rect of its own choosing, so they can be stacked in UV space. */
	struct FStackedQuads
	{
		/**
		 * A quad from (InMin.X, InMin.Y) to (InMax.X, InMax.Y) at InZ, mapped corner for corner to the UV rect.
		 * It faces +Z, or -Z with bInFaceDown, where its triangles wind the other way in UV space too.
		 */
		void AddQuad(const FVector2f InMin, const FVector2f InMax, const float InZ, const FVector2f InUVMin, const FVector2f InUVMax, const bool bInFaceDown = false)
		{
			const uint32 First = (uint32)Storage.Positions.Num();
			Storage.Positions.Add(FVector3f(InMin.X, InMin.Y, InZ));
			Storage.Positions.Add(FVector3f(InMax.X, InMin.Y, InZ));
			Storage.Positions.Add(FVector3f(InMax.X, InMax.Y, InZ));
			Storage.Positions.Add(FVector3f(InMin.X, InMax.Y, InZ));
			Storage.UVs.Add(FVector2f(InUVMin.X, InUVMin.Y));
			Storage.UVs.Add(FVector2f(InUVMax.X, InUVMin.Y));
			Storage.UVs.Add(FVector2f(InUVMax.X, InUVMax.Y));
			Storage.UVs.Add(FVector2f(InUVMin.X, InUVMax.Y));
			// The paint adapters call a triangle front facing from the side of (V2 - V0) x (V1 - V0).
			const uint32 FaceUp[6] = { First, First + 2, First + 1, First, First + 3, First + 2 };
			const uint32 FaceDown[6] = { First, First + 1, First + 2, First, First + 2, First + 3 };
			Storage.Indices.Append(bInFaceDown ? FaceDown : FaceUp, 6);
		}

		FUVAtlasGeometry GetGeometry() const
		{
			FUVAtlasGeometry Geometry;
			Geometry.Positions = Storage.Positions;
			Geometry.UVs = Storage.UVs;
			Geometry.Indices = Storage.Indices;
			return Geometry;
		}

		FTestGeometryStorage Storage;
	};

	/** What a bake asked for a sample list gave, counted per texel. */
	struct FSampleListBake
	{
		FSampleListBake(FUVAtlasGeometry const& InGeometry, const FIntPoint InSize, const int32 InGutterTexels, const EMeshPaintPositionSourceRequest InRequest)
			: Size(InSize)
		{
			Bake = FMeshPaintUVAtlas::BakeSource(InGeometry, InSize, InGutterTexels, InRequest, &Samples);
			SamplesPerTexel.SetNumZeroed(InSize.X * InSize.Y);
			if (!Bake.SampleList.IsValid())
			{
				return;
			}
			for (int32 Index = 0; Index < Samples.Num(); ++Index)
			{
				FMeshPaintSurfaceSample const& Sample = Samples[Index];
				if (Sample.TexelX == GSamplePaddingTexel)
				{
					++NumPadding;
					bPaddingOnlyAtEnd &= Index >= Bake.SampleList->GetNumSamples();
					continue;
				}
				if ((int32)Sample.TexelX >= InSize.X || (int32)Sample.TexelY >= InSize.Y || Sample.NormalCode == 0)
				{
					++NumBadSamples;
					continue;
				}
				++SamplesPerTexel[(int32)Sample.TexelY * InSize.X + (int32)Sample.TexelX];
			}
		}

		FVector3f GetPosition(FMeshPaintSurfaceSample const& InSample) const
		{
			const FBox3f Bounds = Bake.SampleList->GetLocalBounds();
			return Bounds.Min + FVector3f(InSample.Position[0], InSample.Position[1], InSample.Position[2]) / 65535.0f * (Bounds.Max - Bounds.Min);
		}

		/** Texels whose number of samples is not InPerReachableTexel times what InReachable says, 1 or 0. */
		int32 CountTexelsUnlike(TConstArrayView<int32> InReachable, const int32 InPerReachableTexel) const
		{
			int32 NumUnlike = 0;
			for (int32 TexelIndex = 0; TexelIndex < SamplesPerTexel.Num(); ++TexelIndex)
			{
				NumUnlike += (SamplesPerTexel[TexelIndex] != InReachable[TexelIndex] * InPerReachableTexel) ? 1 : 0;
			}
			return NumUnlike;
		}

		int32 GetMaxSamplesPerTexel() const
		{
			int32 MaxSamples = 0;
			for (const int32 NumTexelSamples : SamplesPerTexel)
			{
				MaxSamples = FMath::Max(MaxSamples, NumTexelSamples);
			}
			return MaxSamples;
		}

		FIntPoint Size;
		FMeshPaintPositionBake Bake;
		TArray<FMeshPaintSurfaceSample> Samples;
		TArray<int32> SamplesPerTexel;
		int32 NumPadding = 0;
		int32 NumBadSamples = 0;
		bool bPaddingOnlyAtEnd = true;
	};

	/** 1 for each texel the atlas of the geometry reaches, 0 for the others. Empty when the atlas can't be read. */
	static TArray<int32> GetAtlasReachableTexels(FUVAtlasGeometry const& InGeometry, const FIntPoint InSize, const int32 InGutterTexels, TArray<FLinearColor>* OutAtlasTexels = nullptr)
	{
		TArray<int32> Reachable;
		const TSharedPtr<FMeshPaintUVAtlas> Atlas = FMeshPaintUVAtlas::Bake(InGeometry, InSize, InGutterTexels);
		if (!Atlas.IsValid())
		{
			return Reachable;
		}
		const TArray<FLinearColor> Texels = ReadTexture(Atlas->GetPositionTexture());
		if (Texels.Num() != InSize.X * InSize.Y)
		{
			return Reachable;
		}
		for (FLinearColor const& Texel : Texels)
		{
			Reachable.Add((Texel.A > 0.0f) ? 1 : 0);
		}
		if (OutAtlasTexels != nullptr)
		{
			*OutAtlasTexels = Texels;
		}
		return Reachable;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintSampleListBakeTest, "Editor.MeshPainting.Gpu.SampleList.Bake", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintSampleListBakeTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	const FIntPoint Size(64, 64);
	const FVector2f UVMin(0.25f, 0.25f);
	const FVector2f UVMax(0.75f, 0.75f);
	constexpr int32 NumRectTexels = 32 * 32;

	// What every stacked fixture is checked for: a list under an automatic request, with a whole number of samples per
	// texel the atlas reaches, gutter texels included, because every surface is an island of its own that pads its border.
	const auto CheckStack = [this, Size](TCHAR const* InName, Tests::FStackedQuads const& InQuads, const int32 InNumSurfaces, const int32 InNumStackedTexels)
	{
		const FUVAtlasGeometry Geometry = InQuads.GetGeometry();
		for (const int32 GutterTexels : { 0, 1, 2 })
		{
			const FString What = FString::Printf(TEXT("%s with a gutter of %d"), InName, GutterTexels);
			const TArray<int32> Reachable = Tests::GetAtlasReachableTexels(Geometry, Size, GutterTexels);
			if (!TestEqual(*FString::Printf(TEXT("%s: the atlas was read"), *What), Reachable.Num(), Size.X * Size.Y))
			{
				continue;
			}
			const Tests::FSampleListBake Automatic(Geometry, Size, GutterTexels, EMeshPaintPositionSourceRequest::Automatic);
			if (!TestTrue(*FString::Printf(TEXT("%s: an automatic request gives a sample list"), *What), Automatic.Bake.SampleList.IsValid() && !Automatic.Bake.Atlas.IsValid() && !Automatic.Bake.bTooDeep))
			{
				continue;
			}
			TestEqual(*FString::Printf(TEXT("%s: the texels inside several surfaces"), *What), Automatic.Bake.NumStackedTexels, InNumStackedTexels);
			TestEqual(*FString::Printf(TEXT("%s: no texel is too deep"), *What), Automatic.Bake.NumTexelsOverDepth, 0);
			TestEqual(*FString::Printf(TEXT("%s: every texel has a sample per surface, and the texels the atlas doesn't reach have none"), *What), Automatic.CountTexelsUnlike(Reachable, InNumSurfaces), 0);
			TestEqual(*FString::Printf(TEXT("%s: every sample names a texel of the texture and a normal"), *What), Automatic.NumBadSamples, 0);
			TestEqual(*FString::Printf(TEXT("%s: the samples fill whole blocks"), *What), Automatic.Samples.Num() % GSampleBlockSize, 0);
			TestEqual(*FString::Printf(TEXT("%s: the padding is what the blocks hold beyond the samples"), *What), Automatic.NumPadding, Automatic.Samples.Num() - Automatic.Bake.SampleList->GetNumSamples());
			TestTrue(*FString::Printf(TEXT("%s: the padding is at the end"), *What), Automatic.bPaddingOnlyAtEnd);
			TestEqual(*FString::Printf(TEXT("%s: the list counts its blocks"), *What), Automatic.Bake.SampleList->GetNumBlocks() * GSampleBlockSize, Automatic.Samples.Num());
		}
	};

	// Two shells with the same UVs, apart on the surface.
	{
		Tests::FStackedQuads Quads;
		Quads.AddQuad(FVector2f(0.0f, 0.0f), FVector2f(10.0f, 10.0f), 0.0f, UVMin, UVMax);
		Quads.AddQuad(FVector2f(0.0f, 0.0f), FVector2f(10.0f, 10.0f), 10.0f, UVMin, UVMax);
		CheckStack(TEXT("Two shells"), Quads, 2, NumRectTexels);

		// Asked for an atlas, the same mesh gives today's atlas, which only holds the first shell and says so.
		const FMeshPaintPositionBake AtlasBake = FMeshPaintUVAtlas::BakeSource(Quads.GetGeometry(), Size, 1, EMeshPaintPositionSourceRequest::Atlas);
		if (TestTrue(TEXT("Two shells: an atlas request gives an atlas"), AtlasBake.Atlas.IsValid() && !AtlasBake.SampleList.IsValid()))
		{
			TestEqual(TEXT("Two shells: the atlas counts the overlapping texels"), AtlasBake.Atlas->GetNumOverlappingTexels(), NumRectTexels);
		}
	}

	// Three shells.
	{
		Tests::FStackedQuads Quads;
		Quads.AddQuad(FVector2f(0.0f, 0.0f), FVector2f(10.0f, 10.0f), 0.0f, UVMin, UVMax);
		Quads.AddQuad(FVector2f(20.0f, 0.0f), FVector2f(30.0f, 10.0f), 0.0f, UVMin, UVMax);
		Quads.AddQuad(FVector2f(40.0f, 0.0f), FVector2f(50.0f, 10.0f), 5.0f, UVMin, UVMax);
		CheckStack(TEXT("Three shells"), Quads, 3, NumRectTexels);
	}

	// The texture repeats: a shell mapped to another whole UV tile lands on the texels of the first, as the top and the
	// bottom of a box do when the bottom is unwrapped one tile to the side.
	{
		Tests::FStackedQuads Quads;
		Quads.AddQuad(FVector2f(0.0f, 0.0f), FVector2f(10.0f, 10.0f), 10.0f, UVMin, UVMax);
		Quads.AddQuad(FVector2f(0.0f, 0.0f), FVector2f(10.0f, 10.0f), 0.0f, UVMin + FVector2f(-1.0f, 2.0f), UVMax + FVector2f(-1.0f, 2.0f), true);
		CheckStack(TEXT("A shell in another UV tile"), Quads, 2, NumRectTexels);
	}

	// A shell across the border of the UV tile takes the texels on both sides of the texture.
	{
		Tests::FStackedQuads Quads;
		Quads.AddQuad(FVector2f(0.0f, 0.0f), FVector2f(10.0f, 10.0f), 0.0f, UVMin + FVector2f(0.5f, 0.0f), UVMax + FVector2f(0.5f, 0.0f));
		const TArray<int32> Reachable = Tests::GetAtlasReachableTexels(Quads.GetGeometry(), Size, 0);
		if (TestEqual(TEXT("A shell across the tile border: the atlas was read"), Reachable.Num(), Size.X * Size.Y))
		{
			int32 NumReachable = 0;
			int32 NumReachableInMiddle = 0;
			for (int32 TexelIndex = 0; TexelIndex < Reachable.Num(); ++TexelIndex)
			{
				if (Reachable[TexelIndex] != 0)
				{
					++NumReachable;
					const int32 X = TexelIndex % Size.X;
					NumReachableInMiddle += (X >= 16 && X < 48) ? 1 : 0;
				}
			}
			TestEqual(TEXT("A shell across the tile border: it reaches as many texels as it covers"), NumReachable, NumRectTexels);
			TestEqual(TEXT("A shell across the tile border: all of them at the two sides of the texture"), NumReachableInMiddle, 0);
		}
	}

	// A mirrored half: the other side of x = 0, with the UVs of the first half.
	{
		Tests::FStackedQuads Quads;
		Quads.AddQuad(FVector2f(0.0f, 0.0f), FVector2f(10.0f, 10.0f), 0.0f, UVMin, UVMax);
		Quads.AddQuad(FVector2f(0.0f, 0.0f), FVector2f(-10.0f, 10.0f), 0.0f, UVMin, UVMax, true);
		// The mirror image of a quad that faces down faces up.
		CheckStack(TEXT("Mirrored halves"), Quads, 2, NumRectTexels);
	}

	// A double sided card: the two sides are at the same place, and only their normals tell them apart.
	{
		Tests::FStackedQuads Quads;
		Quads.AddQuad(FVector2f(0.0f, 0.0f), FVector2f(10.0f, 10.0f), 0.0f, UVMin, UVMax);
		Quads.AddQuad(FVector2f(0.0f, 0.0f), FVector2f(10.0f, 10.0f), 0.0f, UVMin, UVMax, true);
		CheckStack(TEXT("Double sided card"), Quads, 2, NumRectTexels);
	}

	// One surface: an automatic request gives the atlas, and a list asked for holds exactly the texels of the atlas, each
	// once, at the point and with the normal the atlas has. The quads are welded, so the triangles around a vertex of the
	// border are one island and pad a gutter texel once.
	{
		Tests::FStackedQuads Quads;
		Quads.AddQuad(FVector2f(0.0f, 0.0f), FVector2f(10.0f, 10.0f), 0.0f, FVector2f(0.2f, 0.2f), FVector2f(0.5f, 0.5f));
		Quads.AddQuad(FVector2f(10.0f, 0.0f), FVector2f(20.0f, 10.0f), 3.0f, FVector2f(0.5f, 0.2f), FVector2f(0.8f, 0.5f));
		// Welded to the first two along their edges, with a fold between them.
		Quads.Storage.Positions[4] = Quads.Storage.Positions[1];
		Quads.Storage.Positions[7] = Quads.Storage.Positions[2];
		Quads.AddQuad(FVector2f(0.0f, 10.0f), FVector2f(10.0f, 20.0f), 0.0f, FVector2f(0.2f, 0.5f), FVector2f(0.5f, 0.8f));
		Quads.AddQuad(FVector2f(10.0f, 10.0f), FVector2f(20.0f, 20.0f), 0.0f, FVector2f(0.5f, 0.5f), FVector2f(0.8f, 0.8f));
		// The corner the last quad shares with the raised edge of the second.
		Quads.Storage.Positions[13] = Quads.Storage.Positions[6];
		const FUVAtlasGeometry Geometry = Quads.GetGeometry();
		for (const int32 GutterTexels : { 0, 2 })
		{
			const FString What = FString::Printf(TEXT("One surface with a gutter of %d"), GutterTexels);
			TArray<FLinearColor> AtlasTexels;
			const TArray<int32> Reachable = Tests::GetAtlasReachableTexels(Geometry, Size, GutterTexels, &AtlasTexels);
			if (!TestEqual(*FString::Printf(TEXT("%s: the atlas was read"), *What), Reachable.Num(), Size.X * Size.Y))
			{
				continue;
			}
			const FMeshPaintPositionBake Automatic = FMeshPaintUVAtlas::BakeSource(Geometry, Size, GutterTexels, EMeshPaintPositionSourceRequest::Automatic);
			TestTrue(*FString::Printf(TEXT("%s: an automatic request gives an atlas"), *What), Automatic.Atlas.IsValid() && !Automatic.SampleList.IsValid());
			TestEqual(*FString::Printf(TEXT("%s: no texel is inside several surfaces"), *What), Automatic.NumStackedTexels, 0);
			if (Automatic.Atlas.IsValid())
			{
				const TArray<FLinearColor> AutomaticTexels = ReadTexture(Automatic.Atlas->GetPositionTexture());
				TestTrue(*FString::Printf(TEXT("%s: the atlas of an automatic request is the atlas of an atlas request"), *What), AutomaticTexels == AtlasTexels);
			}

			const Tests::FSampleListBake Asked(Geometry, Size, GutterTexels, EMeshPaintPositionSourceRequest::SampleList);
			if (!TestTrue(*FString::Printf(TEXT("%s: a list request gives a sample list"), *What), Asked.Bake.SampleList.IsValid()))
			{
				continue;
			}
			TestEqual(*FString::Printf(TEXT("%s: the list has one sample per texel of the atlas"), *What), Asked.CountTexelsUnlike(Reachable, 1), 0);
			int32 NumUnlikeAtlas = 0;
			for (FMeshPaintSurfaceSample const& Sample : Asked.Samples)
			{
				if (Sample.TexelX == GSamplePaddingTexel)
				{
					continue;
				}
				FLinearColor const& Texel = AtlasTexels[(int32)Sample.TexelY * Size.X + (int32)Sample.TexelX];
				NumUnlikeAtlas += (FMath::RoundToInt32(Texel.R * 65535.0f) != (int32)Sample.Position[0] || FMath::RoundToInt32(Texel.G * 65535.0f) != (int32)Sample.Position[1]
					|| FMath::RoundToInt32(Texel.B * 65535.0f) != (int32)Sample.Position[2] || FMath::RoundToInt32(Texel.A * 65535.0f) != (int32)Sample.NormalCode) ? 1 : 0;
			}
			TestEqual(*FString::Printf(TEXT("%s: every sample is the point of the atlas at its texel"), *What), NumUnlikeAtlas, 0);
		}
	}

	// A handful of stacked texels stays an atlas, a few more make a list.
	{
		for (const int32 NumStackedSide : { 4, 5 })
		{
			Tests::FStackedQuads Quads;
			Quads.AddQuad(FVector2f(0.0f, 0.0f), FVector2f(10.0f, 10.0f), 0.0f, FVector2f(0.125f, 0.125f), FVector2f(0.875f, 0.875f));
			const float StackedUVMax = 0.25f + (float)NumStackedSide / 64.0f;
			Quads.AddQuad(FVector2f(0.0f, 0.0f), FVector2f(1.0f, 1.0f), 5.0f, FVector2f(0.25f, 0.25f), FVector2f(StackedUVMax, StackedUVMax));
			const FMeshPaintPositionBake Bake = FMeshPaintUVAtlas::BakeSource(Quads.GetGeometry(), Size, 1, EMeshPaintPositionSourceRequest::Automatic);
			const int32 NumStacked = NumStackedSide * NumStackedSide;
			TestEqual(*FString::Printf(TEXT("A stack of %d texels is counted"), NumStacked), Bake.NumStackedTexels, NumStacked);
			if (NumStacked <= GMaxStackedTexelsForAtlas)
			{
				TestTrue(*FString::Printf(TEXT("A stack of %d texels stays an atlas"), NumStacked), Bake.Atlas.IsValid() && !Bake.SampleList.IsValid());
				if (Bake.Atlas.IsValid())
				{
					TestEqual(*FString::Printf(TEXT("A stack of %d texels: the atlas counts them as overlapping"), NumStacked), Bake.Atlas->GetNumOverlappingTexels(), NumStacked);
				}
			}
			else
			{
				TestTrue(*FString::Printf(TEXT("A stack of %d texels makes a sample list"), NumStacked), Bake.SampleList.IsValid() && !Bake.Atlas.IsValid());
			}
		}
	}

	// Deeper than a texel keeps, in a corner of a large mesh: the texels are clamped and the mesh still paints.
	{
		const FIntPoint LargeSize(128, 128);
		Tests::FStackedQuads Quads;
		Quads.AddQuad(FVector2f(0.0f, 0.0f), FVector2f(10.0f, 10.0f), 0.0f, FVector2f(0.125f, 0.125f), FVector2f(0.875f, 0.875f));
		constexpr int32 NumStackedQuads = 20;
		for (int32 Index = 0; Index < NumStackedQuads; ++Index)
		{
			Quads.AddQuad(FVector2f(0.0f, 0.0f), FVector2f(1.0f, 1.0f), 1.0f + (float)Index, FVector2f(0.25f, 0.25f), FVector2f(0.3125f, 0.3125f));
		}
		const Tests::FSampleListBake Clamped(Quads.GetGeometry(), LargeSize, 1, EMeshPaintPositionSourceRequest::Automatic);
		if (TestTrue(TEXT("A deep corner: the mesh still gets a sample list"), Clamped.Bake.SampleList.IsValid() && !Clamped.Bake.bTooDeep))
		{
			TestEqual(TEXT("A deep corner: the texels that dropped points are counted"), Clamped.Bake.NumTexelsOverDepth, 8 * 8);
			TestEqual(TEXT("A deep corner: the list reports them"), Clamped.Bake.SampleList->GetNumTexelsOverDepth(), 8 * 8);
			TestEqual(TEXT("A deep corner: no texel keeps more points than the limit"), Clamped.GetMaxSamplesPerTexel(), GMaxPointsPerTexel);
		}
	}

	// Deep all over: not painted, whichever of the two is asked for. Asked for an atlas it still gives today's.
	{
		Tests::FStackedQuads Quads;
		for (int32 Index = 0; Index < 20; ++Index)
		{
			Quads.AddQuad(FVector2f(0.0f, 0.0f), FVector2f(10.0f, 10.0f), (float)Index, UVMin, UVMax);
		}
		for (const EMeshPaintPositionSourceRequest Request : { EMeshPaintPositionSourceRequest::Automatic, EMeshPaintPositionSourceRequest::SampleList })
		{
			const FMeshPaintPositionBake Bake = FMeshPaintUVAtlas::BakeSource(Quads.GetGeometry(), Size, 1, Request);
			TestTrue(TEXT("Deep all over: the bake says so and gives nothing"), Bake.bTooDeep && !Bake.IsValid());
			TestEqual(TEXT("Deep all over: every covered texel dropped points"), Bake.NumTexelsOverDepth, Bake.NumCoveredTexels);
		}
		const FMeshPaintPositionBake AtlasBake = FMeshPaintUVAtlas::BakeSource(Quads.GetGeometry(), Size, 1, EMeshPaintPositionSourceRequest::Atlas);
		TestTrue(TEXT("Deep all over: an atlas request gives an atlas"), AtlasBake.Atlas.IsValid() && !AtlasBake.bTooDeep);
	}

	// Geometry that can't be baked gives nothing, and is not too deep.
	{
		FUVAtlasGeometry Empty;
		const FMeshPaintPositionBake Bake = FMeshPaintUVAtlas::BakeSource(Empty, Size, 1, EMeshPaintPositionSourceRequest::Automatic);
		TestTrue(TEXT("Empty geometry gives no position source"), !Bake.IsValid() && !Bake.bTooDeep);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintSampleListCullTest, "Editor.MeshPainting.Gpu.SampleList.Cull", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintSampleListCullTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	// Two shells far apart on the surface, at a size that gives the list several chunks and the texture several pages.
	const FIntPoint Size(600, 520);
	Tests::FStackedQuads Quads;
	Quads.AddQuad(FVector2f(0.0f, 0.0f), FVector2f(100.0f, 100.0f), 0.0f, FVector2f(0.05f, 0.05f), FVector2f(0.95f, 0.95f));
	Quads.AddQuad(FVector2f(300.0f, 50.0f), FVector2f(400.0f, 150.0f), 80.0f, FVector2f(0.05f, 0.05f), FVector2f(0.95f, 0.95f));
	const Tests::FSampleListBake Baked(Quads.GetGeometry(), Size, 1, EMeshPaintPositionSourceRequest::Automatic);
	if (!TestTrue(TEXT("The shells give a sample list"), Baked.Bake.SampleList.IsValid()))
	{
		return false;
	}
	FMeshPaintSampleList const& List = *Baked.Bake.SampleList;
	const FIntPoint NumPages = GetNumAtlasPages(Size, List.GetPageSize());

	// Enough samples for the sort to work in several parts and the texture in several bands of rows. A second bake gives
	// the same samples in the same order, whatever the threads did.
	TestTrue(TEXT("The list has enough samples for the sort to split them"), List.GetNumSamples() > 200000);
	{
		const Tests::FSampleListBake Again(Quads.GetGeometry(), Size, 1, EMeshPaintPositionSourceRequest::Automatic);
		TestTrue(TEXT("A second bake gives the same samples in the same order"), Again.Samples.Num() == Baked.Samples.Num()
			&& FMemory::Memcmp(Again.Samples.GetData(), Baked.Samples.GetData(), Baked.Samples.Num() * sizeof(FMeshPaintSurfaceSample)) == 0);
	}

	// Every sample is a point of one of the two shells, the point its texel maps to, or for a gutter texel the nearest
	// point of the shell, a gutter texel away at most. Each texel has one of each shell.
	{
		const FBox2f ShellRects[2] = { FBox2f(FVector2f(0.0f, 0.0f), FVector2f(100.0f, 100.0f)), FBox2f(FVector2f(300.0f, 50.0f), FVector2f(400.0f, 150.0f)) };
		const float ShellHeights[2] = { 0.0f, 80.0f };
		TArray<uint8> ShellsPerTexel;
		ShellsPerTexel.SetNumZeroed(Size.X * Size.Y);
		int32 NumOffShells = 0;
		int32 NumAwayFromTexel = 0;
		int32 NumFacingDown = 0;
		for (int32 Index = 0; Index < List.GetNumSamples(); ++Index)
		{
			FMeshPaintSurfaceSample const& Sample = Baked.Samples[Index];
			const FVector3f Position = Baked.GetPosition(Sample);
			const int32 Shell = (Position.Z > 40.0f) ? 1 : 0;
			// A position is stored with 16 bits over the 400 units of the bounds.
			constexpr float PositionTolerance = 0.02f;
			const FVector2f InShell((Position.X - ShellRects[Shell].Min.X) / 100.0f, (Position.Y - ShellRects[Shell].Min.Y) / 100.0f);
			if (FMath::Abs(Position.Z - ShellHeights[Shell]) > PositionTolerance || InShell.X < -0.001f || InShell.X > 1.001f || InShell.Y < -0.001f || InShell.Y > 1.001f)
			{
				++NumOffShells;
				continue;
			}
			// Where the point is in the texture, against the centre of the texel of the sample.
			const FVector2f TexelPosition = (FVector2f(0.05f) + InShell * 0.9f) * FVector2f(Size);
			const FVector2f TexelCentre((float)Sample.TexelX + 0.5f, (float)Sample.TexelY + 0.5f);
			// A gutter of one texel, reached along a diagonal at most, and the rounding of the position.
			NumAwayFromTexel += (FVector2f::Distance(TexelPosition, TexelCentre) > 1.0f + 0.2f) ? 1 : 0;
			NumFacingDown += (DecodeAtlasNormalCode(Sample.NormalCode).Z < 0.99f) ? 1 : 0;
			ShellsPerTexel[(int32)Sample.TexelY * Size.X + (int32)Sample.TexelX] |= (uint8)(1 << Shell);
		}
		int32 NumTexelsWithOneShell = 0;
		for (const uint8 Shells : ShellsPerTexel)
		{
			NumTexelsWithOneShell += (Shells == 1 || Shells == 2) ? 1 : 0;
		}
		TestEqual(TEXT("Every sample is a point of one of the shells"), NumOffShells, 0);
		TestEqual(TEXT("Every sample is the point its texel maps to, or within the gutter of it"), NumAwayFromTexel, 0);
		TestEqual(TEXT("Every sample has the normal of its shell"), NumFacingDown, 0);
		TestEqual(TEXT("Every texel that has a sample has one of each shell"), NumTexelsWithOneShell, 0);
	}
	const int32 NumTilesPerRow = FMath::DivideAndRoundUp(Size.X, GAtlasTileSize);
	const int32 NumTiles = NumTilesPerRow * FMath::DivideAndRoundUp(Size.Y, GAtlasTileSize);
	TestTrue(TEXT("The list has several chunks"), List.GetNumChunks() > 4);
	TestEqual(TEXT("The chunks hold the blocks"), List.GetNumChunks(), FMath::DivideAndRoundUp(List.GetNumBlocks(), GSampleChunkBlocks));

	// The samples of a block are close together: the curve keeps the two shells apart, so only a block where the curve
	// passes from one to the other can hold samples of both.
	int32 NumMixedBlocks = 0;
	for (int32 Block = 0; Block < List.GetNumBlocks(); ++Block)
	{
		bool bLow = false;
		bool bHigh = false;
		for (int32 Index = 0; Index < GSampleBlockSize; ++Index)
		{
			FMeshPaintSurfaceSample const& Sample = Baked.Samples[Block * GSampleBlockSize + Index];
			if (Sample.TexelX != GSamplePaddingTexel)
			{
				const bool bSampleHigh = Baked.GetPosition(Sample).Z > 40.0f;
				bHigh |= bSampleHigh;
				bLow |= !bSampleHigh;
			}
		}
		NumMixedBlocks += (bLow && bHigh) ? 1 : 0;
	}
	TestTrue(*FString::Printf(TEXT("Nearly no block holds samples of both shells (%d of %d)"), NumMixedBlocks, List.GetNumBlocks()), NumMixedBlocks <= 8);

	// Every sample inside a sphere is in a chunk the list finds, writes to a page it finds, and to a tile of that page.
	TBitArray<> AllPages;
	List.GetCoveredPages(AllPages);
	TestEqual(TEXT("The covered pages have a bit per page"), AllPages.Num(), NumPages.X * NumPages.Y);

	FRandomStream Random(11);
	int32 NumInside = 0;
	int32 NumMissedChunks = 0;
	int32 NumMissedPages = 0;
	int32 NumMissedTiles = 0;
	int32 NumChunksFound = 0;
	constexpr int32 NumQueries = 40;
	for (int32 Query = 0; Query < NumQueries; ++Query)
	{
		FMeshPaintSurfaceSample const& Centre = Baked.Samples[Random.RandRange(0, List.GetNumSamples() - 1)];
		const FSphere3f Sphere(Baked.GetPosition(Centre) + FVector3f(Random.FRandRange(-2.0f, 2.0f), Random.FRandRange(-2.0f, 2.0f), Random.FRandRange(-2.0f, 2.0f)), Random.FRandRange(0.5f, 12.0f));
		TBitArray<> Chunks(false, List.GetNumChunks());
		List.FindChunks(MakeArrayView(&Sphere, 1), Chunks);
		NumChunksFound += Chunks.CountSetBits();
		TBitArray<> Pages(false, NumPages.X * NumPages.Y);
		List.FindPages(MakeArrayView(&Sphere, 1), Pages);
		TArray<uint32> Tiles;
		List.AppendTilesOfPages(Pages, Tiles);
		TBitArray<> TileBits(false, NumTiles);
		for (const uint32 Tile : Tiles)
		{
			TileBits[(int32)Tile] = true;
		}

		for (int32 Index = 0; Index < List.GetNumSamples(); ++Index)
		{
			FMeshPaintSurfaceSample const& Sample = Baked.Samples[Index];
			if (FVector3f::DistSquared(Baked.GetPosition(Sample), Sphere.Center) > FMath::Square(Sphere.W))
			{
				continue;
			}
			++NumInside;
			NumMissedChunks += Chunks[Index / (GSampleBlockSize * GSampleChunkBlocks)] ? 0 : 1;
			NumMissedPages += Pages[((int32)Sample.TexelY / List.GetPageSize()) * NumPages.X + (int32)Sample.TexelX / List.GetPageSize()] ? 0 : 1;
			NumMissedTiles += TileBits[((int32)Sample.TexelY / GAtlasTileSize) * NumTilesPerRow + (int32)Sample.TexelX / GAtlasTileSize] ? 0 : 1;
		}
	}
	TestTrue(TEXT("The spheres hold samples"), NumInside > 0);
	TestEqual(TEXT("Every sample inside a sphere is in a chunk that is found"), NumMissedChunks, 0);
	TestEqual(TEXT("Every sample inside a sphere writes to a page that is found"), NumMissedPages, 0);
	TestEqual(TEXT("Every sample inside a sphere writes to a tile of the pages found"), NumMissedTiles, 0);
	TestTrue(*FString::Printf(TEXT("A small sphere finds a few of the chunks (%d on average of %d)"), NumChunksFound / NumQueries, List.GetNumChunks()), NumChunksFound < NumQueries * List.GetNumChunks() / 2);

	// The blocks of the chunks, for the pass to cull.
	TBitArray<> FirstAndLast(false, List.GetNumChunks());
	FirstAndLast[0] = true;
	FirstAndLast[List.GetNumChunks() - 1] = true;
	TArray<uint32> Blocks;
	List.AppendBlocksOfChunks(FirstAndLast, Blocks);
	const int32 NumLastChunkBlocks = List.GetNumBlocks() - (List.GetNumChunks() - 1) * GSampleChunkBlocks;
	TestEqual(TEXT("The first chunk is whole and the last one ends with the blocks"), Blocks.Num(), GSampleChunkBlocks + NumLastChunkBlocks);
	TestTrue(TEXT("The last block of the last chunk is the last block"), !Blocks.IsEmpty() && (int32)Blocks.Last() == List.GetNumBlocks() - 1);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
