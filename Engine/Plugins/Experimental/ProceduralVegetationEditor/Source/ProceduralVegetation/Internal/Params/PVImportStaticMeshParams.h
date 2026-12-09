// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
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
	FindRootPoints,
	ConnectBranchesToParent,
	ComputeBranchHierarchies,
	MAX UMETA(Hidden)
};

// Highest number of static-mesh source LODs Mesh Import can select at once. Matches the engine's
// MAX_STATIC_MESH_LODS ceiling and bounds the SelectedLODs bitmask below (one bit per LOD).
static constexpr int32 NumPVMeshImportLODs = 8;

// Each value is the BIT INDEX, not the mask value (LOD N == bit N), matching SelectedLODs' 1 << LODIndex test.
// Deliberately not UseEnumValuesAsMaskValuesInEditor: that meta reads the value AS the mask and drops non-powers-of-two.
UENUM(meta = (Bitflags))
enum class EPVMeshImportLOD : uint8
{
	LOD0 = 0 UMETA(DisplayName = "LOD 0"),
	LOD1 = 1 UMETA(DisplayName = "LOD 1"),
	LOD2 = 2 UMETA(DisplayName = "LOD 2"),
	LOD3 = 3 UMETA(DisplayName = "LOD 3"),
	LOD4 = 4 UMETA(DisplayName = "LOD 4"),
	LOD5 = 5 UMETA(DisplayName = "LOD 5"),
	LOD6 = 6 UMETA(DisplayName = "LOD 6"),
	LOD7 = 7 UMETA(DisplayName = "LOD 7"),
};

USTRUCT(BlueprintType)
struct FPVImportStaticMeshParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Asset", meta=(Tooltip="The static mesh to trace.\n\nPick a Static Mesh asset from the content browser. The mesh's geometry is analysed to identify branch tips, roots, and the hierarchy connecting them."))
	TObjectPtr<UStaticMesh> StaticMeshAsset = nullptr;

	// Bitmask over EPVMeshImportLOD (bit N == LOD N). The extracted skeleton is LOD-independent, so each
	// selected LOD skin-binds its own geometry to its OWN copy of that skeleton and gets its own output pin.
	UPROPERTY(EditAnywhere, Category = "Asset", meta=(Bitmask, BitmaskEnum="/Script/ProceduralVegetation.EPVMeshImportLOD", Tooltip="Which LODs of the mesh's geometry to import and skin-bind.\n\nEach selected LOD produces its own output pin carrying that LOD's retained geometry bound to its own copy of the (LOD-independent) extracted skeleton. LODs beyond the assigned mesh's available count are ignored."))
	int32 SelectedLODs = 1;

	UPROPERTY(EditAnywhere, Category = "Asset", meta=(Tooltip="Names of materials to include in the trace.\n\nOnly mesh sections using one of these material slot names contribute to the extracted skeleton. Use to ignore leaf or foliage materials and keep only the bark/structural geometry."))
	TArray<FName> MaterialsToKeep;
};

USTRUCT(BlueprintType)
struct FPVImportStaticMeshDebugParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "DebugSettings")
	EPVImportStaticMeshDebugState DebugState = EPVImportStaticMeshDebugState::None;

	UPROPERTY(EditAnywhere, Category = "DebugSettings")
	bool bShowFoundTips = true;

	UPROPERTY(EditAnywhere, Category = "DebugSettings")
	bool bShowFoundBranchCurves = true;
};

struct FPVImportStaticMeshOutput
{
	TOptional<FManagedArrayCollection> DebugCollection;
	FManagedArrayCollection VisualizationCollection;
	FManagedArrayCollection GrowthDataCollection;
};
