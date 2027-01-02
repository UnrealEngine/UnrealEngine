// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Engine/MinLODPerQualityLevelSetting.h"

#define UE_API RENDERASSETS_API

namespace UE::SkeletalMesh
{

/**
 * The project's choice between per-platform and per-quality-level MinLOD for skeletal meshes: the engine's
 * UseSkeletalMeshMinLODPerQualityLevels config setting. A cooked game reads it when it picks a mesh's MinLOD.
 */
class FSkeletalMeshMinLODSettings
{
public:
	/** True when the engine exists and its UseSkeletalMeshMinLODPerQualityLevels is set; false before the engine is created and after it is destroyed. */
	static UE_API bool UsePerQualityLevel();

	/** Called by the engine with its UseSkeletalMeshMinLODPerQualityLevels property when its properties are initialized. */
	static UE_API void SetPerQualityLevelSetting(const bool* InSetting);

	/** Called by the engine with the same property when it is destroyed: unsets the setting if it is still that property. */
	static UE_API void ClearPerQualityLevelSetting(const bool* InSetting);

	/** r.SkeletalMesh.MinLodQualityLevel: the quality level whose MinLOD a per-quality-level mesh uses, -1 until the scalability settings set it. */
	static UE_API int32 GetMinLodQualityLevel();

	/** The name of the console variable GetMinLodQualityLevel reads. The engine binds its change callback, which recreates the components' render state. */
	static constexpr const TCHAR* MinLodQualityLevelCVarName = TEXT("r.SkeletalMesh.MinLodQualityLevel");

	/** The scalability section that sets MinLodQualityLevelCVarName, which the cook reads for the target platform. */
	static constexpr const TCHAR* MinLodQualityLevelScalabilitySection = TEXT("ViewDistanceQuality");

private:
	static UE::RenderAssets::FMinLODPerQualityLevelSetting PerQualityLevelSetting;
};

} // namespace UE::SkeletalMesh

#undef UE_API
