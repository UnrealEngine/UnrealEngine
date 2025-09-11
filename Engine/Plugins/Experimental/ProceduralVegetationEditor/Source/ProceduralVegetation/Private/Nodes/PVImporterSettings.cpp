// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVImporterSettings.h"

#include "ProceduralVegetationModule.h"
#include "DataTypes/PVData.h"
#include "DataTypes/PVGrowthData.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PVJSONHelper.h"
#include "Helpers/PCGHelpers.h"
#include "Helpers/PCGSettingsHelpers.h"

TArray<FPCGPinProperties> UPVImporterSettings::InputPinProperties() const
{
	return TArray<FPCGPinProperties>();
}

FPCGElementPtr UPVImporterSettings::CreateElement() const
{
	return MakeShared<FPVImporterElement>();
}

FPCGDataTypeIdentifier UPVImporterSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowth::AsId() };
}

bool FPVImporterElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVImporterElement::Execute);

	check(InContext);

	const UPVImporterSettings* Settings = InContext->GetInputSettings<UPVImporterSettings>();
	check(Settings);
	
	const FString& SkeletonFilePath = Settings->SkeletonFile.FilePath;
	FString ErrorMessage;

	FManagedArrayCollection Collection;
	bool bSuccess = PV::LoadMegaPlantsJsonToCollection(Collection, SkeletonFilePath, ErrorMessage);
	if (!bSuccess)
	{
		UE_LOG(LogProceduralVegetation, Error, TEXT("%s"), *ErrorMessage);
		PCGLog::InputOutput::LogInvalidInputDataError(InContext);
		return true;
	}
	UPVGrowthData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVGrowthData>(InContext);
	OutManagedArrayCollectionData->Initialize(MoveTemp(Collection));
		
	InContext->OutputData.TaggedData.Emplace(OutManagedArrayCollectionData);
	
	return true;
}
