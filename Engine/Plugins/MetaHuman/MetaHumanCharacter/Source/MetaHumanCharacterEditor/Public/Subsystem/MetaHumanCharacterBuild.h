// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Misc/NotNull.h"
#include "UObject/SoftObjectPtr.h"

#include "MetaHumanCharacterBuild.generated.h"

/**
 * Parameters to configure MetaHuman Character build.
 */
USTRUCT()
struct METAHUMANCHARACTEREDITOR_API FMetaHumanCharacterEditorBuildParameters
{
	GENERATED_BODY()

	/**
	 * Absolute location where the built assets will end up in. If empty, build will unpack
	 * assets in respect to the options set by the palette.
	 */
	FString AbsoluteBuildPath;

	/**
	 * Optional string to be used instead of the character name for the final unpacking folder.
	 */
	FString NameOverride;

	/**
	 * Specifies the pipeline override to use to build the character.
	 *
	 * If none, build will fallback on using the pipeline defined on the MetaHumanCharacter,
	 * otherwise it will try to use the given pipeline class.
	 */
	UPROPERTY()
	TObjectPtr<class UMetaHumanCollectionPipeline> PipelineOverride;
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
		const FMetaHumanCharacterEditorBuildParameters& InParams);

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
	 * 
	 * Resulting mesh will be standalone asset.
	 */
	METAHUMANCHARACTEREDITOR_API static USkeletalMesh* MergeHeadAndBody_CreateAsset(
		TNotNull<class USkeletalMesh*> InFaceMesh,
		TNotNull<class USkeletalMesh*> InBodyMesh,
		const FString& InAssetPathAndName);

	/**
	 * Merges body and face skeletal meshes. Resulting mesh will have only joints from the
	 * body and skin weights from the face will be transfered to the body joints.
	 * 
	 * Resulting mesh will be transient object on the given outer.
	 */
	METAHUMANCHARACTEREDITOR_API static USkeletalMesh* MergeHeadAndBody_CreateTransient(
		TNotNull<USkeletalMesh*> InFaceMesh,
		TNotNull<USkeletalMesh*> InBodyMesh,
		UObject* InOuter);

	/**
	 * Helper to report errors to the message log of the MetaHuman editor module.
	 */
	static void ReportMessageLogErrors(
		bool bWasSuccessful,
		const FText& InSuccessMessageText,
		const FText& FailureMessageText);

};
