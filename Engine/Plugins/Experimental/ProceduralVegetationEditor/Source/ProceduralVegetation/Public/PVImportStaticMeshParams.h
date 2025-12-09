// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Engine/EngineTypes.h"

#include "PVImportStaticMeshParams.generated.h"

class UStaticMesh;

UENUM(BlueprintType)
enum class EPVImportStaticMeshDebugState : uint8
{
	None,
	InitialMesh,
	KeepMaterial,
	ComputeNormals,
	ComputeVerticesCenterAndRadius,
	CollapseBranchesToLine,
	FindEndPoints,
	ConnectBranchesToParent,
	FindRootPoints,
	ComputeLengthFromRoot,
	DrawBranchCurves,
	RemoveBranchCurveOverlaps,
	ExtractBranches,
	MAX UMETA(Hidden)
};

USTRUCT(BlueprintType)
struct FPVImportStaticMeshParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Asset")
	TObjectPtr<UStaticMesh> StaticMeshAsset = nullptr;

	UPROPERTY(EditAnywhere, Category = "Asset")
	TArray<FName> MaterialsToKeep;

	UPROPERTY(EditAnywhere, Category = "Asset")
	EPVImportStaticMeshDebugState DebugState = EPVImportStaticMeshDebugState::None;
};
