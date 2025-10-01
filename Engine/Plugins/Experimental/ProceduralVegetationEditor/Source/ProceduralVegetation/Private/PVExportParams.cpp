// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVExportParams.h"
#include "Helpers/PVUtilities.h"

#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/Skeleton.h"

UClass* FPVExportParams::GetMeshClass() const
{
	return ExportMeshType == EPVExportMeshType::StaticMesh ? UStaticMesh::StaticClass() : USkeletalMesh::StaticClass();
}

bool FPVExportParams::Validate(FString& OutError) const
{
	const FString& OutputPath = ContentBrowserFolder.Path;

	if (!PV::Utilities::ValidateAssetPathAndName(MeshName.ToString(), OutputPath, GetMeshClass(), OutError))
	{
		return false;
	}

	if (ExportMeshType == EPVExportMeshType::SkeletalMesh)
	{
		if (!PV::Utilities::ValidateAssetPathAndName(GetOutputSkeletonName(), OutputPath, USkeleton::StaticClass(), OutError))
		{
			return false;
		}
	}

	return true;
}