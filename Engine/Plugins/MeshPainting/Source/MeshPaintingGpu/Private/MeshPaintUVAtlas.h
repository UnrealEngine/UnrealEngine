// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/BitArray.h"
#include "CoreTypes.h"
#include "Math/Box.h"
#include "Math/IntPoint.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "MeshPaintPositionSource.h"
#include "MeshPaintSeamGutter.h"
#include "MeshPaintTileGrid.h"
#include "RHIFwd.h"
#include "RHIResources.h"
#include "Templates/SharedPointer.h"

namespace UE::MeshPaintingGpu
{
	/** Triangles in local space with the UVs the paint texture is mapped with. */
	struct FUVAtlasGeometry
	{
		TConstArrayView<FVector3f> Positions;
		/** One per position. */
		TConstArrayView<FVector2f> UVs;
		/** Three per triangle. */
		TConstArrayView<uint32> Indices;
	};

	/**
	 * The local position and face normal of every texel of a mesh UV layout.
	 * It depends only on the geometry, the UV channel, the texture size and the gutter width, so every component that uses the same mesh shares it.
	 * The bake is a CPU rasterization with the rules of the CPU texture backend: texel centers inside a triangle, the first
	 * triangle wins, then a gutter whose texels take the closest point of the triangle they are next to. A gutter texel that
	 * two islands reach goes to the first triangle in index order, not the closest one.
	 * Known limitation: a texel holds one position. When a UV layout maps several surface points to one texel, paint only
	 * reaches the texel through the first of them.
	 * Tiles are culled through a grid of the texel positions, not a box per tile, because a tile of a fragmented UV layout holds
	 * islands from all over the mesh.
	 */
	class FMeshPaintUVAtlas final : public IMeshPaintPositionSource
	{
	public:
		/**
		 * Blocks until the textures exist. Returns null if the geometry is empty or invalid. Game thread only.
		 * @param InGutterTexels	Texels this close to a triangle, and covered by none, are reachable too so filtering doesn't pull
		 *							unpainted texels in along UV seams. Clamped to 0..GMaxSeamGutterTexels.
		 */
		static TSharedPtr<FMeshPaintUVAtlas> Bake(FUVAtlasGeometry const& InGeometry, const FIntPoint InSize, const int32 InGutterTexels = UE::MeshPaintingCore::GDefaultSeamGutterTexels);

		//~ Begin IMeshPaintPositionSource Interface.
		virtual FIntPoint GetSize() const override;
		virtual int32 GetNumCandidates() const override;
		virtual FRHITexture* GetPositionTexture() const override;
		virtual FBox3f GetLocalBounds() const override;
		virtual float GetLocalTexelWorldSize() const override;
		virtual void FindTiles(TConstArrayView<FSphere3f> InLocalSpheres, TBitArray<>& InOutTiles) const override;
		virtual void GetCoveredTiles(TBitArray<>& OutTiles) const override;
		virtual uint64 GetMemorySize() const override;
		//~ End IMeshPaintPositionSource Interface.

		/**
		 * Texels that a triangle covers, but that an earlier triangle covers with another surface point, which wins them. Paint
		 * only reaches those texels through the earlier surface. Triangles that share an edge don't count.
		 * Only positions are compared: two surfaces at the same place with opposite normals, like a double sided card with stacked
		 * UVs, are not counted.
		 */
		int32 GetNumOverlappingTexels() const
		{
			return NumOverlappingTexels;
		}

		/**
		 * True the first time it is called on an atlas with overlapping texels, so the overlap is reported once for the life of
		 * the atlas, however many strokes use it. Game thread only.
		 */
		bool ClaimOverlapWarning()
		{
			if (NumOverlappingTexels <= 0 || bOverlapWarned)
			{
				return false;
			}
			bOverlapWarned = true;
			return true;
		}

	private:
		FIntPoint Size = FIntPoint::ZeroValue;
		FBox3f LocalBounds = FBox3f(ForceInit);
		float LocalTexelWorldSize = 0.0f;
		/** The tiles with a reachable texel in each cell of a local space grid, built from the decoded texel positions. */
		FMeshPaintTileGrid TileGrid;
		/** The tiles with a reachable texel. */
		TBitArray<> CoveredTiles;
		int32 NumOverlappingTexels = 0;
		bool bOverlapWarned = false;
		FTextureRHIRef PositionTexture;
	};
}
