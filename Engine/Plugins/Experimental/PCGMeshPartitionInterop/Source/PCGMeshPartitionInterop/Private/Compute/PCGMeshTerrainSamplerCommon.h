// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Math/IntPoint.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"
#include "UObject/NameTypes.h"

class UPCGComputeKernel;
class UPCGDataBinding;
struct FShaderFunctionDefinition;

namespace UE::MeshPartition::PCGMeshTerrainSampler
{
	/** Texels per side of a sampling tile. Section resolutions are rounded up to a multiple of this. */
	constexpr int32 TileSize = 8;

	/** Baked local positions with the chart coverage in alpha. Uncovered texels are not padded, the sampler pads while filtering. One array slice per sampled section. */
	inline const FName PositionsPinLabel = TEXT("Positions");

	/** X and Y of each tile with covered texels inside the generation bounds. Each section owns a region sized for all of its tiles, starting at its tile offset. Only the first NumTiles[Section] pairs of a region are written, in no particular order. */
	inline const FName TileCoordsPinLabel = TEXT("TileCoords");

	/** Values per tile in TileCoords: the tile's X, then its Y. */
	constexpr int32 TileCoordsStride = 2;

	/** Number of tiles written to each section's region of TileCoords. The only analysis result read back to the CPU, since it sizes the sampler output. */
	inline const FName NumTilesPinLabel = TEXT("NumTiles");

	/**
	 * uint32 values per section in the packed section layouts read by both kernels.
	 *
	 * Value   Field
	 * 0-15    LocalToWorld by rows, floats
	 * 16-17   Resolution
	 * 18      TileOffset
	 * 19      MaskTolerance, float
	 * 20      PointsPerTile, float
	 * 21      MaxPointsPerTile
	 * 22      SectionSeed
	 * 23      Unused
	 */
	constexpr uint32 PackedSectionLayoutStride = 24;

	/** CPU-side description of how a section is baked and sampled, derived only from the section actor, kernel params and generation bounds. */
	struct FSectionLayout
	{
		/** Maps baked positions to world space. Includes PositionOffset, so it differs from the section actor transform. */
		FMatrix44f LocalToWorld = FMatrix44f::Identity;
		/** Section-local position subtracted from every baked position. */
		FVector3f PositionOffset = FVector3f::ZeroVector;
		FIntPoint Resolution = FIntPoint::ZeroValue;
		float PointsPerTile = 0.0f;
		/** PointsPerTile rounded up, the number of output points allocated to each selected tile. */
		uint32 MaxPointsPerTile = 0;
		uint32 SectionSeed = 0;
		/** World-space tolerance applied to the generation bounds when selecting tiles. */
		float MaskTolerance = 0.0f;
		/** Index of the section in the kernel's input data collection. */
		int32 InputDataIndex = INDEX_NONE;
		/** Number of tiles of the sections before this one, which places the section's region in TileCoords and its threads in the analysis dispatch. */
		uint32 TileOffset = 0;

		FIntPoint GetNumTiles() const { return Resolution / TileSize; }
	};

	/** Layout of every section sampled in one execution. Each section is baked into its own slice of a shared positions array, in the low corner of the slice. */
	struct FSamplerLayout
	{
		TArray<FSectionLayout> Sections;
		/** Resolution of every slice of the positions array, large enough for the largest section. */
		FIntPoint SliceResolution = FIntPoint::ZeroValue;
		/** Tiles of all sections. */
		uint32 NumTiles = 0;
		/** Bake positions as 32-bit floats rather than 16-bit. */
		bool bFullPrecisionPositions = false;

		bool IsEmpty() const { return Sections.IsEmpty(); }
	};

	/** A section whose points are part of the sampler output. */
	struct FSampledSection
	{
		/** Index into FSamplerLayout::Sections. */
		int32 SectionIndex = INDEX_NONE;
		/** Points allocated to the section in the sampler output, before any are removed. */
		int32 NumPoints = 0;
	};

	/** Gathers sections that produce points, given the tile counts read back from the analysis kernel. Returns false when the total point count exceeds the supported range. */
	bool GetSampledSections(const FSamplerLayout& InLayout, TConstArrayView<uint32> InNumTilesPerSection, TArray<FSampledSection>& OutSections);

	/** Computes the bake and sampling layout of the sections on the kernel's default input pin. Sections that cannot be sampled are left out. */
	FSamplerLayout ComputeSamplerLayout(const UPCGDataBinding* InBinding, const UPCGComputeKernel* InKernel, bool bLogErrors);

	/** Packs the fields of every section that the shaders read into uint32s. The fields and their order are listed at PackedSectionLayoutStride. */
	TArray<uint32> PackSectionLayouts(const FSamplerLayout& InLayout);

	/** Declares the per-section accessors shared by both kernels. */
	void GetSectionLayoutFunctions(const TCHAR* InPrefix, TArray<FShaderFunctionDefinition>& OutFunctions);

	/** HLSL for the accessors declared by GetSectionLayoutFunctions. */
	FString GetSectionLayoutHLSL(const TCHAR* InPrefix, const FString& InDataInterfaceName, const TCHAR* InBufferName);
}
