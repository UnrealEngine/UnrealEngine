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
	AverageNormals,
	SmoothNormalsWithLengthPreservation,
	GetSpherical,
	BlurRadius,
	ExtractReductionCloud,
	RadialFuse,
	GroupPathPoints,
	ComputeDist,
	DrawBranches,
	RemoveOverlaps,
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
	FName MaterialFilter = NAME_None;

	UPROPERTY(EditAnywhere, Category = "Asset")
	EPVImportStaticMeshDebugState DebugState = EPVImportStaticMeshDebugState::None;
};
