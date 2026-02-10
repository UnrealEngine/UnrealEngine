// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGrowerTrunkGrowthSettings.h"
#include "Data/PCGBasePointData.h"
#include "DataAssets/ProceduralVegetationGrowerPreset.h"
#include "DataTypes/PVGrowerSettingsData.h"
#include "Helpers/PCGSettingsHelpers.h"
#include "Implementations/PVGrower.h"

#define LOCTEXT_NAMESPACE "PVGrowerTrunkGrowthSettings"

#if WITH_EDITOR
FText UPVGrowerTrunkGrowthSettings::GetDefaultNodeTitle() const
{ 
	return LOCTEXT("NodeTitle", "Grower Trunk Growth Settings"); 
}
#endif

void UPVGrowerTrunkGrowthSettings::OnPresetChanged()
{
	if (Preset)
	{
		Params = Preset->GrowthParams.TrunkGrowth;
	}
}

FPCGDataTypeIdentifier UPVGrowerTrunkGrowthSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerTrunkGrowth::AsId() };
}

FPCGElementPtr UPVGrowerTrunkGrowthSettings::CreateElement() const
{
	return MakeShared<FPVGrowerTrunkGrowthElement>();
}



bool FPVGrowerTrunkGrowthElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVGrowerTrunkGrowthElement::Execute);

	check(InContext);

	const UPVGrowerTrunkGrowthSettings* Settings = InContext->GetInputSettings<UPVGrowerTrunkGrowthSettings>();
	check(Settings);
	
	UPVGrowerTrunkGrowthData* OutData = FPCGContext::NewObject_AnyThread<UPVGrowerTrunkGrowthData>(InContext);
	OutData->Params =  Settings->Params;

	InContext->OutputData.TaggedData.Emplace(OutData);
	
	return true;
}

#undef LOCTEXT_NAMESPACE