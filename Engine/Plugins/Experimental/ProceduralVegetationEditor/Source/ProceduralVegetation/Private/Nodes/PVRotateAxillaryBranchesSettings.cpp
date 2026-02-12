// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVRotateAxillaryBranchesSettings.h"
#include "DataTypes/PVData.h"
#include "DataTypes/PVGrowthData.h"
#include "Data/PCGBasePointData.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PCGSettingsHelpers.h"

#define LOCTEXT_NAMESPACE "PVRotateAxillaryBranchesSettings"

#if WITH_EDITOR
FText UPVRotateAxillaryBranchesSettings::GetDefaultNodeTitle() const
{ 
	return LOCTEXT("NodeTitle", "RotateAxillaryBranches"); 
}

FText UPVRotateAxillaryBranchesSettings::GetNodeTooltipText() const
{ 
	return LOCTEXT("NodeTooltip", 
		"Rotates the axillary branches around the apical direction of its parent branch."
		"\n\nPress Ctrl + L to lock/unlock node output"
	); 
}
#endif

FPCGDataTypeIdentifier UPVRotateAxillaryBranchesSettings::GetInputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowth::AsId() };
}

FPCGDataTypeIdentifier UPVRotateAxillaryBranchesSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowth::AsId() };
}

FPCGElementPtr UPVRotateAxillaryBranchesSettings::CreateElement() const
{
	return MakeShared<FPVRotateAxillaryBranchesElement>();
}

bool FPVRotateAxillaryBranchesElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVRotateAxillaryBranchesElement::Execute);

	check(InContext);

	const UPVRotateAxillaryBranchesSettings* Settings = InContext->GetInputSettings<UPVRotateAxillaryBranchesSettings>();
	check(Settings);

	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		if (const UPVGrowthData* InputData = Cast<UPVGrowthData>(Input.Data))
		{
			FManagedArrayCollection OutCollection = InputData->GetCollection();

			UPVGrowthData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVGrowthData>(InContext);

			FPVRotateAxillaryBranches::ApplyRotateAxillaryBranches(Settings->RotateAxillaryBranchesParams, OutCollection);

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