// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Engine/SkeletalMeshMinLODSettings.h"

#include "HAL/IConsoleManager.h"

namespace UE::SkeletalMesh
{

static int32 GMinLodQualityLevel = -1;
static FAutoConsoleVariableRef CVarSkeletalMeshMinLodQualityLevel(
	FSkeletalMeshMinLODSettings::MinLodQualityLevelCVarName,
	GMinLodQualityLevel,
	TEXT("The quality level for the Min stripping LOD. \n"),
	ECVF_Scalability);

UE::RenderAssets::FMinLODPerQualityLevelSetting FSkeletalMeshMinLODSettings::PerQualityLevelSetting;

bool FSkeletalMeshMinLODSettings::UsePerQualityLevel()
{
	return PerQualityLevelSetting.IsEnabled();
}

void FSkeletalMeshMinLODSettings::SetPerQualityLevelSetting(const bool* InSetting)
{
	PerQualityLevelSetting.Set(InSetting);
}

void FSkeletalMeshMinLODSettings::ClearPerQualityLevelSetting(const bool* InSetting)
{
	PerQualityLevelSetting.Clear(InSetting);
}

int32 FSkeletalMeshMinLODSettings::GetMinLodQualityLevel()
{
	return GMinLodQualityLevel;
}

} // namespace UE::SkeletalMesh
