// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVPCGRemoveBranches.h"
#include "PVPCGData.h"
#include "Data/PCGBasePointData.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PCGSettingsHelpers.h"
#include "Implementations/PVRemoveBranches.h"

FPCGElementPtr UPVPCGRemoveBranchesSettings::CreateElement() const
{
	return MakeShared<FPVPCGRemoveBranchesElement>();
}

bool FPVPCGRemoveBranchesElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVPCGRemoveBranchesElement::Execute);

	check(InContext);

	const UPVPCGRemoveBranchesSettings* Settings = InContext->GetInputSettings<UPVPCGRemoveBranchesSettings>();
	check(Settings);
	
	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		if(const UPVPCGData* InputData = Cast<UPVPCGData>(Input.Data))
		{
			FManagedArrayCollection OutCollection = InputData->GetCollection();
		
			UPVPCGData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVPCGData>(InContext);
			
			FPVRemoveBranches::ApplyRemoveBranches(Settings->BranchRemoveBasis, Settings->Threshold, OutCollection);
			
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
