// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGMegaPlantImporter.h"

#include "MegaPlantsModule.h"
#include "PCGMegaPlantData.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/MegaPlantJSONHelper.h"
#include "Helpers/PCGHelpers.h"
#include "Helpers/PCGSettingsHelpers.h"

TArray<FPCGPinProperties> UPCGMegaPlantImporterSettings::InputPinProperties() const
{
	return TArray<FPCGPinProperties>();
}

FPCGElementPtr UPCGMegaPlantImporterSettings::CreateElement() const
{
	return MakeShared<FPCGMegaPlantImporterElement>();
}

bool FPCGMegaPlantImporterElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMegaPlantImporterElement::Execute);

	check(InContext);

	const UPCGMegaPlantImporterSettings* Settings = InContext->GetInputSettings<UPCGMegaPlantImporterSettings>();
	check(Settings);
	
	const FString& SkeletonFilePath = Settings->SkeletonFile.FilePath;
	FString ErrorMessage;

	FManagedArrayCollection Collection;
	bool bSuccess = MegaPlants::LoadMegaPlantJsonToCollection(Collection, SkeletonFilePath, ErrorMessage);
	if (!bSuccess)
	{
		UE_LOG(LogMegaPlants, Error, TEXT("%s"), *ErrorMessage);
		PCGLog::InputOutput::LogInvalidInputDataError(InContext);
		return true;
	}
	UPCGMegaPlantData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPCGMegaPlantData>(InContext);
	OutManagedArrayCollectionData->Initialize(MoveTemp(Collection));
		
	InContext->OutputData.TaggedData.Emplace(OutManagedArrayCollectionData);
	
	return true;
}
