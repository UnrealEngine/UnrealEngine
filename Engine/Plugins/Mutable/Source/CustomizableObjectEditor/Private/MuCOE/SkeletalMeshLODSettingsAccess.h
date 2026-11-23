// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/SkeletalMeshLODSettings.h"
#include "Misc/AssertionMacros.h"
#include "PerQualityLevelProperties.h"
#include "UObject/Class.h"
#include "UObject/PerPlatformProperties.h"
#include "UObject/UnrealType.h"


namespace SkeletalMeshLODSettingsAccess
{
	inline FPerPlatformInt& MinLod(USkeletalMeshLODSettings& Settings)
	{
		const FProperty* Property = Settings.GetClass()->FindPropertyByName(TEXT("MinLod"));
		check(Property);

		return *Property->ContainerPtrToValuePtr<FPerPlatformInt>(&Settings);
	}


	inline FPerQualityLevelInt& MinQualityLevelLod(USkeletalMeshLODSettings& Settings)
	{
		const FProperty* Property = Settings.GetClass()->FindPropertyByName(TEXT("MinQualityLevelLod"));
		check(Property);

		return *Property->ContainerPtrToValuePtr<FPerQualityLevelInt>(&Settings);
	}


	inline bool& OverrideLODStreamingSettings(USkeletalMeshLODSettings& Settings)
	{
		const FProperty* Property = Settings.GetClass()->FindPropertyByName(TEXT("bOverrideLODStreamingSettings"));
		check(Property);

		return *Property->ContainerPtrToValuePtr<bool>(&Settings);
	}


	inline FPerPlatformBool& SupportLODStreaming(USkeletalMeshLODSettings& Settings)
	{
		const FProperty* Property = Settings.GetClass()->FindPropertyByName(TEXT("bSupportLODStreaming"));
		check(Property);

		return *Property->ContainerPtrToValuePtr<FPerPlatformBool>(&Settings);
	}


	inline FPerPlatformInt& MaxNumStreamedLODs(USkeletalMeshLODSettings& Settings)
	{
		const FProperty* Property = Settings.GetClass()->FindPropertyByName(TEXT("MaxNumStreamedLODs"));
		check(Property);

		return *Property->ContainerPtrToValuePtr<FPerPlatformInt>(&Settings);
	}
}
