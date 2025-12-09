// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

#include "GeometryCollection/ManagedArrayCollection.h"

class UStaticMesh;

namespace PV::StaticMeshImport
{
	enum class EImportResult
	{
		Success,
		InvalidSourceMesh,
		InvalidOutputPath,
		InvalidMeshData,
		MeshNotReady,
		InvalidMaterialFilter,
		FailedToGenerateGrowthData
	};

	struct FImportOptions
	{
		TArray<FName> MaterialsToKeep;

		enum class EDebugState : uint8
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
			MAX
		};
		EDebugState DebugState = EDebugState::None;
	};

	EImportResult ImportGrowthDataFromStaticMesh(const TObjectPtr<UStaticMesh>& InSourceStaticMesh, FManagedArrayCollection& OutCollection, const FImportOptions& InOptions);
};
