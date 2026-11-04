// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Math/IntPoint.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "UObject/NameTypes.h"

class UPCGComputeKernel;
class UPCGDataBinding;

namespace UE::MeshPartition::PCGMeshTerrainSampler
{
	/** Texels per side of a sampling tile. Section resolutions are rounded up to a multiple of this. */
	constexpr int32 TileSize = 8;

	/** Baked local positions, padded by one texel, with the unpadded coverage in alpha. */
	inline const FName PositionsPinLabel = TEXT("Positions");

	/** X and Y of each tile with covered texels inside the generation bounds. Sized for every tile, only the first NumTiles pairs are written, in no particular order. */
	inline const FName TileCoordsPinLabel = TEXT("TileCoords");

	/** Values per tile in TileCoords: the tile's X, then its Y. */
	constexpr int32 TileCoordsStride = 2;

	/** Number of tiles written to TileCoords. The only analysis result read back to the CPU, since it sizes the sampler output. */
	inline const FName NumTilesPinLabel = TEXT("NumTiles");

	/** CPU-side description of how a section is baked and sampled, derived only from the section actor, kernel params and generation bounds. */
	struct FSectionLayout
	{
		/** Maps baked positions to world space. Includes PositionOffset, so it differs from the section actor transform. */
		FMatrix44f LocalToWorld = FMatrix44f::Identity;
		/** Section-local position subtracted from every baked position. */
		FVector3f PositionOffset = FVector3f::ZeroVector;
		FIntPoint Resolution = FIntPoint::ZeroValue;
		float PointsPerTile = 0.0f;
		uint32 CandidatesPerTile = 0;
		uint32 SectionSeed = 0;
		/** World-space tolerance applied to the generation bounds when selecting tiles. */
		float MaskTolerance = 0.0f;
		/** Bake positions as 32-bit floats rather than 16-bit. */
		bool bFullPrecisionPositions = false;

		FIntPoint GetNumTiles() const { return Resolution / TileSize; }
	};

	/** Computes the bake and sampling layout for the section on the kernel's default input pin, or an unset optional if it cannot be sampled. With bLogErrors, reasons are logged on the kernel's node, which requires the game thread. */
	TOptional<FSectionLayout> ComputeSectionLayout(const UPCGDataBinding* InBinding, const UPCGComputeKernel* InKernel, bool bLogErrors);
}
