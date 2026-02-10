// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGrowerLeafGrowthSettings.h"
#include "DataTypes/PVData.h"
#include "DataTypes/PVGrowthData.h"
#include "Data/PCGBasePointData.h"
#include "DataAssets/ProceduralVegetationGrowerPreset.h"
#include "DataTypes/PVGrowerSettingsData.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PCGSettingsHelpers.h"
#include "Implementations/PVGrower.h"

#define LOCTEXT_NAMESPACE "PVGrowerLeafGrowthSettings"

#if WITH_EDITOR
FText UPVGrowerLeafGrowthSettings::GetDefaultNodeTitle() const
{ 
	return LOCTEXT("NodeTitle", "Grower Leaf Growth Settings"); 
}

FText UPVGrowerLeafGrowthSettings::GetNodeTooltipText() const
{ 
	return LOCTEXT("NodeTooltip", 
		"\n\nPress Ctrl + L to lock/unlock node output"
	); 
}
#endif

TArray<FPCGPinProperties> UPVGrowerLeafGrowthSettings::InputPinProperties() const
{
	return TArray<FPCGPinProperties>();
}

FPCGDataTypeIdentifier UPVGrowerLeafGrowthSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerLeafGrowth::AsId() };
}

FPCGElementPtr UPVGrowerLeafGrowthSettings::CreateElement() const
{
	return MakeShared<FPVGrowerLeafGrowthElement>();
}

void UPVGrowerLeafGrowthSettings::OnPresetChanged()
{
	if (Preset)
	{
		Params = Preset->GrowthParams.LeafGrowth;
	}
}



bool FPVGrowerLeafGrowthElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVGrowerLeafGrowthElement::Execute);

	check(InContext);

	const UPVGrowerLeafGrowthSettings* Settings = InContext->GetInputSettings<UPVGrowerLeafGrowthSettings>();
	check(Settings);
	
	UPVGrowerLeafGrowthData* OutData = FPCGContext::NewObject_AnyThread<UPVGrowerLeafGrowthData>(InContext);
	OutData->Params =  Settings->Params;

	InContext->OutputData.TaggedData.Emplace(OutData);
	
	return true;
}

#undef LOCTEXT_NAMESPACE