// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Engine/EngineTypes.h"
#include "PVWindSettings.h"
#include "Misc/Paths.h"
#include "PVExportParams.generated.h"

UENUM()
enum class EPVExportMeshType: uint8
{
	StaticMesh,
	SkeletalMesh,
};

USTRUCT()
struct PROCEDURALVEGETATION_API FPVExportParams
{
	GENERATED_BODY()

	UPROPERTY()
	bool bShouldExport = true;

	UPROPERTY()
	bool bShouldExportFoliage = true;

	UPROPERTY(EditAnywhere, Category = "Export", Meta = (ContentDir, DisplayName = "Content Browser Folder", Tooltip="Path to the folder where exported mesh will be saved\n\nPath to the folder where exported mesh will be saved."))
	FDirectoryPath ContentBrowserFolder;

	UPROPERTY(EditAnywhere, Category = "Export", Meta = (DisplayName = "Mesh Name", Tooltip="Name of the exported mesh\n\nName of the exported mesh."))
	FName MeshName;

	UPROPERTY(EditAnywhere, Category = "Export", Meta = (DisplayName = "Export Mesh Type", Tooltip="Static Mesh or Skeletal Mesh."))
	EPVExportMeshType ExportMeshType = EPVExportMeshType::SkeletalMesh;

	UPROPERTY(EditAnywhere, Category = "Export", Meta = (DisplayName = "Create Nanite Foliage", Tooltip="Add Nanite foliage support for the exported mesh."))
	bool bCreateNaniteFoliage = true;
	
	UPROPERTY(EditAnywhere, Category = "Export", Meta = (DisplayName = "Nanite Shape Preservation Method", Tooltip="Shape preservation setting to be used in nanite settings."))
	ENaniteShapePreservation NaniteShapePreservation = ENaniteShapePreservation::Voxelize;

	UPROPERTY(EditAnywhere, Category = "Export", Meta = (EditCondition = "ExportMeshType == EPVExportMeshType::SkeletalMesh"))
	TObjectPtr<UPVWindSettings> WindSettings;

	void Initialize(const FString& InAssetPath, const FString& InName, const FString& InDefaultWindSettingsPath)
	{
		ContentBrowserFolder.Path = FPaths::GetPath(InAssetPath);
		MeshName = FName(InName);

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

	bool Validate(FString& OutError) const;
};