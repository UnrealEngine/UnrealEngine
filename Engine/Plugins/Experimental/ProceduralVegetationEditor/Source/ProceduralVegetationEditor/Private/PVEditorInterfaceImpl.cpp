// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVEditorInterfaceImpl.h"

#include "Importer/PVImportHelpers.h"
#include "Importer/PVPlantDescription.h"
#include "Importer/PVImporter_StaticMesh.h"
#include "Importer/PVImporter_Texture2D.h"
#include "PVImportStaticMeshParams.h"
#include "PVImportTexture2DParams.h"
#include "Tests/PVMockTree.h"

#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "GeometryCollection/ManagedArrayCollection.h"

bool PV::FPVEditorInterfaceImpl::ImportGrowthDataFromStaticMesh(const FPVImportStaticMeshParams& InParams, FManagedArrayCollection& OutCollection)
{
	const PV::StaticMeshImport::EImportResult ImportResult = PV::StaticMeshImport::ImportGrowthDataFromStaticMesh(InParams, OutCollection);
	return ImportResult == PV::StaticMeshImport::EImportResult::Success;
}

bool PV::FPVEditorInterfaceImpl::ImportGrowthDataFromTexture2D(const FPVImportTexture2DParams& InParams, const UMaterialInterface* TextureVisualizationMaterial, FPVImportTexture2DOutput &Output)
{
	const PV::Texture2DImport::EImportResult ImportResult = PV::Texture2DImport::ImportGrowthDataFromTexture2D(InParams, TextureVisualizationMaterial, Output);
	return ImportResult == PV::Texture2DImport::EImportResult::Success;
}

TSharedRef<FManagedArrayCollection> PV::FPVEditorInterfaceImpl::CreateMockTreeGrowthDataCollection() const
{
	FPVPlantDescription PlantDescription;
	PlantDescription.BranchHierarchies.Add(PV::Import::Helper::CreateBranchHierarchyFromPoints(PVMockTree::Points, PVMockTree::PointsRadii, PVMockTree::BranchPointIndices));

	TSharedRef<FManagedArrayCollection> OutCollection = MakeShared<FManagedArrayCollection>();
	const bool bResult = PV::Import::Helper::GenerateGrowthDataFromPlantDescription(*OutCollection, PlantDescription);
	check(bResult != false); // Mock tree is staticly defined to always be valid, so it should always return valid growth data

	return OutCollection;
}