// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGrowerRandomAngleSettings.h"
#include "DataTypes/PVGrowthData.h"
#include "Data/PCGBasePointData.h"
#include "DataTypes/PVGrowerSettingsData.h"
#include "Helpers/PCGSettingsHelpers.h"

#define LOCTEXT_NAMESPACE "PVGrowerRandomAngleSettings"

#if WITH_EDITOR
FText UPVGrowerRandomAngleSettings::GetDefaultNodeTitle() const
{ 
	return LOCTEXT("NodeTitle", "Grower Random Angle Settings"); 
}
#endif

FString UPVGrowerRandomAngleSettings::GetAdditionalTitleInformation() const
{
	return ParamsWithTargets.Targets.ToString();
}

FPCGDataTypeIdentifier UPVGrowerRandomAngleSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerRandomAngle::AsId() };
}

FPCGElementPtr UPVGrowerRandomAngleSettings::CreateElement() const
{
	return MakeShared<FPVGrowerAngleElement>();
}

bool FPVGrowerAngleElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVGrowerAngleElement::Execute);

	check(InContext);

	const UPVGrowerRandomAngleSettings* Settings = InContext->GetInputSettings<UPVGrowerRandomAngleSettings>();
	check(Settings);
	
	UPVGrowerRandomAngleData* OutData = FPCGContext::NewObject_AnyThread<UPVGrowerRandomAngleData>(InContext);
	OutData->ParamsWithTargets =  Settings->ParamsWithTargets;

	InContext->OutputData.TaggedData.Emplace(OutData);
	
	return true;
}

#undef LOCTEXT_NAMESPACE