// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkeletalMeshProjectSettings.h"

#if WITH_EDITOR

#include "GPUSkinPublicDefs.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "RenderAssetsLogs.h"
#include "UObject/PerPlatformProperties.h"

// Only derived data keys contain the values of these two variables. Neither limits what a mesh can have.
static int32 GCVarMaxGPUSkinBones = FSkeletalMeshProjectSettings::DefaultMaxSkinBones;
static FAutoConsoleVariableRef CVarMaxGPUSkinBones(
	TEXT("Compat.MAX_GPUSKIN_BONES"),
	GCVarMaxGPUSkinBones,
	TEXT("Deprecated. Preserved for DDC key backward compatibility only."),
	ECVF_ReadOnly);

static int32 GCVarSupport16BitBoneIndex = 0;
static FAutoConsoleVariableRef CVarSupport16BitBoneIndex(
	TEXT("r.GPUSkin.Support16BitBoneIndex"),
	GCVarSupport16BitBoneIndex,
	TEXT("Deprecated. All platforms now support 16-bit bone indices. Preserved for DDC key backward compatibility only."),
	ECVF_ReadOnly);

FSkeletalMeshProjectSettings::FGetProjectSettings FSkeletalMeshProjectSettings::ProjectSettingsGetter = nullptr;

void FSkeletalMeshProjectSettings::SetProjectSettings(FGetProjectSettings InGetter)
{
	ProjectSettingsGetter = InGetter;
}

int32 FSkeletalMeshProjectSettings::GetBoneInfluenceLimit(int32 AssetLimit, const ITargetPlatform* TargetPlatform)
{
	if (AssetLimit > 0)
	{
		return AssetLimit;
	}

	int32 ProjectLimit = 0;
	if (HasProjectSettings())
	{
		if (!TargetPlatform)
		{
			TargetPlatform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
		}
		const FPerPlatformInt& Setting = ProjectSettingsGetter().DefaultBoneInfluenceLimit;
		ProjectLimit = TargetPlatform ? Setting.GetValueForPlatform(*TargetPlatform->IniPlatformName()) : Setting.GetValue();
	}
	return ProjectLimit > 0 ? ProjectLimit : MAX_TOTAL_INFLUENCES;
}

int32 FSkeletalMeshProjectSettings::GetMaxSkinBonesForKey(FName IniPlatformName)
{
	int32 MaxSkinBones = HasProjectSettings() ? ProjectSettingsGetter().MaxSkinBones.GetValueForPlatform(IniPlatformName) : DefaultMaxSkinBones;

	if (GCVarMaxGPUSkinBones != DefaultMaxSkinBones)
	{
		UE_CALL_ONCE([]
		{
			UE_LOGF(LogSkeletalMesh, Display, "The Engine config variable [SystemSettings] Compat.MAX_GPUSKIN_BONES (%d) is deprecated, please remove the variable from any engine .ini file. Instead use the per platform project settings - Engine - Rendering - Skinning - Maximum bones per sections. Until the variable is remove we will clamp the per platform value",
				GCVarMaxGPUSkinBones);
		});
		MaxSkinBones = FMath::Min(MaxSkinBones, GCVarMaxGPUSkinBones);
	}

	MaxSkinBones = FMath::Max(MaxSkinBones, MAX_TOTAL_INFLUENCES);

	// Without the variable, the limit is what an 8-bit bone index can address
	return GCVarSupport16BitBoneIndex > 0 ? MaxSkinBones : FMath::Min(MaxSkinBones, 256);
}

int32 FSkeletalMeshProjectSettings::GetDefaultBoneInfluenceLimitForKey(FName IniPlatformName)
{
	return HasProjectSettings() ? ProjectSettingsGetter().DefaultBoneInfluenceLimit.GetValueForPlatform(IniPlatformName) : 0;
}

bool FSkeletalMeshProjectSettings::StreamsLODs(FName IniPlatformName)
{
	return HasProjectSettings() && ProjectSettingsGetter().bStreamLODs.GetValueForPlatform(IniPlatformName);
}

bool FSkeletalMeshProjectSettings::DiscardsOptionalLODs(FName IniPlatformName)
{
	return HasProjectSettings() && ProjectSettingsGetter().bDiscardOptionalLODs.GetValueForPlatform(IniPlatformName);
}

bool FSkeletalMeshProjectSettings::HasProjectSettings()
{
	// An error rather than silent defaults: a cook would otherwise build and cache meshes with the wrong settings.
	UE_CLOGF(!ProjectSettingsGetter, LogSkeletalMesh, Error,
		"The project's skeletal mesh build settings were read in a process that never supplied them, so the defaults are used.");
	return ProjectSettingsGetter != nullptr;
}

#endif // WITH_EDITOR
