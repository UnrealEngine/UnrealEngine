// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGMegaPlantCarve.h"
#include "PCGMegaPlantData.h"
#include "Data/PCGBasePointData.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PCGSettingsHelpers.h"

FPCGElementPtr UPCGMegaPlantCarveSettings::CreateElement() const
{
	return MakeShared<FPCGMegaPlantCarveElement>();
}

bool FPCGMegaPlantCarveElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMegaPlantCarveElement::ExecuteInternal);

	check(InContext);

	const UPCGMegaPlantCarveSettings* InputSettings = InContext->GetInputSettings<UPCGMegaPlantCarveSettings>();
	check(InputSettings);

	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		if (const UPCGMegaPlantData* InputData = Cast<UPCGMegaPlantData>(Input.Data))
		{
			FManagedArrayCollection SourceCollection = InputData->GetCollection();

			FManagedArrayCollection OutCollection;
			SourceCollection.CopyTo(&OutCollection);

			UPCGMegaPlantData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPCGMegaPlantData>(InContext);

			auto [CarveBasis, Carve] = InputSettings->CarveSettings;
			FMegaPlantCarve::ApplyCarve(OutCollection, SourceCollection, CarveBasis, Carve);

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
