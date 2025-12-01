// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PVEditorInterfaceImpl.h"

#include "Importer/PVImporter_StaticMesh.h"
#include "PVImportStaticMeshParams.h"

#include "Engine/StaticMesh.h"

bool PV::FPVEditorInterfaceImpl::ImportGrowthDataFromStaticMesh(const FPVImportStaticMeshParams& InParams, FManagedArrayCollection& OutCollection)
{
	PV::Import::StaticMesh::FImportMeshOptions ImportMeshOptions;
	ImportMeshOptions.MaterialFilter = InParams.MaterialFilter;
	
	static_assert(static_cast<int32>(EPVImportStaticMeshDebugState::MAX) == static_cast<int32>(PV::Import::StaticMesh::FImportMeshOptions::EDebugState::MAX));
	ImportMeshOptions.DebugState = static_cast<PV::Import::StaticMesh::FImportMeshOptions::EDebugState>(static_cast<int32>(InParams.DebugState));

	const PV::Import::StaticMesh::EImportResult ImportResult = PV::Import::StaticMesh::ImportGrowthDataFromStaticMesh(InParams.StaticMeshAsset, OutCollection, ImportMeshOptions);
	return ImportResult == PV::Import::StaticMesh::EImportResult::Success;
}