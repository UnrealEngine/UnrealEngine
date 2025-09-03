// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVPCGScale.h"
#include "PVPCGData.h"
#include "Data/PCGBasePointData.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PCGSettingsHelpers.h"
#include "Implementations/PVScale.h"

FPCGElementPtr UPVPCGScaleSettings::CreateElement() const
{
	return MakeShared<FPVPCGScaleElement>();
}

bool FPVPCGScaleElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVPCGScaleElement::Execute);

	check(InContext);

	const UPVPCGScaleSettings* Settings = InContext->GetInputSettings<UPVPCGScaleSettings>();
	check(Settings);
	
	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		if(const UPVPCGData* InputData = Cast<UPVPCGData>(Input.Data))
		{
			FManagedArrayCollection OutCollection = InputData->GetCollection();
		
			UPVPCGData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVPCGData>(InContext);
			
			FPVScale::ApplyScale(Settings->Scale, OutCollection);
			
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
