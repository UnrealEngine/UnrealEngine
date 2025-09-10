// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVPresetLoaderSettings.h"
#include "PCGContext.h"
#include "DataTypes/PVGrowthData.h"
#include "MegaSeedDataAsset.h"

TArray<FPCGPinProperties> UPVPresetLoaderSettings::InputPinProperties() const
{
	return TArray<FPCGPinProperties>();
}

TArray<FPCGPinProperties> UPVPresetLoaderSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;
	if (PresetDataAsset)
	{
		for (const auto& [VariantName, VariantData] : PresetDataAsset->Variants)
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

	if (!Settings->PresetDataAsset)
	{
		PCGLog::LogWarningOnGraph(NSLOCTEXT("PVPresetLoaderSettings", "MissingDataAsset", "Preset data asset is not set"), InContext);
		return true;
	}

	for (const auto& [VariantName, VariantData] : Settings->PresetDataAsset->Variants)
	{
		UPVGrowthData* OutVariantData = FPCGContext::NewObject_AnyThread<UPVGrowthData>(InContext);
		OutVariantData->Initialize(CopyTemp(VariantData));

		FPCGTaggedData& CollectionOutput = InContext->OutputData.TaggedData.Emplace_GetRef();
		CollectionOutput.Data = OutVariantData;
		CollectionOutput.Pin = *VariantName;
	}

	return true;
}
