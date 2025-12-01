// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

#include "GeometryCollection/ManagedArrayCollection.h"

class UStaticMesh;

namespace PV::Import::StaticMesh
{
	enum class EImportResult
	{
		Success,
		InvalidSourceMesh,
		InvalidOutputPath,
		InvalidMeshData,
		MeshNotReady,
		FailedToGenerateGrowthData,
		Canceled
	};

	struct FImportMeshOptions
	{
		FName MaterialFilter;

		enum class EDebugState : uint8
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
			MAX
		};
		EDebugState DebugState = EDebugState::None;
	};

	EImportResult ImportGrowthDataFromStaticMesh(const TSoftObjectPtr<UStaticMesh>& InSourceStaticMesh, FManagedArrayCollection& OutCollection, const FImportMeshOptions& InOptions);
};
