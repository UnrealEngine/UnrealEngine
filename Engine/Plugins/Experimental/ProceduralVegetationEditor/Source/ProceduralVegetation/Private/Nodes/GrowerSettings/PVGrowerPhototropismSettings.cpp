// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGrowerPhototropismSettings.h"
#include "DataTypes/PVGrowthData.h"
#include "Data/PCGBasePointData.h"
#include "DataTypes/PVGrowerSettingsData.h"
#include "Helpers/PCGSettingsHelpers.h"

#define LOCTEXT_NAMESPACE "PVGrowerPhototropismSettings"

#if WITH_EDITOR
FText UPVGrowerPhototropismSettings::GetDefaultNodeTitle() const
{ 
	return LOCTEXT("NodeTitle", "Grower Phototropism Settings"); 
}
#endif

FPCGDataTypeIdentifier UPVGrowerPhototropismSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerPhototropism::AsId() };
}

FPCGElementPtr UPVGrowerPhototropismSettings::CreateElement() const
{
	return MakeShared<FPVGrowerPhototropismElement>();
}

bool FPVGrowerPhototropismElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVGrowerPhototropismElement::Execute);

	check(InContext);

	const UPVGrowerPhototropismSettings* Settings = InContext->GetInputSettings<UPVGrowerPhototropismSettings>();
	check(Settings);
	
	UPVGrowerPhototropismData* OutData = FPCGContext::NewObject_AnyThread<UPVGrowerPhototropismData>(InContext);
	OutData->Params =  Settings->Params;

	InContext->OutputData.TaggedData.Emplace(OutData);
	
	return true;
}

#undef LOCTEXT_NAMESPACE