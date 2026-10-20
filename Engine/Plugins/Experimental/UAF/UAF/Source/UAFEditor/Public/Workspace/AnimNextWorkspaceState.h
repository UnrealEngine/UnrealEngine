// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/SoftObjectPtr.h"
#include "AnimNextWorkspaceState.generated.h"

class UPreviewMeshCollection;
class USkeletalMesh;

// Custom persistent workspace state
USTRUCT()
struct FAnimNextWorkspaceState
{
	GENERATED_BODY()

	// Soft so that a mesh that has been deleted or renamed costs the viewport its preview rather than failing to load
	UPROPERTY()
	TSoftObjectPtr<USkeletalMesh> PreviewMesh;

	UPROPERTY()
	TSoftObjectPtr<UPreviewMeshCollection> AdditionalPreviewMeshes;
};
