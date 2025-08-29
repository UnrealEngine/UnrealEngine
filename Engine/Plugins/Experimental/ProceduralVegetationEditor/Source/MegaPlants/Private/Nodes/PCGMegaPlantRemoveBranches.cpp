// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGMegaPlantRemoveBranches.h"
#include "PCGMegaPlantData.h"
#include "Data/PCGBasePointData.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PCGSettingsHelpers.h"
#include "Implementations/MegaPlantRemoveBranches.h"

FPCGElementPtr UPCGMegaPlantRemoveBranchesSettings::CreateElement() const
{
	return MakeShared<FPCGMegaPlantRemoveBranchesElement>();
}

bool FPCGMegaPlantRemoveBranchesElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMegaPlantRemoveBranchesElement::Execute);

	check(InContext);

	const UPCGMegaPlantRemoveBranchesSettings* Settings = InContext->GetInputSettings<UPCGMegaPlantRemoveBranchesSettings>();
	check(Settings);
	
	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		if(const UPCGMegaPlantData* InputData = Cast<UPCGMegaPlantData>(Input.Data))
		{
			FManagedArrayCollection OutCollection = InputData->GetCollection();
		
			UPCGMegaPlantData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPCGMegaPlantData>(InContext);
			
			FMegaPlantRemoveBranches::ApplyRemoveBranches(Settings->BranchRemoveBasis, Settings->Threshold, OutCollection);
			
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
