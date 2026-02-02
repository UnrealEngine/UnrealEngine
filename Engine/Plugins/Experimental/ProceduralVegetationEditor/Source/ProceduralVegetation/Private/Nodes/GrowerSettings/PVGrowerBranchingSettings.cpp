// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGrowerBranchingSettings.h"
#include "DataTypes/PVGrowthData.h"
#include "Data/PCGBasePointData.h"
#include "DataTypes/PVGrowerSettingsData.h"
#include "Helpers/PCGSettingsHelpers.h"

#define LOCTEXT_NAMESPACE "PVGrowerBranchingSettings"

#if WITH_EDITOR
FText UPVGrowerBranchingSettings::GetDefaultNodeTitle() const
{ 
	return LOCTEXT("NodeTitle", "Grower Branching Settings"); 
}
#endif

FString UPVGrowerBranchingSettings::GetAdditionalTitleInformation() const
{
	return ParamsWithTargets.Targets.ToString();
}

FPCGDataTypeIdentifier UPVGrowerBranchingSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerBranching::AsId() };
}

FPCGElementPtr UPVGrowerBranchingSettings::CreateElement() const
{
	return MakeShared<FPVGrowerBranchingElement>();
}

bool FPVGrowerBranchingElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVGrowerBranchingElement::Execute);

	check(InContext);

	const UPVGrowerBranchingSettings* Settings = InContext->GetInputSettings<UPVGrowerBranchingSettings>();
	check(Settings);
	
	UPVGrowerBranchingData* OutData = FPCGContext::NewObject_AnyThread<UPVGrowerBranchingData>(InContext);
	OutData->ParamsWithTargets =  Settings->ParamsWithTargets;

	InContext->OutputData.TaggedData.Emplace(OutData);
	
	return true;
}

#undef LOCTEXT_NAMESPACE