// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVPCGGravity.h"
#include "PVPCGData.h"
#include "Data/PCGBasePointData.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PCGSettingsHelpers.h"
#include "Implementations/PVGravity.h"

FPCGElementPtr UPVPCGGravitySettings::CreateElement() const
{
	return MakeShared<FPVPCGGravityElement>();
}

bool FPVPCGGravityElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVPCGGravityElement::Execute);

	check(InContext);

	const UPVPCGGravitySettings* Settings = InContext->GetInputSettings<UPVPCGGravitySettings>();
	check(Settings);
	
	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		if(const UPVPCGData* InputData = Cast<UPVPCGData>(Input.Data))
		{
			FManagedArrayCollection OutCollection = InputData->GetCollection();
		
			UPVPCGData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVPCGData>(InContext);
			
			if (Settings->GravitySettings.Gravity != 0.0f)
			{
				FPVGravity::ApplyGravity(Settings->GravitySettings, OutCollection);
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
