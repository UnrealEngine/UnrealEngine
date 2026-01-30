// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGrowerPhyllotaxySettings.h"
#include "DataTypes/PVGrowthData.h"
#include "Data/PCGBasePointData.h"
#include "DataTypes/PVGrowerSettingsData.h"
#include "Helpers/PCGSettingsHelpers.h"

#define LOCTEXT_NAMESPACE "PVPhyllotaxySettings"

#if WITH_EDITOR
FText UPVGrowerPhyllotaxySettings::GetDefaultNodeTitle() const
{ 
	return LOCTEXT("NodeTitle", "Grower Phyllotaxy Settings"); 
}
#endif

FPCGDataTypeIdentifier UPVGrowerPhyllotaxySettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerPhyllotaxy::AsId() };
}

FPCGElementPtr UPVGrowerPhyllotaxySettings::CreateElement() const
{
	return MakeShared<FPVGrowerPhyllotaxyElement>();
}

bool FPVGrowerPhyllotaxyElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVPhylotaxyElement::Execute);

	check(InContext);

	const UPVGrowerPhyllotaxySettings* Settings = InContext->GetInputSettings<UPVGrowerPhyllotaxySettings>();
	check(Settings);
	
	UPVGrowerPhyllotaxyData* OutData = FPCGContext::NewObject_AnyThread<UPVGrowerPhyllotaxyData>(InContext);
	OutData->Params =  Settings->PhyllotaxyParams;

	InContext->OutputData.TaggedData.Emplace(OutData);
	
	return true;
}

#undef LOCTEXT_NAMESPACE