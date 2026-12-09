// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PVWindSettings.h"

#include "Engine/EngineTypes.h"

#include "Misc/Paths.h"

#include "PVExportParams.generated.h"

UENUM(meta = (PythonType))
enum class EPVExportMeshType: uint8
{
	StaticMesh,
	SkeletalMesh,
};

UENUM(meta = (PythonType))
enum class EPVAssetReplacePolicy : uint8
{
	/** Create new assets with numbered suffixes */
	Append,

	/** Replaces existing asset with new asset */
	Replace,

	/** Ignores the new asset and keeps the existing asset */
	Ignore,
};

UENUM(meta = (PythonType))
enum class EPVCollisionGeneration : uint8
{
	/** Do not create collision for mesh */
	None,

	/** Creates collision for trunk only */
	TrunkOnly,

	/** Creates collision for all branch generations */
	AllGenerations,
};

USTRUCT(meta = (PythonType))
struct PROCEDURALVEGETATION_API FPVExportParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Asset", Meta = (ContentDir, DisplayName = "Content Browser Folder", Tooltip="Folder under Content/ to save the exported asset(s).\n\nPath relative to the project's Content folder. The exported mesh and any sub-assets (textures, materials) are written here. Must exist or be a writable parent directory."))
	FDirectoryPath ContentBrowserFolder;

	UPROPERTY(EditAnywhere, Category = "Asset", Meta = (DisplayName = "Mesh Name", Tooltip="Filename for the exported mesh asset.\n\nBase name for the output. Combines with `ReplacePolicy` to decide behavior on name collision."))
	FName MeshName;

	UPROPERTY(EditAnywhere, Category = "Asset", Meta = (DisplayName = "Asset Replace Policy", Tooltip="What to do if the target asset already exists: Append, Replace, or Ignore.\n\nAppend: create a numbered version (`MyTree_01`, `MyTree_02`). Replace: overwrite. Ignore: skip the export."))
	EPVAssetReplacePolicy ReplacePolicy = EPVAssetReplacePolicy::Replace;

	UPROPERTY(EditAnywhere, Category = "Mesh", Meta = (DisplayName = "Export Mesh Type", Tooltip="Export as Static Mesh or Skeletal Mesh.\n\nStaticMesh: no wind animation support. SkeletalMesh: includes bones for wind sway."))
	EPVExportMeshType ExportMeshType = EPVExportMeshType::SkeletalMesh;

	UPROPERTY(EditAnywhere, Category = "Mesh", Meta = (EditCondition = "ExportMeshType == EPVExportMeshType::SkeletalMesh", EditConditionHides, DisplayName = "Create Foliage Bones", Tooltip="Give each foliage instance its own bone.\n\nOn: wind moves each instance on its own. Off: instances use the bone of the branch they hang from, which keeps the skeleton smaller."))
	bool bCreateFoliageBones = true;

	UPROPERTY(EditAnywhere, Category = "Nanite", Meta = (DisplayName = "Enable Nanite", Tooltip="Enable Nanite on the exported mesh."))
	bool bEnableNanite = true;
	
	UPROPERTY(EditAnywhere, Category = "Nanite", Meta = (EditCondition="bEnableNanite", EditConditionHides, DisplayName = "Create Nanite Foliage", Tooltip="Add Nanite foliage support for the exported mesh."))
	bool bCreateNaniteFoliage = true;

	UPROPERTY(EditAnywhere, Category = "Nanite", Meta = (EditCondition="bEnableNanite", EditConditionHides, DisplayName = "Nanite Shape Preservation Method", Tooltip="How Nanite preserves shape during simplification.\n\nVoxelize (default) is the standard Nanite shape-preservation algorithm. See Unreal's Nanite documentation for advanced options."))
	ENaniteShapePreservation NaniteShapePreservation = ENaniteShapePreservation::Voxelize;

	UPROPERTY(EditAnywhere, Category = "Mesh", Meta = (EditCondition = "ExportMeshType == EPVExportMeshType::StaticMesh", EditConditionHides, Tooltip="Generate collision geometry for the static mesh.\n\nWhen on, builds a simplified collision shape. Useful for plants the player can collide with. Higher build time."))
	bool bCollision = false;

	UPROPERTY(EditAnywhere, Category = "Mesh", Meta = (EditCondition = "ExportMeshType == EPVExportMeshType::SkeletalMesh", EditConditionHides, Tooltip="Generate a physics asset and pick which branches get collision.\n\nNone: no physics asset. TrunkOnly: collide only with the trunk. AllGenerations: collide with every branch (highest cost)."))
	EPVCollisionGeneration CollisionGeneration = EPVCollisionGeneration::None;

	UPROPERTY(EditAnywhere, Category = "Dynamic Wind", Meta = (EditCondition = "ExportMeshType == EPVExportMeshType::SkeletalMesh", EditConditionHides, DisplayName = "Add Dynamic Wind", Tooltip="Assign Dynamic Wind data to the exported skeletal mesh.\n\nOff: the exported mesh gets no wind data and does not sway."))
	bool bAddDynamicWind = true;

	UPROPERTY(EditAnywhere, Category = "Dynamic Wind", Meta = (EditCondition = "ExportMeshType == EPVExportMeshType::SkeletalMesh && bAddDynamicWind", EditConditionHides, Tooltip="Wind simulation preset to assign to the skeletal mesh.\n\nContains the Dynamic Wind plugin's simulation group data. Default presets are available for saplings and trees. Required for wind sway."))
	TObjectPtr<UPVWindSettings> WindSettings;

	void Initialize(const FString& InAssetPath, const FString& InName, const FString& InDefaultWindSettingsPath)
	{
		ContentBrowserFolder.Path = FPaths::GetPath(InAssetPath);
		MeshName = FName(InName);
		ReplacePolicy = EPVAssetReplacePolicy::Replace;

		WindSettings = LoadObject<UPVWindSettings>(nullptr, InDefaultWindSettingsPath);
	}

	FString GetOutputObjectPath() const
	{
		const FString AssetName = MeshName.ToString();
		const FString OutputPath = ContentBrowserFolder.Path / AssetName + '.' + AssetName;
		return OutputPath;
	}

	FString GetOutputMeshPackagePath() const
	{
		return FPaths::Combine(ContentBrowserFolder.Path, MeshName.ToString());
	}

	FString GetOutputSkeletonName() const
	{
		return FString::Printf(TEXT("%s_Skeleton"), *MeshName.ToString());
	}

	FString GetOutputSkeletonPackagePath() const
	{
		return FPaths::Combine(ContentBrowserFolder.Path, GetOutputSkeletonName());
	}

	FString GetOutputPhysicsAssetName() const
	{
		return FString::Printf(TEXT("%s_Physics"), *MeshName.ToString());
	}

	FString GetOutputPhysicsAssetPackagePath() const
	{
		return FPaths::Combine(ContentBrowserFolder.Path, GetOutputPhysicsAssetName());
	}
	
	bool IsCollisionEnable() const
	{
		return CollisionGeneration != EPVCollisionGeneration::None;
	}

	UClass* GetMeshClass() const;

	bool Validate(FString& OutError) const;
};