// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGrowerLateralSettings.h"
#include "DataTypes/PVGrowthData.h"
#include "Data/PCGBasePointData.h"
#include "DataAssets/ProceduralVegetationGrowerPreset.h"
#include "DataTypes/PVGrowerSettingsData.h"
#include "Helpers/PCGSettingsHelpers.h"
#include "Implementations/PVGrower.h"

#define LOCTEXT_NAMESPACE "PVGrowerLateralSettings"

#if WITH_EDITOR
FText UPVGrowerLateralSettings::GetDefaultNodeTitle() const
{ 
	return LOCTEXT("NodeTitle", "Grower Lateral Settings"); 
}
#endif

void UPVGrowerLateralSettings::OnPresetChanged()
{
	if (Preset)
	{
		Params = Preset->GrowthParams.LateralParams;
	}
}
FPCGDataTypeIdentifier UPVGrowerLateralSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerLateral::AsId() };
}

FPCGElementPtr UPVGrowerLateralSettings::CreateElement() const
{
	return MakeShared<FPVGrowerLateralElement>();
}

bool FPVGrowerLateralElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVGrowerLateralElement::Execute);

	check(InContext);

	const UPVGrowerLateralSettings* Settings = InContext->GetInputSettings<UPVGrowerLateralSettings>();
	check(Settings);
	
	UPVGrowerLateralData* OutData = FPCGContext::NewObject_AnyThread<UPVGrowerLateralData>(InContext);
	OutData->Params =  Settings->Params;

	InContext->OutputData.TaggedData.Emplace(OutData);
	
	return true;
}

#undef LOCTEXT_NAMESPACE