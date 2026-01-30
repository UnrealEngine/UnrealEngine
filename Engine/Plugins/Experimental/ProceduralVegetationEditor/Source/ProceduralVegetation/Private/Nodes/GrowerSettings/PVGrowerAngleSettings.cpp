// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGrowerAngleSettings.h"
#include "DataTypes/PVGrowthData.h"
#include "Data/PCGBasePointData.h"
#include "DataTypes/PVGrowerSettingsData.h"
#include "Helpers/PCGSettingsHelpers.h"

#define LOCTEXT_NAMESPACE "PVGrowerAngleSettings"

#if WITH_EDITOR
FText UPVGrowerAngleSettings::GetDefaultNodeTitle() const
{ 
	return LOCTEXT("NodeTitle", "Grower Angle Settings"); 
}
#endif

FPCGDataTypeIdentifier UPVGrowerAngleSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerAngle::AsId() };
}

FPCGElementPtr UPVGrowerAngleSettings::CreateElement() const
{
	return MakeShared<FPVGrowerAngleElement>();
}

bool FPVGrowerAngleElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVGrowerAngleElement::Execute);

	check(InContext);

	const UPVGrowerAngleSettings* Settings = InContext->GetInputSettings<UPVGrowerAngleSettings>();
	check(Settings);
	
	UPVGrowerAngleData* OutData = FPCGContext::NewObject_AnyThread<UPVGrowerAngleData>(InContext);
	OutData->Params =  Settings->Params;

	InContext->OutputData.TaggedData.Emplace(OutData);
	
	return true;
}

#undef LOCTEXT_NAMESPACE