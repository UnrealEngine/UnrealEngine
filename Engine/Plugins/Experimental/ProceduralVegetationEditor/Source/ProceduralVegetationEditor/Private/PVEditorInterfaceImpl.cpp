// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVEditorInterfaceImpl.h"

#include "Importer/PVImporter_StaticMesh.h"
#include "Importer/PVImporter_Texture2D.h"
#include "PVImportStaticMeshParams.h"
#include "PVImportTexture2DParams.h"

#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"

bool PV::FPVEditorInterfaceImpl::ImportGrowthDataFromStaticMesh(const FPVImportStaticMeshParams& InParams, FManagedArrayCollection& OutCollection)
{
	PV::StaticMeshImport::FImportOptions ImportMeshOptions;
	ImportMeshOptions.MaterialsToKeep = InParams.MaterialsToKeep;
	
	static_assert(static_cast<int32>(EPVImportStaticMeshDebugState::MAX) == static_cast<int32>(PV::StaticMeshImport::FImportOptions::EDebugState::MAX));
	ImportMeshOptions.DebugState = static_cast<PV::StaticMeshImport::FImportOptions::EDebugState>(static_cast<int32>(InParams.DebugState));

	const PV::StaticMeshImport::EImportResult ImportResult = PV::StaticMeshImport::ImportGrowthDataFromStaticMesh(InParams.StaticMeshAsset, OutCollection, ImportMeshOptions);
	return ImportResult == PV::StaticMeshImport::EImportResult::Success;
}

bool PV::FPVEditorInterfaceImpl::ImportGrowthDataFromTexture2D(const FPVImportTexture2DParams& InParams, FManagedArrayCollection& OutCollection)
{
	PV::Texture2DImport::FImportOptions ImportOptions;
	ImportOptions.SampleWidth = InParams.SampleWidth;
	ImportOptions.SampleHeight = InParams.SampleHeight;
	ImportOptions.MinBoundsArea = InParams.MinBoundsArea;
	ImportOptions.SmoothingIterations = InParams.SmoothingIterations;
	ImportOptions.SimplificationEpsilon = InParams.SimplificationEpsilon;
	ImportOptions.bInvertImage = InParams.bInvertImage;
	ImportOptions.WhiteLevel = InParams.WhiteLevel;
	
	static_assert(static_cast<int32>(EPVImportTexture2DDebugState::MAX) == static_cast<int32>(PV::Texture2DImport::FImportOptions::EDebugState::MAX));
	ImportOptions.DebugState = static_cast<PV::Texture2DImport::FImportOptions::EDebugState>(static_cast<int32>(InParams.DebugState));

	const PV::Texture2DImport::EImportResult ImportResult = PV::Texture2DImport::ImportGrowthDataFromTexture2D(InParams.Texture2DAsset, OutCollection, ImportOptions);
	return ImportResult == PV::Texture2DImport::EImportResult::Success;
}