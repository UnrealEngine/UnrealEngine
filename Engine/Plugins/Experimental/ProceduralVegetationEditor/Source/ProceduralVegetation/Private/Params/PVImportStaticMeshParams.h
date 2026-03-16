// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Engine/EngineTypes.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "PVImportStaticMeshParams.generated.h"

class UStaticMesh;

UENUM(BlueprintType)
enum class EPVImportStaticMeshDebugState : uint8
{
	None,
	InitialMesh,
	ComputeNormals,
	ComputeVerticesCenterAndRadius,
	CollapseBranchesToLine,
	FindEndPoints,
	ConnectBranchesToParent,
	FindRootPoints,
	ComputeBranchHierarchies,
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

	UPROPERTY(EditAnywhere, Category = "Visualization")
	bool bShowFoundTips = true;

	UPROPERTY(EditAnywhere, Category = "Visualization")
	bool bShowFoundBranchCurves = true;
};

USTRUCT(BlueprintType)
struct FPVImportStaticMeshDebugParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "DebugSettings")
	bool bUseSplitPoints = false;

	UPROPERTY(EditAnywhere, Category = "DebugSettings")
	EPVImportStaticMeshDebugState DebugState = EPVImportStaticMeshDebugState::None;
};

struct FPVImportStaticMeshOutput
{
	TOptional<FManagedArrayCollection> DebugCollection;
	FManagedArrayCollection VisualizationCollection;
	FManagedArrayCollection GrowthDataCollection;
};
