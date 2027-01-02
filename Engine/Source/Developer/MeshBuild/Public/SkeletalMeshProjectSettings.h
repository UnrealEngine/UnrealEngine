// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#if WITH_EDITOR

#include "UObject/NameTypes.h"

#define UE_API MESHBUILD_API

class ITargetPlatform;
struct FPerPlatformBool;
struct FPerPlatformInt;

/**
 * The project's renderer settings that only the build and cook of skinned meshes read.
 *
 * The owner of the settings (Engine, or a cooker that reads the config itself) supplies a function that gets them. It is called for
 * every read, so edits are seen at once. Platforms are named as in the config, like ITargetPlatform::IniPlatformName.
 */
class FSkeletalMeshProjectSettings
{
public:
	/** The maximum number of bones in a section when the project doesn't set one. */
	static constexpr int32 DefaultMaxSkinBones = 65536;

	/** The owner's values. */
	struct FValues
	{
		const FPerPlatformInt& DefaultBoneInfluenceLimit;
		const FPerPlatformInt& MaxSkinBones;
		const FPerPlatformBool& bStreamLODs;
		const FPerPlatformBool& bDiscardOptionalLODs;
	};

	/** Gets the project's settings. Called from any thread. */
	using FGetProjectSettings = FValues (*)();

	/** Called by the owner of the project settings before any mesh is built, and with null when the settings go away. */
	static UE_API void SetProjectSettings(FGetProjectSettings InGetter);

	/**
	 * @param AssetLimit the limit the mesh sets, or 0 or less when it leaves the choice to the project
	 * @param TargetPlatform the platform the mesh is built for, or null for the running one
	 * @return how many bones may influence a vertex, which is MAX_TOTAL_INFLUENCES when neither the mesh nor the project sets a limit
	 */
	static UE_API int32 GetBoneInfluenceLimit(int32 AssetLimit, const ITargetPlatform* TargetPlatform = nullptr);

	/** @return the project's maximum number of bones in a section. Only derived data keys contain it: no section is split by it. */
	static UE_API int32 GetMaxSkinBonesForKey(FName IniPlatformName);

	/**
	 * @return the project's bone influence limit as it is in the config, where 0 means no limit, for derived data keys. Builds get
	 * the limit of a mesh from GetBoneInfluenceLimit.
	 */
	static UE_API int32 GetDefaultBoneInfluenceLimitForKey(FName IniPlatformName);

	/** @return whether a mesh that doesn't override the setting streams its LODs on the platform */
	static UE_API bool StreamsLODs(FName IniPlatformName);

	/** @return whether the cook for the platform leaves out the optional LODs of a mesh that doesn't override the setting */
	static UE_API bool DiscardsOptionalLODs(FName IniPlatformName);

private:
	static bool HasProjectSettings();

	static FGetProjectSettings ProjectSettingsGetter;
};

#undef UE_API

#endif // WITH_EDITOR
