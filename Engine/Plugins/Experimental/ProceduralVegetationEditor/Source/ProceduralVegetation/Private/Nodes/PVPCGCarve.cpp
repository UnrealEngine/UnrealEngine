// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVPCGCarve.h"
#include "PVPCGData.h"
#include "Data/PCGBasePointData.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PCGSettingsHelpers.h"

FPCGElementPtr UPVPCGCarveSettings::CreateElement() const
{
	return MakeShared<FPVPCGCarveElement>();
}

bool FPVPCGCarveElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVPCGCarveElement::ExecuteInternal);

	check(InContext);

	const UPVPCGCarveSettings* InputSettings = InContext->GetInputSettings<UPVPCGCarveSettings>();
	check(InputSettings);

	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		if (const UPVPCGData* InputData = Cast<UPVPCGData>(Input.Data))
		{
			FManagedArrayCollection SourceCollection = InputData->GetCollection();

			FManagedArrayCollection OutCollection;
			SourceCollection.CopyTo(&OutCollection);

			UPVPCGData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVPCGData>(InContext);

			auto [CarveBasis, Carve] = InputSettings->CarveSettings;
			FPVCarve::ApplyCarve(OutCollection, SourceCollection, CarveBasis, Carve);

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
