// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BoxTypes.h"
#include "Containers/Array.h"
#include "IndexTypes.h"
#include "Math/UnrealMathSSE.h"
#include "Math/Vector2D.h"
#include "VectorTypes.h"

template <typename FuncType> class TFunctionRef;

namespace UE
{
namespace Geometry
{

/**
 * FUVPacker implements various strategies for packing UV islands in a
 * generic mesh class.  The UV islands must already be identified, this
 * class simply scales/rotates/translates the islands to fit.
 */
class FUVPacker
{
public:

	// abstract interface to apply UV packer a mesh
	struct IUVMeshView
	{
		virtual ~IUVMeshView() = default;
		virtual FIndex3i GetTriangle(int32 TID) const = 0;
		virtual FIndex3i GetUVTriangle(int32 TID) const = 0;
		virtual FVector3d GetVertex(int32 VID) const = 0;
		virtual FVector2f GetUV(int32 EID) const = 0;
		virtual void SetUV(int32 EID, FVector2f UV) = 0;
	};
	

	/** Resolution of the target texture. This is used to convert pixel gutter/border thickness to UV space */
	int32 TextureResolution = 512;

	/**
	 * Thickness of gutter/border in pixel dimensions.
	 * In StandardPack, inter-island clearance lands between 1x and 2x this value depending on pixel quantization. Values are clamped to at least half a texel and to a feasible fraction of TextureResolution
	 */
	float GutterSize = 1.0;

	/**
	 * If true, StandardPack also enforces at least GutterSize between islands and the border of the unit
	 * square (by default islands can sit half a texel from the border). Ignored under bPreserveScale.
	 */
	bool bApplyGutterToAtlasBorder = false;

	/** If true, original island scale is maintained during any packing process. */
	bool bPreserveScale = false;

	/** If true, original island rotation is maintained during any packing process. Automatically prevents bAllowFlips from applying, if set. */
	bool bPreserveRotation = false;

	/** If true, islands can be flipped in addition to rotate/translate/scale */
	bool bAllowFlips = false;

	/** Attempt to rescale islands to match texel-to-world-space ratio across islands, based on ratio of World- and UV-space edge lengths */
	bool bScaleIslandsByWorldSpaceTexelRatio = false;

	/**
	 * Standard UE UV layout, similar to that used for Lightmap UVs.
	 * All UV islands are packed into standard positive-unit-square.
	 * Island border thickness is controlled by GutterSize.
	 */
	GEOMETRYCORE_API bool StandardPack(IUVMeshView* Mesh, int NumIslands, TFunctionRef<void(int, TArray<int32>&)> CopyIsland);

	/** @return Largest GutterSize that StandardPack accepts at TextureResolution. StandardPack clamps larger values with a warning. */
	static GEOMETRYCORE_API float GetMaxStandardPackGutterSize(int32 TextureResolution);

	/**
	 * @return GutterSize in texels at the resolution StandardPack packs at, before the GetMaxStandardPackGutterSize clamp.
	 * With the border gutter, a TextureResolution outside the supported range rescales the gutter to keep its UV-space size.
	 */
	static GEOMETRYCORE_API float GetStandardPackGutterSize(int32 TextureResolution, float GutterSize, bool bApplyGutterToAtlasBorder);

	/// Version of StandardPack that takes an array of arrays instead of a TFunctionRef, for convenience
	bool StandardPack(IUVMeshView* Mesh, const TArray<TArray<int>>& UVIslands)
	{
		return StandardPack(Mesh, UVIslands.Num(), [&UVIslands](int Idx, TArray<int32>& IslandOut)
			{
				IslandOut = UVIslands[Idx];
			});
	}

	/**
	 * Uniformly scale all UV islands so that the largest fits in positive-unit-square,
	 * and translate each islands separately so that it's bbox-min is at the origin.
	 * So the islands are "stacked" and all fit in the unit box.
	 */
	GEOMETRYCORE_API bool StackPack(IUVMeshView* Mesh, int NumIslands, TFunctionRef<void(int, TArray<int32>&)> CopyIsland);

	/// Version of StackPack that takes an array of arrays instead of a TFunctionRef, for convenience
	bool StackPack(IUVMeshView* Mesh, const TArray<TArray<int>>& UVIslands)
	{
		return StackPack(Mesh, UVIslands.Num(), [&UVIslands](int Idx, TArray<int32>& IslandOut)
			{
				IslandOut = UVIslands[Idx];
			});
	}

protected:

	/**
	 * Compute common stats used by the packing algorithms to transform UV islands
	 */
	GEOMETRYCORE_API void GetIslandStats(IUVMeshView* Mesh, const TArray<int32>& Island, FAxisAlignedBox2d& IslandBoundsOut, double& IslandScaleFactorOut, double& UVAreaOut);

};


} // end namespace UE::Geometry
} // end namespace UE

