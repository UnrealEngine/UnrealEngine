// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Math/Box.h"
#include "Math/IntPoint.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "MeshPaintPositionSource.h"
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
	 * It depends only on the geometry, the UV channel and the texture size, so every component that uses the same mesh shares it.
	 *
	 * The bake is a CPU rasterization with the rules of the CPU texture backend: texel centers inside a triangle, the first
	 * triangle wins, then a gutter whose texels take the closest point of the triangle they are next to.
	 * Known limitation: a texel holds one position. When a UV layout maps several surface points to one texel, paint only
	 * reaches the texel through the first of them.
	 */
	class FMeshPaintUVAtlas final : public IMeshPaintPositionSource
	{
	public:
		/** Blocks until the textures exist. Returns null if the geometry is empty or invalid. Game thread only. */
		static TSharedPtr<FMeshPaintUVAtlas> Bake(FUVAtlasGeometry const& InGeometry, const FIntPoint InSize);

		//~ Begin IMeshPaintPositionSource Interface.
		virtual FIntPoint GetSize() const override;
		virtual int32 GetNumCandidates() const override;
		virtual FRHITexture* GetPositionTexture() const override;
		virtual FRHITexture* GetNormalTexture() const override;
		virtual FBox3f GetLocalBounds() const override;
		virtual void FindTiles(TConstArrayView<FSphere3f> InLocalSpheres, TArray<int32>& InOutTiles) const override;
		virtual uint64 GetMemorySize() const override;
		//~ End IMeshPaintPositionSource Interface.

	private:
		FIntPoint Size = FIntPoint::ZeroValue;
		FIntPoint NumTiles = FIntPoint::ZeroValue;
		FBox3f LocalBounds = FBox3f(ForceInit);
		/** Local space box of the reachable texels of each tile. Invalid for a tile without any. */
		TArray<FBox3f> TileBounds;
		FTextureRHIRef PositionTexture;
		FTextureRHIRef NormalTexture;
	};
}
