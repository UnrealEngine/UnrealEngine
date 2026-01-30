// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGrowerAxialSettings.h"
#include "DataTypes/PVGrowthData.h"
#include "Data/PCGBasePointData.h"
#include "DataTypes/PVGrowerSettingsData.h"
#include "Helpers/PCGSettingsHelpers.h"

#define LOCTEXT_NAMESPACE "PVGrowerAxialSettings"

#if WITH_EDITOR
FText UPVGrowerAxialSettings::GetDefaultNodeTitle() const
{ 
	return LOCTEXT("NodeTitle", "Grower Axial Settings"); 
}
#endif

FPCGDataTypeIdentifier UPVGrowerAxialSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerAxial::AsId() };
}

FPCGElementPtr UPVGrowerAxialSettings::CreateElement() const
{
	return MakeShared<FPVGrowerAxialElement>();
}

bool FPVGrowerAxialElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVGrowerAxialElement::Execute);

	check(InContext);

	const UPVGrowerAxialSettings* Settings = InContext->GetInputSettings<UPVGrowerAxialSettings>();
	check(Settings);
	
	UPVGrowerAxialData* OutData = FPCGContext::NewObject_AnyThread<UPVGrowerAxialData>(InContext);
	OutData->Params =  Settings->Params;

	InContext->OutputData.TaggedData.Emplace(OutData);
	
	return true;
}

#undef LOCTEXT_NAMESPACE