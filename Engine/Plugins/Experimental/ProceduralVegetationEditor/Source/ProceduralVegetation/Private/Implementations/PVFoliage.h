// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PVParametricDistributionHelper.h"

struct FPVFoliageDistributionConditions;
enum class EPhyllotaxyFormation : uint8;
enum class EPhyllotaxyType : uint8;
struct FPVFloatRamp;

using namespace PV::ParametricDistributionHelper;

namespace PV::HormoneBasedSettings
{
	struct FDistributionSettings
	{
		const float EthyleneThreshold;
		const bool OverrideDistribution;
		const float InstanceSpacing;
		const FPVFloatRamp* InstanceSpacingRamp;
		const float InstanceSpacingRampEffect;
		const int32 MaxPerBranch;
	};

	struct FScaleSettings
	{
		const float BaseScale;
		const float BranchScaleImpact;
		const float MinScale;
		const float MaxScale;
		const float RandomScaleMin;
		const float RandomScaleMax;
		const FPVFloatRamp* ScaleRamp;
	};

	struct FVectorSettings
	{
		const bool OverrideAxilAngle;
		const float AxilAngle;
		const FPVFloatRamp* AxilAngleRamp;
		const float AxilAngleRampUpperValue;
		const float AxilAngleRampEffect;
	};

	struct FPhyllotaxySettings
	{
		const bool OverridePhyllotaxy;
		const EPhyllotaxyType PhyllotaxyType;
		const EPhyllotaxyFormation PhyllotaxyFormation;
		const int32 MinimumNodeBuds;
		const int32 MaximumNodeBuds;
		const float PhyllotaxyAdditionalAngle;
	};
}

struct FPVFoliage
{
	static void DistributeFoliageWithHormoneBasedSettings(
		FManagedArrayCollection& OutCollection,
		const FManagedArrayCollection& FoliageCollection,
		const PV::HormoneBasedSettings::FDistributionSettings& DistributionSettings,
		const PV::HormoneBasedSettings::FScaleSettings& ScaleSettings,
		const PV::HormoneBasedSettings::FVectorSettings& VectorSettings,
		const PV::HormoneBasedSettings::FPhyllotaxySettings& PhyllotaxySettings,
		const int32 RandomSeed,
		const FPVFoliageDistributionConditions& DistributionConditions);

	static void DistributeFoliageWithParametricSettings(
		FManagedArrayCollection& OutCollection,
		const FManagedArrayCollection& FoliageCollection,
		const FParametricSettings::FSpacingSettings& SpacingSettings,
		const FParametricSettings::FAngleSettings& AngleSettings,
		const FParametricSettings::FScaleSettings& ScaleSettings,
		const int32 RandomSeed,
		const FPVFoliageDistributionConditions& DistributionConditions);
};
