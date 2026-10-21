// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "InterchangePipelineBase.h"

class UInterchangeBaseNodeContainer;
class UInterchangeFactoryBaseNode;
class UInterchangePipelineMeshesUtilities;
class UInterchangeSourceNode;

namespace UE::Interchange::PipelineHelper
{
	void ShowModalDialog(TSharedRef<SInterchangeBaseConflictWidget> ConflictWidget, const FText& Title, const FVector2D& WindowSize);

	// Fills in the FactoryNode's SubPath custom attribute with the SourceNode's sub path prefixes and suffixes
	INTERCHANGEPIPELINES_API bool FillSubPathFromSourceNode(UInterchangeFactoryBaseNode* FactoryNode, const UInterchangeSourceNode* SourceNode);

	/** Returns the mesh instances of each type, or the mesh geometries when the source has no instance of that type. */
	void GetTranslatedMeshUids(const UInterchangePipelineMeshesUtilities* PipelineMeshesUtilities, TArray<FString>& OutSkeletalMeshUids, TArray<FString>& OutStaticMeshUids, TArray<FString>& OutGeometryCacheUids);

	bool HasTranslatedAnimations(const UInterchangeBaseNodeContainer* BaseNodeContainer);
}
