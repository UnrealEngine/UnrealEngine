// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVStaticMeshImporterSettings.h"
#include "Implementations/PVImporter_StaticMesh.h"
#include "PCGContext.h"
#include "ProceduralVegetationModule.h"
#include "DataTypes/PVGrowthData.h"
#include "ProceduralVegetationPreset.h"
#include "Engine/StaticMesh.h"
#include "Facades/PVBranchFacade.h"
#include "Facades/PVPointFacade.h"

#define LOCTEXT_NAMESPACE "PVStaticMeshImporterSettings"

#if WITH_EDITOR
FText UPVStaticMeshImporterSettings::GetDefaultNodeTitle() const
{ 
	return LOCTEXT("NodeTitle", "Procedural Vegetation Static Mesh Importer"); 
}

FText UPVStaticMeshImporterSettings::GetNodeTooltipText() const
{	
	return FText::GetEmpty();
}
#endif

TArray<FPCGPinProperties> UPVStaticMeshImporterSettings::InputPinProperties() const
{
	return TArray<FPCGPinProperties>();
}

FPCGDataTypeIdentifier UPVStaticMeshImporterSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowth::AsId() };
}

FPCGElementPtr UPVStaticMeshImporterSettings::CreateElement() const
{
	return MakeShared<FPVStaticMeshImporterElement>();
}

bool FPVStaticMeshImporterElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVStaticMeshImporterElement::ExecuteInternal);

	check(InContext);

	const UPVStaticMeshImporterSettings* Settings = InContext->GetInputSettings<UPVStaticMeshImporterSettings>();
	check(Settings);

	if (!Settings->Params.StaticMeshAsset)
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("MissingStaticMeshAsset", "Static Mesh asset not set"), InContext);
		return true;
	}

	if (Settings->Params.StaticMeshAsset->IsCompiling())
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("StaticMeshAssetNotReady", "Static Mesh asset not ready"), InContext);
		return false;
	}

	if (Settings->Params.MaterialsToKeep.Num() == 0)
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("NoMaterialsSelected", "No materials to keep set. Output will be empty"), InContext);
		return true;
	}
	
	FManagedArrayCollection Collection;
	const auto Result = PV::StaticMeshImport::ImportGrowthDataFromStaticMesh(Settings->Params, Collection);
	if (Result != PV::StaticMeshImport::EImportResult::Success)
	{
		return false;
	}

	UPVGrowthData* OutVariantData = FPCGContext::NewObject_AnyThread<UPVGrowthData>(InContext);
	OutVariantData->Initialize(MoveTemp(Collection));

	FPCGTaggedData& CollectionOutput = InContext->OutputData.TaggedData.Emplace_GetRef();
	CollectionOutput.Data = OutVariantData;
	CollectionOutput.Pin = TEXT("Output");

	return true;
}

#undef LOCTEXT_NAMESPACE