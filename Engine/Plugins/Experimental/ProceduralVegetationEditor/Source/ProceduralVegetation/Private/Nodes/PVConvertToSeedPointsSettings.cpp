// Copyright Epic Games, Inc. All Rights Reserved.

#include "Nodes/PVConvertToSeedPointsSettings.h"

#include "PCGContext.h"
#include "DataTypes/PVGrowthData.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGPointData.h"
#include "Facades/PVPointFacade.h"

#define LOCTEXT_NAMESPACE "PVConvertToSeedPointsSettings"

FPCGDataTypeIdentifier UPVConvertToSeedPointsSettings::GetInputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPCGDataTypeInfoPoint::AsId() };
}

FPCGDataTypeIdentifier UPVConvertToSeedPointsSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowth::AsId() };
}

FPCGElementPtr UPVConvertToSeedPointsSettings::CreateElement() const
{
	return MakeShared<FPVConvertToSeedPointsElement>();
}

bool FPVConvertToSeedPointsElement::ExecuteInternal(FPCGContext* InContext) const
{
	check(InContext);

	const UPVConvertToSeedPointsSettings* Settings = InContext->GetInputSettings<UPVConvertToSeedPointsSettings>();
	check(Settings);
	
	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		if(const UPCGPointData* InputData = Cast<UPCGPointData>(Input.Data))
		{
			FManagedArrayCollection OutCollection;
			UPVGrowthData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVGrowthData>(InContext);
			
			FPVConvertToSeedPointImplementation::FillCollection(OutCollection, Settings->Params, InputData);
			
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

#undef LOCTEXT_NAMESPACE
