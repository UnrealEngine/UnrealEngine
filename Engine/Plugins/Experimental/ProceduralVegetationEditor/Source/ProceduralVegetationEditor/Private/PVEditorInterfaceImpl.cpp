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
	const PV::StaticMeshImport::EImportResult ImportResult = PV::StaticMeshImport::ImportGrowthDataFromStaticMesh(InParams, OutCollection);
	return ImportResult == PV::StaticMeshImport::EImportResult::Success;
}

bool PV::FPVEditorInterfaceImpl::ImportGrowthDataFromTexture2D(const FPVImportTexture2DParams& InParams, FManagedArrayCollection& OutCollection)
{
	const PV::Texture2DImport::EImportResult ImportResult = PV::Texture2DImport::ImportGrowthDataFromTexture2D(InParams, OutCollection);
	return ImportResult == PV::Texture2DImport::EImportResult::Success;
}