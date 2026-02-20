// Copyright Epic Games, Inc. All Rights Reserved.
 
#include "PVGrowthDataJsonImporterSettings.h"
 
#include "ProceduralVegetationModule.h"
 
#include "DataTypes/PVGrowthData.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PVJSONHelper.h"
#include "Utils/PVAttributes.h"
#include "Helpers/PVAttributesHelper.h"

#define LOCTEXT_NAMESPACE "PVGrowthDataJsonImporterSettings"

#if WITH_EDITOR
FName UPVGrowthDataJsonImporterSettings::GetDefaultNodeName() const
{ 
	return FName(TEXT("GrowthDataJsonImporter")); 
}

FText UPVGrowthDataJsonImporterSettings::GetDefaultNodeTitle() const
{ 
	return LOCTEXT("NodeTitle", "Growth Data Json Importer"); 
}

FText UPVGrowthDataJsonImporterSettings::GetNodeTooltipText() const
{ 
	return LOCTEXT("NodeTooltip", "Imports growth data from a json file");
}
#endif

UPVGrowthDataJsonImporterSettings::UPVGrowthDataJsonImporterSettings()
{
#if WITH_EDITOR
	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		bExposeToLibrary = PV::Utilities::DebugModeEnabled();
	}
#endif
}
 
TArray<FPCGPinProperties> UPVGrowthDataJsonImporterSettings::InputPinProperties() const
{
	return TArray<FPCGPinProperties>();
}

FPCGElementPtr UPVGrowthDataJsonImporterSettings::CreateElement() const
{
	return MakeShared<FPVGrowthDataJsonImporterElement>();
}
 
FPCGDataTypeIdentifier UPVGrowthDataJsonImporterSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowth::AsId() };
}
 
bool FPVGrowthDataJsonImporterElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVGrowthDataJsonImporterElement::Execute);
 
	check(InContext);
 
	const UPVGrowthDataJsonImporterSettings* Settings = InContext->GetInputSettings<UPVGrowthDataJsonImporterSettings>();
	check(Settings);
	
	FString ErrorMessage;
	FManagedArrayCollection Collection;
	bool bSuccess = PV::JSON::LoadGrowthDataJsonToCollection(Collection, Settings->GrowthDataFile.FilePath, ErrorMessage);
	if (!bSuccess)
	{
		UE_LOG(LogProceduralVegetation, Error, TEXT("%s"), *ErrorMessage);
		PCGLog::InputOutput::LogInvalidInputDataError(InContext);
		return true;
	}

	if (!PV::FPointScaleAttribute::HasAttribute(Collection))
	{
		PV::FPointScaleAttribute::AddAttribute(Collection, 0);
	}
	
	if (!PV::FPointLengthFromRootAttribute::HasAttribute(Collection)
		|| !PV::FPointLengthFromSeedAttribute::HasAttribute(Collection))
	{
		PV::FPointLengthFromRootAttribute::AddAttribute(Collection);
		PV::FPointLengthFromSeedAttribute::AddAttribute(Collection);
		PV::AttributesHelper::ComputeLengthFromRoot(Collection);
	}

	if (!PV::FPointGroundGradientAttribute::HasAttribute(Collection))
	{
		PV::FPointGroundGradientAttribute::AddAttribute(Collection);
		PV::AttributesHelper::ComputePointGroundGradient(Collection);
	}

	if (!PV::FPointScaleGradientAttribute::HasAttribute(Collection))
	{
		PV::FPointScaleGradientAttribute::AddAttribute(Collection);
		PV::AttributesHelper::ComputePointScaleGradient(Collection);
	}

	if (!PV::FPointPlantGradientAttribute::HasAttribute(Collection) 
		|| !PV::FPointBranchGradientAttribute::HasAttribute(Collection))
	{
		PV::FPointPlantGradientAttribute::AddAttribute(Collection);
		PV::FPointBranchGradientAttribute::AddAttribute(Collection);
		PV::AttributesHelper::ComputePointPlantAndBranchGradient(Collection);
	}

	if (!PV::FPointHullGradientAttribute::HasAttribute(Collection))
	{
		PV::FPointHullGradientAttribute::AddAttribute(Collection, 0);
	}

	if (!PV::FPointMainTrunkGradientAttribute::HasAttribute(Collection))
	{
		PV::FPointMainTrunkGradientAttribute::AddAttribute(Collection, 0);
	}

	if (!PV::FPointNjordPixelIndexAttribute::HasAttribute(Collection))
	{
		PV::FPointNjordPixelIndexAttribute::AddAttribute(Collection);
		PV::AttributesHelper::ComputeNjordPixelIndex(Collection);
	}

	if (!PV::FBranchHierarchyNumberAttribute::HasAttribute(Collection))
	{
		PV::FBranchHierarchyNumberAttribute::AddAttribute(Collection);
		PV::AttributesHelper::ComputeBranchHierarchyNumbers(Collection);
	}

	UPVGrowthData* OutGrowthData = FPCGContext::NewObject_AnyThread<UPVGrowthData>(InContext);
	OutGrowthData->Initialize(MoveTemp(Collection));
	InContext->OutputData.TaggedData.Emplace(OutGrowthData);

	return true; 
}

#undef LOCTEXT_NAMESPACE