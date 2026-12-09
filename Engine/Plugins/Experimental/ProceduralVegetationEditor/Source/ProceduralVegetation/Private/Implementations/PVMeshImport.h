// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"

struct FManagedArrayCollection;
struct FPVImportStaticMeshParams;
struct FPVImportStaticMeshDebugParams;

namespace PV::MeshImport
{
	enum class EImportResult
	{
		Success,
		InvalidSourceMesh,
		MeshNotReady,
		InvalidMaterialFilter,
		FailedToGenerateGrowthData,
		FailedToRetainGeometry
	};

	// Emits the extracted plant skeleton (PVExtractFromMesh schema). The skeleton is LOD-INDEPENDENT: it always
	// traces the same source geometry regardless of which LODs are selected, so one call serves every selected
	// LOD. Callers must hoist this out of any per-LOD loop - the trace dominates the cost of the whole import
	// (per-connected-component AABB trees plus per-vertex raycasts, run several times over).
	EImportResult ExtractSkeleton(
		const FPVImportStaticMeshParams& InParams,
		const FPVImportStaticMeshDebugParams& InDebugParams,
		FManagedArrayCollection& OutSkeletonCollection);

	// Retains InLODIndex's geometry and skin-binds it to InSkeleton, emitting a raw imported-mesh package (see
	// UPVImportedMeshData). InLODIndex selects only the retained GEOMETRY; the skeleton is an INPUT so a single
	// ExtractSkeleton result can be shared across every LOD.
	EImportResult ImportMeshAndBind(
		const FPVImportStaticMeshParams& InParams,
		const FManagedArrayCollection& InSkeleton,
		int32 InLODIndex,
		FManagedArrayCollection& OutMeshCollection);

	// Converts an ImportMeshAndBind package into a downstream-ready PV MeshData collection. Pass InEditedSkeleton on
	// the Mesh Builder deform path so the emitted skeleton matches the deformed geometry, not the import-time one.
	void ConvertImportedMeshToMeshData(
		const FManagedArrayCollection& InImportedMesh,
		FManagedArrayCollection& OutMeshData,
		const FManagedArrayCollection* InEditedSkeleton = nullptr);
}
