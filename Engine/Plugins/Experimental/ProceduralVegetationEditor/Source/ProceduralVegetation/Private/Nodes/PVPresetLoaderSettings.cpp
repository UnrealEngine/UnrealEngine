// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVPresetLoaderSettings.h"
#include "PCGContext.h"
#include "DataTypes/PVGrowthData.h"
#include "ProceduralVegetationPreset.h"

#define LOCTEXT_NAMESPACE "PVPresetLoaderSettings"

#if WITH_EDITOR
FText UPVPresetLoaderSettings::GetDefaultNodeTitle() const
{ 
	return LOCTEXT("NodeTitle", "Procedural Vegetation Preset Loader"); 
}

FText UPVPresetLoaderSettings::GetNodeTooltipText() const
{	
	return LOCTEXT("NodeTitle", 
		"This should be the first node. "
		"This allows the user to load a procedural vegetation preset. "
		"A procedural vegatation preset contains data for a specie of vegetaion. "
		"It contains hormonal information, the main structure of the vegetation, data about the branches, where foliage will / can be attached, references to foliage meshes, materials to be applied"
	);
}
#endif

TArray<FPCGPinProperties> UPVPresetLoaderSettings::InputPinProperties() const
{
	return TArray<FPCGPinProperties>();
}

TArray<FPCGPinProperties> UPVPresetLoaderSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;
	if (Preset)
	{
		for (const auto& [VariantName, VariantData] : Preset->Variants)
		{
			FPCGPinProperties& Pin = Properties.Emplace_GetRef(*VariantName, GetOutputPinTypeIdentifier());
			Pin.bAllowMultipleData = false;
		}
	}

	return Properties;
}

FPCGDataTypeIdentifier UPVPresetLoaderSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowth::AsId() };
}

FPCGElementPtr UPVPresetLoaderSettings::CreateElement() const
{
	return MakeShared<FPVPresetLoaderElement>();
}

bool FPVPresetLoaderElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVPresetLoaderElement::ExecuteInternal);

	check(InContext);

	const UPVPresetLoaderSettings* Settings = InContext->GetInputSettings<UPVPresetLoaderSettings>();
	check(Settings);

	if (!Settings->Preset)
	{
		PCGLog::LogWarningOnGraph(NSLOCTEXT("PVPresetLoaderSettings", "MissingDataAsset", "Preset data asset is not set"), InContext);
		return true;
	}

	for (const auto& [VariantName, VariantData] : Settings->Preset->Variants)
	{
		UPVGrowthData* OutVariantData = FPCGContext::NewObject_AnyThread<UPVGrowthData>(InContext);
		OutVariantData->Initialize(CopyTemp(VariantData));

		FPCGTaggedData& CollectionOutput = InContext->OutputData.TaggedData.Emplace_GetRef();
		CollectionOutput.Data = OutVariantData;
		CollectionOutput.Pin = *VariantName;
	}

	return true;
}

#undef LOCTEXT_NAMESPACE