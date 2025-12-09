// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVEditorInterfaceImpl.h"

#include "Importer/PVImporter_StaticMesh.h"
#include "PVImportStaticMeshParams.h"

#include "Engine/StaticMesh.h"

bool PV::FPVEditorInterfaceImpl::ImportGrowthDataFromStaticMesh(const FPVImportStaticMeshParams& InParams, FManagedArrayCollection& OutCollection)
{
	PV::StaticMeshImport::FImportOptions ImportMeshOptions;
	ImportMeshOptions.MaterialsToKeep = InParams.MaterialsToKeep;
	
	static_assert(static_cast<int32>(EPVImportStaticMeshDebugState::MAX) == static_cast<int32>(PV::StaticMeshImport::FImportOptions::EDebugState::MAX));
	ImportMeshOptions.DebugState = static_cast<PV::StaticMeshImport::FImportOptions::EDebugState>(static_cast<int32>(InParams.DebugState));

	const PV::StaticMeshImport::EImportResult ImportResult = PV::StaticMeshImport::ImportGrowthDataFromStaticMesh(InParams.StaticMeshAsset, OutCollection, ImportMeshOptions);
	return ImportResult == PV::StaticMeshImport::EImportResult::Success;
}
