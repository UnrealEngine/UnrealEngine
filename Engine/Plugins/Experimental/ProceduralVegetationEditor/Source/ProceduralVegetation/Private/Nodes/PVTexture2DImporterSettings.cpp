// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVTexture2DImporterSettings.h"
#include "IPVEditorInterface.h"
#include "PCGContext.h"
#include "ProceduralVegetationModule.h"
#include "DataTypes/PVGrowthData.h"
#include "ProceduralVegetationPreset.h"
#include "PVImportTexture2DParams.h"

#define LOCTEXT_NAMESPACE "PVTexture2DImporterSettings"

#if WITH_EDITOR
FText UPVTexture2DImporterSettings::GetDefaultNodeTitle() const
{ 
	return LOCTEXT("NodeTitle", "Procedural Vegetation Texture 2D Importer"); 
}

FText UPVTexture2DImporterSettings::GetNodeTooltipText() const
{	
	return LOCTEXT("NodeTooltip", "");
}
#endif

TArray<FPCGPinProperties> UPVTexture2DImporterSettings::InputPinProperties() const
{
	return TArray<FPCGPinProperties>();
}

FPCGDataTypeIdentifier UPVTexture2DImporterSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowth::AsId() };
}

FPCGElementPtr UPVTexture2DImporterSettings::CreateElement() const
{
	return MakeShared<FPVTexture2DImporterElement>();
}

bool FPVTexture2DImporterElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVTexture2DImporterElement::ExecuteInternal);

	check(InContext);

	const UPVTexture2DImporterSettings* Settings = InContext->GetInputSettings<UPVTexture2DImporterSettings>();
	check(Settings);

	if (!Settings->Params.Texture2DAsset)
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("MissingTexture2DAsset", "Texture2D asset not set"), InContext);
		return true;
	}

#if WITH_EDITOR
	if (!PV::GPVEditorInterface)
	{
		return true;
	}
	
	FManagedArrayCollection Collection;
	if (!PV::GPVEditorInterface->ImportGrowthDataFromTexture2D(Settings->Params, Collection))
	{
		return false;
	}

	UPVGrowthData* OutVariantData = FPCGContext::NewObject_AnyThread<UPVGrowthData>(InContext);
	OutVariantData->Initialize(MoveTemp(Collection));

	FPCGTaggedData& CollectionOutput = InContext->OutputData.TaggedData.Emplace_GetRef();
	CollectionOutput.Data = OutVariantData;
	CollectionOutput.Pin = TEXT("Output");
#endif

	return true;
}

#undef LOCTEXT_NAMESPACE