// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVPCGImporter.h"

#include "ProceduralVegetationModule.h"
#include "PVPCGData.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PVJSONHelper.h"
#include "Helpers/PCGHelpers.h"
#include "Helpers/PCGSettingsHelpers.h"

TArray<FPCGPinProperties> UPVPCGImporterSettings::InputPinProperties() const
{
	return TArray<FPCGPinProperties>();
}

FPCGElementPtr UPVPCGImporterSettings::CreateElement() const
{
	return MakeShared<FPVPCGImporterElement>();
}

bool FPVPCGImporterElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVPCGImporterElement::Execute);

	check(InContext);

	const UPVPCGImporterSettings* Settings = InContext->GetInputSettings<UPVPCGImporterSettings>();
	check(Settings);
	
	const FString& SkeletonFilePath = Settings->SkeletonFile.FilePath;
	FString ErrorMessage;

	FManagedArrayCollection Collection;
	bool bSuccess = PV::LoadMegaSeedJsonToCollection(Collection, SkeletonFilePath, ErrorMessage);
	if (!bSuccess)
	{
		UE_LOG(LogProceduralVegetation, Error, TEXT("%s"), *ErrorMessage);
		PCGLog::InputOutput::LogInvalidInputDataError(InContext);
		return true;
	}
	UPVPCGData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVPCGData>(InContext);
	OutManagedArrayCollectionData->Initialize(MoveTemp(Collection));
		
	InContext->OutputData.TaggedData.Emplace(OutManagedArrayCollectionData);
	
	return true;
}
