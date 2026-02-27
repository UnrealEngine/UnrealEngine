// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVSimplifyPlantSkeletonSettings.h"
#include "DataTypes/PVGrowthData.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Implementations/PVSimplifyPlantSkeleton.h"

#define LOCTEXT_NAMESPACE "PVSimplifyPlantSkeletonSettings"

#if WITH_EDITOR
FText UPVSimplifyPlantSkeletonSettings::GetDefaultNodeTitle() const
{ 
	return LOCTEXT("NodeTitle", "SimplifyPlantSkeleton"); 
}

FText UPVSimplifyPlantSkeletonSettings::GetNodeTooltipText() const
{ 
	return LOCTEXT("NodeTooltip", 
		"Simplifies the plant skeleton using the \"douglas peucker\" algorithm. Points with child branches will not be removed."
		"\n\nPress Ctrl + L to lock/unlock node output"
	); 
}
#endif

FPCGDataTypeIdentifier UPVSimplifyPlantSkeletonSettings::GetInputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowth::AsId() };
}

FPCGDataTypeIdentifier UPVSimplifyPlantSkeletonSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowth::AsId() };
}

FPCGElementPtr UPVSimplifyPlantSkeletonSettings::CreateElement() const
{
	return MakeShared<FPVSimplifyPlantSkeletonElement>();
}

bool FPVSimplifyPlantSkeletonElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVSimplifyPlantSkeletonElement::Execute);

	check(InContext);

	const UPVSimplifyPlantSkeletonSettings* Settings = InContext->GetInputSettings<UPVSimplifyPlantSkeletonSettings>();
	check(Settings);

	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		if (const UPVGrowthData* InputData = Cast<UPVGrowthData>(Input.Data))
		{
			FManagedArrayCollection OutCollection = InputData->GetCollection();

			UPVGrowthData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVGrowthData>(InContext);

			if (Settings->SimplificationAmount > 0.f)
			{
				PV::SimplifyPlantSkeleton(OutCollection, Settings->SimplificationAmount);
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

#undef LOCTEXT_NAMESPACE