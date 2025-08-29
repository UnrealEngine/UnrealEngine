// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGMegaPlantGravity.h"
#include "PCGMegaPlantData.h"
#include "Data/PCGBasePointData.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PCGSettingsHelpers.h"
#include "Implementations/MegaPlantGravity.h"

FPCGElementPtr UPCGMegaPlantGravitySettings::CreateElement() const
{
	return MakeShared<FPCGMegaPlantGravityElement>();
}

bool FPCGMegaPlantGravityElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMegaPlantGravityElement::Execute);

	check(InContext);

	const UPCGMegaPlantGravitySettings* Settings = InContext->GetInputSettings<UPCGMegaPlantGravitySettings>();
	check(Settings);
	
	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		if(const UPCGMegaPlantData* InputData = Cast<UPCGMegaPlantData>(Input.Data))
		{
			FManagedArrayCollection OutCollection = InputData->GetCollection();
		
			UPCGMegaPlantData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPCGMegaPlantData>(InContext);
			
			if (Settings->GravitySettings.Gravity != 0.0f)
			{
				FMegaPlantGravity::ApplyGravity(Settings->GravitySettings, OutCollection);
			}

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
