// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/BitArray.h"
#include "CoreTypes.h"
#include "Math/Box.h"
#include "Math/IntPoint.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "MeshPaintCullGrid.h"
#include "MeshPaintPositionSource.h"
#include "MeshPaintSeamGutter.h"
#include "RHIFwd.h"
#include "RHIResources.h"
#include "Templates/SharedPointer.h"

namespace UE::MeshPaintingGpu
{
	class FMeshPaintSampleList;
	class FMeshPaintUVAtlas;

	/** Triangles in local space with the UVs the paint texture is mapped with. */
	struct FUVAtlasGeometry
	{
		TConstArrayView<FVector3f> Positions;
		/** One per position. */
		TConstArrayView<FVector2f> UVs;
		/** Three per triangle. */
		TConstArrayView<uint32> Indices;
	};

	/** What a bake gives: one position source, or the reason there is none. */
	struct FMeshPaintPositionBake
	{
		TSharedPtr<FMeshPaintUVAtlas> Atlas;
		TSharedPtr<FMeshPaintSampleList> SampleList;
		/** The UVs stack surfaces deeper than GMaxPointsPerTexel all over the mesh. It is not painted. */
		bool bTooDeep = false;
		/**
		 * The mesh needs more samples than GMaxSampleListSamples. An automatic request then gives an atlas, through which
		 * paint only reaches the first surface of a texel, and a request for a list gives nothing.
		 */
		bool bTooLargeForSampleList = false;
		/** Texels with their centre inside a triangle. */
		int32 NumCoveredTexels = 0;
		/** Of those, the texels inside several triangles at different surface points. Not counted for an atlas request. */
		int32 NumStackedTexels = 0;
		/** Of those, the texels that dropped points at GMaxPointsPerTexel. */
		int32 NumTexelsOverDepth = 0;

		bool IsValid() const
		{
			return Atlas.IsValid() || SampleList.IsValid();
		}
	};

	/**
	 * The local position and face normal of every texel of a mesh UV layout.
	 * It depends only on the geometry, the UV channel, the texture size and the gutter width, so every component that uses the same mesh shares it.
	 * The bake is a CPU rasterization with the rules of the CPU texture backend: texel centers inside a triangle, the first
	 * triangle wins, then a gutter whose texels take the closest point of the triangle they are next to. A gutter texel that
	 * two islands reach goes to the first triangle in index order, not the closest one.
	 * A texel holds one position. When a UV layout maps several surface points to one texel, paint only reaches the texel
	 * through the first of them, which is what FMeshPaintSampleList is for: BakeSource gives one or the other.
	 * The game thread finds the pages near a batch of dabs through a coarse grid of the texel positions, and the dab pass skips
	 * the tiles of those pages that no dab reaches, with a sphere per tile. A tile of a fragmented UV layout holds islands from
	 * all over the mesh and has a large sphere, so it is skipped less often, never wrongly.
	 */
	class FMeshPaintUVAtlas final : public FMeshPaintPositionSourceBase
	{
	public:
		/**
		 * Blocks until the textures exist. Returns null if the geometry is empty or invalid. Game thread only.
		 * @param InGutterTexels	Texels this close to a triangle, and covered by none, are reachable too so filtering doesn't pull
		 *							unpainted texels in along UV seams. Clamped to 0..GMaxSeamGutterTexels.
		 */
		static TSharedPtr<FMeshPaintUVAtlas> Bake(FUVAtlasGeometry const& InGeometry, const FIntPoint InSize, const int32 InGutterTexels = UE::MeshPaintingCore::GDefaultSeamGutterTexels, const int32 InPageSize = GDefaultAtlasPageSize);

		/**
		 * Bakes the position source a request asks for: an atlas, a sample list, or with an automatic request whichever the
		 * UVs need. Blocks until the GPU resources exist. Game thread only.
		 * An atlas request gives what Bake gives. The other two give nothing, with bTooDeep, for a mesh too deep to paint.
		 * @param OutSamples	For tests: the samples of the list, padding included, when the bake gives a list.
		 */
		static FMeshPaintPositionBake BakeSource(FUVAtlasGeometry const& InGeometry, const FIntPoint InSize, const int32 InGutterTexels, const EMeshPaintPositionSourceRequest InRequest, TArray<FMeshPaintSurfaceSample>* OutSamples = nullptr, const int32 InPageSize = GDefaultAtlasPageSize);

		//~ Begin IMeshPaintPositionSource Interface.
		virtual EMeshPaintPositionSourceKind GetKind() const override;
		virtual void FindPages(TConstArrayView<FSphere3f> InLocalSpheres, TBitArray<>& InOutPages) const override;
		virtual uint64 GetMemorySize() const override;
		//~ End IMeshPaintPositionSource Interface.

		/**
		 * PF_A16B16G16R16.
		 * RGB: position normalised to the local bounds.
		 * A: 0 for a texel no triangle reaches, otherwise the face normal in local space as EncodeAtlasNormalCode packs it.
		 */
		FRHITexture* GetPositionTexture() const;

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
		/** The pages with a reachable texel in each cell of a local space grid, built from the decoded texel positions. */
		FMeshPaintCullGrid PageGrid;
		int32 NumOverlappingTexels = 0;
		bool bOverlapWarned = false;
		FTextureRHIRef PositionTexture;
	};
}
