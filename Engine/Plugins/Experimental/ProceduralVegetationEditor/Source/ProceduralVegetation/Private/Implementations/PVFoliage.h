// Copyright Epic Games, Inc. All Rights Reserved.
 
#pragma once
 
#include "CoreMinimal.h"
#include "GeometryCollection/ManagedArrayCollection.h"

struct FPVFoliageDistributionConditions;
enum class EPhyllotaxyFormation : uint8;
enum class EPhyllotaxyType : uint8;
struct FPVFloatRamp;
 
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

 
struct FMiscSettings
{
	const int32 RandomSeed;
};

 
struct FPVFoliage
{
	static void DistributeFoliage(FManagedArrayCollection& OutCollection, const FManagedArrayCollection& SourceCollection, const FManagedArrayCollection& FoliageCollection,  
	                              const FDistributionSettings& DistributionSettings, const FScaleSettings& ScaleSettings,
	                              const FVectorSettings& VectorSettings, const FPhyllotaxySettings& PhyllotaxySettings,
	                              const FMiscSettings& MiscSettings, const FPVFoliageDistributionConditions& DistributionConditions);
};