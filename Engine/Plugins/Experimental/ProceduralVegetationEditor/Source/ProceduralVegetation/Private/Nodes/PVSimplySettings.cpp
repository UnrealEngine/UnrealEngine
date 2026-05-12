// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVSimplySettings.h"
#include "DataTypes/PVGrowthData.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Implementations/PVSimplifyPlantSkeleton.h"
#include "PVCommon.h"

#define LOCTEXT_NAMESPACE "PVSimplySettings"

#if WITH_EDITOR
FLinearColor UPVSimplySettings::GetNodeTitleColor() const
{
	return PV::NodeColors::PostGrowthModifiers;
}

FText UPVSimplySettings::GetCategoryOverride() const
{
	return PV::Categories::PostGrowthModifiers;
}


FText UPVSimplySettings::GetDefaultNodeTitle() const
{ 
	return LOCTEXT("NodeTitle", "Simply");
}

FText UPVSimplySettings::GetNodeTooltipText() const
{ 
	return LOCTEXT("NodeTooltip", 
		"Simplifies the plant skeleton using the \"douglas peucker\" algorithm. Points with child branches will not be removed."
		"\n\nPress Ctrl + L to lock/unlock node output"
	); 
}
#endif

FPCGDataTypeIdentifier UPVSimplySettings::GetInputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowth::AsId() };
}

FPCGDataTypeIdentifier UPVSimplySettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowth::AsId() };
}

FPCGElementPtr UPVSimplySettings::CreateElement() const
{
	return MakeShared<FPVSimplyElement>();
}

bool FPVSimplyElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVSimplyElement::Execute);

	check(InContext);

	const UPVSimplySettings* Settings = InContext->GetInputSettings<UPVSimplySettings>();
	check(Settings);

	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		if (const UPVGrowthData* InputData = Cast<UPVGrowthData>(Input.Data))
		{
			FManagedArrayCollection OutCollection = InputData->GetCollection();

			UPVGrowthData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVGrowthData>(InContext);

			if (Settings->Amount > 0.f)
			{
				PV::SimplifyPlantSkeleton(OutCollection, Settings->Amount);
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
