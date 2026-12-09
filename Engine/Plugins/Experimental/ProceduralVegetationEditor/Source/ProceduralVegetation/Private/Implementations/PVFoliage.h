// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "DataTypes/PVFoliageInfo.h"
#include "DataTypes/PVLODData.h"

#include "Helpers/PVDistributionHelper.h"
#include "Helpers/PVHormoneDistributionHelper.h"
#include "Helpers/PVParametricDistributionHelper.h"

struct FPVDistributionConditionParams;

using namespace PV::ParametricDistributionHelper;
using namespace PV::HormoneDistributionHelper;

struct FPVFoliage
{
	static void DistributeFoliageWithHormoneBasedSettings(
		FManagedArrayCollection& OutCollection,
		const FManagedArrayCollection& FoliageCollection,
		const FHormoneSettings::FDistributionSettings& DistributionSettings,
		const FHormoneSettings::FScaleSettings& ScaleSettings,
		const FHormoneSettings::FAxilSettings& AxilSettings,
		const FHormoneSettings::FPhyllotaxySettings& PhyllotaxySettings,
		const FPVDistributionVectorParams& VectorSettings,
		const FPVDistributionConditionParams& DistributionConditions,
		const int32 RandomSeed,
		float ChainMaskDistance,
		float TrunkOffset,
		int32 InFirstInstanceID
	);

	static void DistributeFoliageWithParametricSettings(
		FManagedArrayCollection& OutCollection,
		const FManagedArrayCollection& FoliageCollection,
		const FParametricSettings::FSpacingSettings& SpacingSettings,
		const FParametricSettings::FPhyllotaxySettings& PhyllotaxySettings,
		const FParametricSettings::FAngleSettings& AngleSettings,
		const FParametricSettings::FScaleSettings& ScaleSettings,
		const FPVDistributionVectorParams& VectorSettings,
		const FPVDistributionConditionParams& DistributionConditions,
		const int32 RandomSeed,
		float ChainMaskDistance,
		float TrunkOffset,
		int32 InFirstInstanceID
	);

	static int32 GetChainNextInstanceID(TConstArrayView<FPVLODData> InLODs);

	/**
	 * Builds the arc table for one level of detail. The table lists, per branch, the skeleton points that branch
	 * runs through in root-to-tip order. That is the line foliage sits on and is re-projected along.
	 *
	 * A coarser level of detail meshes fewer of those points, so its lines are shorter. Which points it meshed
	 * comes from InLOD.MeshedPoints. A LOD that has not been meshed yet has no mask, so every point is used.
	 *
	 * @param InLOD The level of detail to describe. Its skeleton must be valid.
	 * @param OutArcs Receives the table.
	 */
	static void BuildLODArcTable(const FPVLODData& InLOD, PV::DistributionHelper::FBranchArcTable& OutArcs);

	/**
	 * Copies one level of detail's foliage onto a coarser one, moving each pivot onto the polylines the coarser
	 * level of detail meshes. Only pivots move, so orientation, scale and instance id are unchanged.
	 * @param InSourceLOD The level of detail foliage was distributed on.
	 * @param InOutTargetLOD The level of detail to fill. Must not share a skeleton with InSourceLOD.
	 * @param InPalette The palette the distributor ran with, added to the target.
	 * @param InTargetLODIndex The target's index in the chain, named by the warning.
	 * @param InSourceArcs The source's arc table, or null to build one.
	 * @return How the copied instances resolved.
	 */
	static PV::DistributionHelper::FReprojectionStats ProjectFoliageToLOD(
		const FPVLODData& InSourceLOD,
		FPVLODData& InOutTargetLOD,
		const TArray<FPVFoliageInfo>& InPalette,
		int32 InTargetLODIndex,
		const PV::DistributionHelper::FBranchArcTable* InSourceArcs = nullptr
	);
};
