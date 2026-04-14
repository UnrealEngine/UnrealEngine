// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Misc/NotNull.h"
#include "UDynamicMesh.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "GeometryScript/CreateNewAssetUtilityFunctions.h"

#define UE_API METAHUMANCHARACTEREDITOR_API

class USkeletalMesh;

namespace UE::MetaHuman::Build
{
	/** Parameters for MergeSkeletalMeshes. */
	struct FMergeSkeletalMeshesParams
	{
		/** Array of skeletal meshes — index 0 is the target, 1+ are appended onto it. */
		TConstArrayView<TNotNull<USkeletalMesh*>> SourceMeshes;

		/** The outer object that will own the merged mesh. */
		TNotNull<UObject*> Outer;

		/** The name for the resulting merged mesh asset. */
		FName Name = NAME_None;

		/** Object flags to apply to the duplicated mesh. */
		EObjectFlags Flags = RF_NoFlags;
	};

	/**
	 * Merges multiple skeletal meshes into a single mesh by appending geometry onto a duplicate
	 * of the first mesh. The duplicate inherits the first mesh's skeleton assignment, AssetUserData,
	 * and vertex layout. Each source mesh's sections are kept separate.
	 * Note: morph targets from the original mesh will not be functional in the merged result.
	 * Source meshes beyond index 0 that lack a valid LOD0 MeshDescription are silently skipped.
	 *
	 * @param InParams Parameters controlling the merge operation
	 * @return A new skeletal mesh with merged geometry. Returns the source mesh as-is if only
	 *         one is provided, or nullptr if the array is empty or index 0 has no LOD0 MeshDescription
	 */
	UE_API USkeletalMesh* MergeSkeletalMeshes(const FMergeSkeletalMeshesParams& InParams);
	/** 
	 * Creates an incomplete transient skeletal mesh that only includes the skeleton and the updated mesh descriptions.
	 * Render data is not created or submitted.
	 * 
	 * code is a stripped version of UGeometryScriptLibrary_CreateNewAssetFunctions::CreateNewSkeletalMeshAssetFromMeshLODs()
	 */
	UE_API USkeletalMesh* CreateNewIncompleteSkeletalIncludingMeshDescriptions(
		UObject* InOuter,
		TArray<UDynamicMesh*> FromDynamicMeshLODs,
		USkeleton* InSkeleton,
		FGeometryScriptCreateNewSkeletalMeshAssetOptions Options,
		EGeometryScriptOutcomePins& Outcome);
}

#undef UE_API