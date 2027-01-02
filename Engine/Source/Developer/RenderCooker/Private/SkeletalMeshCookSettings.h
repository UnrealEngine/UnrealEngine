// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if !WITH_ENGINE && WITH_EDITOR

#include "Containers/UnrealString.h"
#include "SkeletalMeshProjectSettings.h"
#include "UObject/PerPlatformProperties.h"

#define UE_API RENDERCOOKER_API

namespace UE::Cook
{

/**
 * The project settings that skeletal meshes read while they load, build and cook, for a process without the Engine classes that
 * own them. A setting the config leaves out has the default of its class.
 */
struct FSkeletalMeshCookSettings
{
	// Of URendererSettings
	FPerPlatformInt DefaultBoneInfluenceLimit = 0;
	FPerPlatformInt MaxSkinBones = FSkeletalMeshProjectSettings::DefaultMaxSkinBones;
	FPerPlatformBool bStreamSkeletalMeshLODs = false;
	FPerPlatformBool bDiscardSkeletalMeshOptionalLODs = false;

	// Of UEngine
	bool bMinLODPerQualityLevels = false;

	/** Reads the settings from a loaded engine config. A value that can't be read logs an error and keeps its default. Exported for the tests. */
	UE_API void Read(const FString& EngineIni);
};

} // namespace UE::Cook

#undef UE_API

#endif // !WITH_ENGINE && WITH_EDITOR
