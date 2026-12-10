// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Containers/Array.h"
#include "HairStrandsDatas.h"
#include "Math/Vector2D.h"

#define UE_API HAIRSTRANDSCORE_API

class UGroomAsset;
class UGroomBindingAsset;

namespace UE::Groom::Test
{
	/** Raw words of one group's bulk containers. */
	struct FGroomGoldenBulkWords
	{
		TArray<uint32> Curves;
		TArray<uint32> PointToCurve;
		TArray<uint32> CurveMapping;
		TArray<uint32> PointMapping;
		TArray<uint32> Positions;
		TArray<uint32> TranscodedPositions;
		TArray<uint32> CurveAttributes;
		TArray<uint32> PointAttributes;
		TArray<uint32> GuidePositions;
		TArray<uint32> GuideCurves;
		TArray<uint32> GuidePointToCurve;
		TArray<uint32> GuideCurveMapping;
		TArray<uint32> GuidePointMapping;
		TArray<uint32> GuideCurveAttributes;
		TArray<uint32> GuidePointAttributes;
		TArray<uint32> CurveInterpolation;
		TArray<uint32> PointInterpolation;
		TArray<uint32> PackedClusterInfos;
		TArray<uint32> CurveToClusterIds;
		TArray<uint32> PointLODs;
	};

	/** One groom group built in memory with the asset's settings, bypassing the DDC. */
	struct FGroomGoldenGroupData
	{
		FHairStrandsDatas Strands;
		FHairStrandsDatas Guides;
		FHairStrandsInterpolationDatas Interpolation;
		FHairStrandsBulkData::FHeader StrandsHeader;
		FHairStrandsBulkData::FHeader GuidesHeader;
		FHairStrandsInterpolationBulkData::FHeader InterpolationHeader;
		FHairStrandsClusterBulkData::FHeader ClusterHeader;
		FGroomGoldenBulkWords Bulk;
	};

	/**
	 * Mirrors BuildHairGroup_Strands (GroomAsset.cpp) except interpolation data is always built.
	 * Not covered: render curve resource data (r.HairStrands.RenderCurve), cards, meshes.
	 */
	UE_API bool BuildGroomGoldenData(const UGroomAsset* Groom, int32 GroupIndex, FGroomGoldenGroupData& Out);

	/**
	 * Loads (from DDC if needed) and copies the asset's own bulk words. Interpolation words only when the asset builds them.
	 * The groom must not be streaming for rendering meanwhile: the load reuses its bulk containers' streaming state.
	 */
	UE_API bool LoadAssetBulkWords(UGroomAsset* Groom, int32 GroupIndex, FGroomGoldenBulkWords& Out, FString& OutError);

	/** Per mesh LOD root data of one group, built in memory on the running platform, bypassing the DDC. */
	struct FGroomBindingGoldenData
	{
		TArray<FHairStrandsRootData> RenRoots;
		TArray<FHairStrandsRootData> SimRoots;
		TArray<FHairStrandsRootBulkData::FHeader> RenHeaders;
		TArray<FHairStrandsRootBulkData::FHeader> SimHeaders;
	};

	UE_API bool BuildBindingGoldenData(UGroomBindingAsset* Binding, int32 GroupIndex, FGroomBindingGoldenData& Out);

	UE_API FVector2f UnpackRootBarycentrics(uint32 Packed);
}

#undef UE_API

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
