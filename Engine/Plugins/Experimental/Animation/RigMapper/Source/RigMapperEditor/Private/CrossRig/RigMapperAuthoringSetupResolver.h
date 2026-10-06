// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "CrossRig/RigMapperPoseAuthoringTypes.h"

namespace UE::RigMapper::PoseAuthoring
{
	/** Mesh-attached authoring assets discovered without copying them into override fields. */
	struct FRigMapperAuthoringMeshDefaults
	{
		FSoftObjectPath ControlRig;
		FSoftObjectPath PostProcessAnimBlueprint;
		FSoftObjectPath PoseAsset;
		int32 AttachedPoseAssetCount = 0;
	};

	FRigMapperAuthoringMeshDefaults DiscoverMeshDefaults(const FSoftObjectPath& InMeshPath);

	/** Drops one cached mesh entry. */
	void InvalidateMeshDefaults(const FSoftObjectPath& InMeshPath);

	/** Removes the editor delegate bindings and clears the cache. Call from module shutdown. */
	void ShutdownMeshDefaultsInvalidation();

	/**
	 * Drop values that still match the previous mesh's defaults, then fill from the current mesh:
	 * ControlRig only for Control Curves (other providers keep it empty so a hidden picker cannot
	 * make Initialize load a rig the user never chose); PoseAsset only when the provider supports
	 * it, no post-process is involved and exactly one compatible PoseAsset is attached. The mesh
	 * post-process AnimBlueprint is never copied: the driver inherits it when the override is empty.
	 */
	void RefreshInheritedAssets(FRigMapperAuthoringRigSettings& InOutSettings, const FSoftObjectPath& InPreviousMesh);

	/** Provider/deformation prerequisites. Does not replace Initialize. */
	bool PreflightProvider(const FRigMapperAuthoringRigSettings& InSettings, FString& OutError);

	FString DescribeDeformationSetup(const FRigMapperAuthoringRigSettings& InSettings);
}
