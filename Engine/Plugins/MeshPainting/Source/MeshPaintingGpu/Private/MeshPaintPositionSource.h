// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/BitArray.h"
#include "CoreTypes.h"
#include "Math/Box.h"
#include "Math/IntPoint.h"
#include "Math/Sphere.h"

class FRHITexture;

namespace UE::MeshPaintingGpu
{
	/**
	 * Dab passes run over tiles of this many texels, and tiles are the unit of dab culling and of dirty tracking.
	 * One tile is one thread group of the dab pass. A small tile only runs the dab loop where the brush can reach.
	 */
	inline constexpr int32 GAtlasTileSize = 8;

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

	/**
	 * Where the texels of a paint texture are on a surface, in the local space of that surface.
	 * A texel can have several candidate positions when several surface points map to it. The paint pass gives the texel
	 * the largest paint amount over its candidates.
	 */
	class IMeshPaintPositionSource
	{
	public:
		virtual ~IMeshPaintPositionSource() = default;

		/** Size in texels, the same as the paint texture. */
		virtual FIntPoint GetSize() const = 0;

		virtual int32 GetNumCandidates() const = 0;

		/**
		 * PF_A16B16G16R16. RGB: position normalised to the local bounds. A: 0 for a texel no triangle reaches, otherwise
		 * the face normal in local space as EncodeAtlasNormalCode packs it.
		 */
		virtual FRHITexture* GetPositionTexture() const = 0;

		/** The box positions are normalised to. */
		virtual FBox3f GetLocalBounds() const = 0;

		/** World size of a texel in local space, from the surface area of the triangles and the area of their UVs. 0 when unknown. */
		virtual float GetLocalTexelWorldSize() const = 0;

		/**
		 * Sets the bit of every tile that has a reachable texel inside any of the local space spheres, and may set a few near them.
		 * InOutTiles has one bit per tile of the texture, x + y * tiles per row, with tiles of GAtlasTileSize texels.
		 */
		virtual void FindTiles(TConstArrayView<FSphere3f> InLocalSpheres, TBitArray<>& InOutTiles) const = 0;

		/** Sets OutTiles to the tiles that have a reachable texel, with the same layout as FindTiles. */
		virtual void GetCoveredTiles(TBitArray<>& OutTiles) const = 0;

		/** Memory held, in bytes, on the GPU and for culling on the CPU. The session budget counts both. */
		virtual uint64 GetMemorySize() const = 0;
	};
}
