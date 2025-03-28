// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Misc/NotNull.h"
#include "UObject/SoftObjectPtr.h"

/**
 * Parameters to configure MetaHuman Character build.
 */
struct METAHUMANCHARACTEREDITOR_API FMetaHumanCharacterEditorBuildParameters
{
	/**
	 * Absolute location where the built assets will end up in. If empty, build will create
	 * assets at relative location from the character asset. Note that in both cases this
	 * will append <CharacterName> to the final directory.
	 */
	FString AbsoluteBuildPath;

	/**
	 * If true, AbsoluteBuildPath will be interpreted as a path to a .uefnproject file
	 */
	bool bBuildForUEFN = false;

	/**
	 * Specifies the pipeline override to use to build the character.
	 *
	 * If none, build will fallback on using the pipeline defined on the MetaHumanCharacter,
	 * otherwise it will try to use the given pipeline class.
	 */
	TSoftClassPtr<class UMetaHumanCollectionPipeline> PipelineOverride;
};

struct FMetaHumanCharacterEditorBuild
{

	/**
	 * For a given MetaHumanCharacter assembles the MetaHuman Blueprint along with other
	 * MetaHuman assets (palette and instance).
	 * @param InMetaHumanCharacter Character that we want to build
	 * @param InParams Parameters that control the build process
	 */
	METAHUMANCHARACTEREDITOR_API static void BuildMetaHumanCharacter(
		TNotNull<class UMetaHumanCharacter*> InMetaHumanCharacter,
		const FMetaHumanCharacterEditorBuildParameters& InParams = {});

	/**
	 * Remove LODs from a Skeletal Mesh and DNA if one is attached
	 *
	 * @param InLODsToKeep Which LODs to keep in the mesh. If InLODsToKeep is empty, any of the LOD indices in is invalid or if there are more values
	 *					   than the number of LODs in the skeletal mesh, this function does nothing.
	 */
	METAHUMANCHARACTEREDITOR_API static void StripLODsFromMesh(TNotNull<class USkeletalMesh*> InSkeletalMesh, const TArray<int32>& InLODsToKeep);

	/**
	 * Downsize a texture it is larger than the target resolution
	 */
	METAHUMANCHARACTEREDITOR_API static void DownsizeTexture(TNotNull<class UTexture*> InTexture, int32 InTargetResolution, TNotNull<const ITargetPlatform*> InTargetPlatform);

	/**
	 * Merges body and face skeletal meshes. Resulting mesh will have only joints from the
	 * body and skin weights from the face will be transfered to the body joints.
	 */
	METAHUMANCHARACTEREDITOR_API static USkeletalMesh* MergeHeadAndBody(
		TNotNull<class USkeletalMesh*> InFaceMesh,
		TNotNull<class USkeletalMesh*> InBodyMesh,
		UObject* InOuter);
};
