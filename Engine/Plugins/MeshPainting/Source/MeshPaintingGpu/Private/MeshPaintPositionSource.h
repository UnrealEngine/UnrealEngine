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

		/** RGB: position normalised to the local bounds. A: 0 for a texel no triangle reaches, 0.5 for a gutter texel, 1 for a texel inside a triangle. PF_A16B16G16R16. */
		virtual FRHITexture* GetPositionTexture() const = 0;

		/** Octahedral encoded face normal in local space. PF_R8G8. */
		virtual FRHITexture* GetNormalTexture() const = 0;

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
