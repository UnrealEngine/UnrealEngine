// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/BitArray.h"
#include "CoreTypes.h"
#include "Math/Box.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "Math/Sphere.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "RHIFwd.h"
#include "RHIResources.h"

namespace UE::MeshPaintingGpu
{
	/**
	 * Dab passes run over tiles of this many texels, one thread group of the dab pass each.
	 * A pass that culls tiles first drops those no dab reaches, so a small tile only runs the dab loop where the brush can reach.
	 */
	inline constexpr int32 GAtlasTileSize = 8;

	/**
	 * The game thread culls dabs to pages, and pages are the unit of dirty tracking and of the preview flush.
	 * A page is coarse on purpose: finding the pages near a batch of dabs costs next to nothing, and the GPU culls the tiles of those pages.
	 * Its size is the virtual texture tile size of the paint texture (UTexture::GetVirtualTextureBuildSettings), so
	 * a painted page is one page for a virtual texture preview to produce again.
	 */
	inline constexpr int32 GDefaultAtlasPageSize = 128;
	static_assert(GDefaultAtlasPageSize % GAtlasTileSize == 0, "A page must be a whole number of tiles.");

	/** True for a page size the bake and the passes can work with: a whole number of tiles. */
	inline bool IsValidAtlasPageSize(const int32 InPageSize)
	{
		return InPageSize >= GAtlasTileSize && InPageSize % GAtlasTileSize == 0;
	}

	/** Pages along each side of a texture. */
	inline FIntPoint GetNumAtlasPages(const FIntPoint InSize, const int32 InPageSize)
	{
		return FIntPoint(FMath::DivideAndRoundUp(InSize.X, InPageSize), FMath::DivideAndRoundUp(InSize.Y, InPageSize));
	}

	/** The texels of a page, index x + y * pages per row, clipped to the texture. */
	inline FIntRect GetAtlasPageRect(const int32 InPage, const FIntPoint InSize, const int32 InPageSize)
	{
		const int32 NumPagesPerRow = FMath::DivideAndRoundUp(InSize.X, InPageSize);
		const FIntPoint Origin((InPage % NumPagesPerRow) * InPageSize, (InPage / NumPagesPerRow) * InPageSize);
		return FIntRect(Origin, FIntPoint(FMath::Min(Origin.X + InPageSize, InSize.X), FMath::Min(Origin.Y + InPageSize, InSize.Y)));
	}

	/** Steps of each of the two octahedral coordinates of an atlas normal: 0..254 maps to -1..1, so that 0 is stored exactly. */
	inline constexpr int32 GAtlasNormalSteps = 255;

	/**
	 * Packs the two quantised octahedral coordinates of a normal, each below GAtlasNormalSteps, into the 16 bit alpha of an
	 * atlas texel. 0 is never returned, it marks a texel no triangle reaches. Must match DecodeAtlasNormal in MeshPaintDabBatch.usf.
	 */
	inline constexpr uint16 EncodeAtlasNormalCode(const uint8 InOctX, const uint8 InOctY)
	{
		return (uint16)(1 + (int32)InOctX + (int32)InOctY * GAtlasNormalSteps);
	}

	/** The normal a code of EncodeAtlasNormalCode stands for, as DecodeAtlasNormal in MeshPaintDabBatch.usf gives it. */
	inline FVector3f DecodeAtlasNormalCode(const uint16 InCode)
	{
		const int32 Packed = (int32)InCode - 1;
		const FVector2f Oct((float)(Packed % GAtlasNormalSteps - 127) / 127.0f, (float)(Packed / GAtlasNormalSteps - 127) / 127.0f);
		FVector3f Normal(Oct.X, Oct.Y, 1.0f - FMath::Abs(Oct.X) - FMath::Abs(Oct.Y));
		const float Fold = FMath::Max(-Normal.Z, 0.0f);
		Normal.X += (Normal.X >= 0.0f) ? -Fold : Fold;
		Normal.Y += (Normal.Y >= 0.0f) ? -Fold : Fold;
		return Normal.GetSafeNormal();
	}

	/** What a mesh is painted through: its kind of position source. */
	enum class EMeshPaintPositionSourceKind : uint8
	{
		/** One surface point per texel, in a texture the size of the paint texture. */
		Atlas,
		/** One sample per texel and surface that maps to it, for a UV layout that stacks surfaces on the same texels. */
		SampleList,
	};

	/** Which kind of position source a bake is asked for. */
	enum class EMeshPaintPositionSourceRequest : uint8
	{
		/** A sample list when the UVs stack surfaces on the same texels, an atlas otherwise. */
		Automatic,
		Atlas,
		SampleList,
	};

	/**
	 * A texel keeps at most this many surface points. Deeper than this is heavily tiled texturing, not a layout to paint: the
	 * further points are dropped, and a mesh that drops them all over is not painted.
	 */
	inline constexpr int32 GMaxPointsPerTexel = 16;

	/**
	 * A mesh is painted through a sample list when more texels than this are inside several triangles at different surface
	 * points. A texel centre can't be inside two triangles that don't overlap, so the count has no noise from packing.
	 */
	inline constexpr int32 GMaxStackedTexelsForAtlas = 16;

	/** A mesh is too deep to paint when more than this part of the texels its triangles cover dropped points at GMaxPointsPerTexel. */
	inline constexpr float GMaxOverDepthFraction = 0.01f;

	/**
	 * A sample list holds at most this many samples, 3 GB of them. Past it a mesh is painted through an atlas, which only
	 * reaches the first surface of a texel. It keeps the buffer of the samples, and the counts of the bake, within 32 bits.
	 */
	inline constexpr int64 GMaxSampleListSamples = 256 * 1024 * 1024;

	/** A sample list is not made for a texture larger than this a side. */
	inline constexpr int32 GMaxSampleListTextureSize = 16384;

	/** Samples per block of a sample list. A block is one thread group of the sample pass, as a tile is of the dab pass. */
	inline constexpr int32 GSampleBlockSize = GAtlasTileSize * GAtlasTileSize;

	/** Blocks per chunk of a sample list. Chunks are what the game thread culls, as it culls pages for an atlas. */
	inline constexpr int32 GSampleChunkBlocks = 256;

	/**
	 * One surface point of one texel. Must match the layout MeshPaintDabBatch.usf reads samples with.
	 * The position and the normal are stored as an atlas texel stores them. A texel of GSamplePaddingTexel pads the last block.
	 */
	struct FMeshPaintSurfaceSample
	{
		uint16 Position[3];
		uint16 NormalCode;
		uint16 TexelX;
		uint16 TexelY;
	};
	static_assert(sizeof(FMeshPaintSurfaceSample) == 12, "The sample pass reads a sample as three 32 bit words.");

	/** The texel of the samples that pad the last block of a sample list. */
	inline constexpr uint16 GSamplePaddingTexel = 0xFFFF;

	/** Where the texels of a paint texture are on a surface, in the local space of that surface. */
	class IMeshPaintPositionSource
	{
	public:
		virtual ~IMeshPaintPositionSource() = default;

		virtual EMeshPaintPositionSourceKind GetKind() const = 0;

		/** Size in texels, the same as the paint texture. */
		virtual FIntPoint GetSize() const = 0;

		/** The box positions are normalised to. */
		virtual FBox3f GetLocalBounds() const = 0;

		/** World size of a texel in local space, from the surface area of the triangles and the area of their UVs. 0 when unknown. */
		virtual float GetLocalTexelWorldSize() const = 0;

		/** Texels along each side of a page. The pages of the source were laid out with it when it was baked. */
		virtual int32 GetPageSize() const = 0;

		/**
		 * Sets the bit of every page that has a reachable texel inside any of the local space spheres, and may set others near them.
		 * InOutPages has one bit per page of the texture, x + y * pages per row, with pages of GetPageSize texels.
		 */
		virtual void FindPages(TConstArrayView<FSphere3f> InLocalSpheres, TBitArray<>& InOutPages) const = 0;

		/** Sets OutPages to the pages that have a reachable texel, with the same layout as FindPages. */
		virtual void GetCoveredPages(TBitArray<>& OutPages) const = 0;

		/** Adds the tiles of the pages that have a reachable texel, as x + y * tiles per row with tiles of GAtlasTileSize texels. */
		virtual void AppendTilesOfPages(TBitArray<> const& InPages, TArray<uint32>& InOutTiles) const = 0;

		/**
		 * PF_A32B32G32R32F, one texel per tile.
		 * RGB: the centre of a sphere around the surface points of the texels of the tile in local space. 
		 * A: its radius, negative for a tile without a reachable texel.
		 * The tiles no dab reaches are dropped with it.
		 * Null for a source whose passes are not culled by tile: a sample list culls its blocks.
		 */
		virtual FRHITexture* GetTileBoundsTexture() const = 0;

		/** Memory held, in bytes, on the GPU and for culling on the CPU. The session budget counts both. */
		virtual uint64 GetMemorySize() const = 0;
	};

	/** What every position source keeps about the pages and the tiles of its texture. */
	class FMeshPaintPositionSourceBase : public IMeshPaintPositionSource
	{
	public:
		//~ Begin IMeshPaintPositionSource Interface.
		virtual FIntPoint GetSize() const override;
		virtual FBox3f GetLocalBounds() const override;
		virtual float GetLocalTexelWorldSize() const override;
		virtual int32 GetPageSize() const override;
		virtual void GetCoveredPages(TBitArray<>& OutPages) const override;
		virtual void AppendTilesOfPages(TBitArray<> const& InPages, TArray<uint32>& InOutTiles) const override;
		virtual FRHITexture* GetTileBoundsTexture() const override;
		//~ End IMeshPaintPositionSource Interface.

	protected:
		/** Bytes of the members below, with the tile bounds texture. */
		uint64 GetBaseMemorySize() const;

		FIntPoint Size = FIntPoint::ZeroValue;
		FBox3f LocalBounds = FBox3f(ForceInit);
		float LocalTexelWorldSize = 0.0f;
		int32 PageSize = GDefaultAtlasPageSize;
		/** The pages with a reachable texel. */
		TBitArray<> CoveredPages;
		/** One more than the pages. The tiles with a reachable texel of page N are PageTiles[PageTileOffsets[N]] to PageTiles[PageTileOffsets[N + 1] - 1]. */
		TArray<uint32> PageTileOffsets;
		TArray<uint32> PageTiles;
		FTextureRHIRef TileBoundsTexture;
	};
}
