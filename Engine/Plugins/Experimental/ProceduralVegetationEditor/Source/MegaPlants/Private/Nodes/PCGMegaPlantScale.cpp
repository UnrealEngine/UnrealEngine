// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGMegaPlantScale.h"
#include "PCGMegaPlantData.h"
#include "Data/PCGBasePointData.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PCGSettingsHelpers.h"
#include "Implementations/MegaPlantScale.h"

FPCGElementPtr UPCGMegaPlantScaleSettings::CreateElement() const
{
	return MakeShared<FPCGMegaPlantScaleElement>();
}

bool FPCGMegaPlantScaleElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMegaPlantScaleElement::Execute);

	check(InContext);

	const UPCGMegaPlantScaleSettings* Settings = InContext->GetInputSettings<UPCGMegaPlantScaleSettings>();
	check(Settings);
	
	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		if(const UPCGMegaPlantData* InputData = Cast<UPCGMegaPlantData>(Input.Data))
		{
			FManagedArrayCollection OutCollection = InputData->GetCollection();
		
			UPCGMegaPlantData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPCGMegaPlantData>(InContext);
			
			FMegaPlantScale::ApplyScale(Settings->Scale, OutCollection);
			
			OutManagedArrayCollectionData->Initialize(MoveTemp(OutCollection));
			InContext->OutputData.TaggedData.Emplace(OutManagedArrayCollectionData);
		}
		else
		{
			PCGLog::InputOutput::LogInvalidInputDataError(InContext);
			return true;
		}
	}
	
	return true;
}
