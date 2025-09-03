// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVPCGMegaSeedLoad.h"
#include "PCGContext.h"

TArray<FPCGPinProperties> UPVPCGMegaSeedLoadSettings::InputPinProperties() const
{
	return TArray<FPCGPinProperties>();
}

TArray<FPCGPinProperties> UPVPCGMegaSeedLoadSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;
	if (MegaSeedDataAsset)
	{
		for (const auto& [VariantName, VariantData] : MegaSeedDataAsset->Variants)
		{
			FPCGPinProperties& Pin = Properties.Emplace_GetRef(*VariantName, EPCGDataType::Any);
			Pin.bAllowMultipleData = false;
		}
	}

	return Properties;
}

FPCGElementPtr UPVPCGMegaSeedLoadSettings::CreateElement() const
{
	return MakeShared<FPVPCGMegaSeedLoadElement>();
}

bool FPVPCGMegaSeedLoadElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVPCGMegaSeedLoadElement::ExecuteInternal);

	check(InContext);

	const UPVPCGMegaSeedLoadSettings* Settings = InContext->GetInputSettings<UPVPCGMegaSeedLoadSettings>();
	check(Settings);

	if (!Settings->MegaSeedDataAsset)
	{
		PCGLog::LogWarningOnGraph(FText::FromString("MegaSeed asset is not set"), InContext);
		return true;
	}

	for (const auto& [VariantName, VariantData] : Settings->MegaSeedDataAsset->Variants)
	{
		UPVPCGData* OutVariantData = FPCGContext::NewObject_AnyThread<UPVPCGData>(InContext);
		OutVariantData->Initialize(CopyTemp(VariantData));

		FPCGTaggedData& CollectionOutput = InContext->OutputData.TaggedData.Emplace_GetRef();
		CollectionOutput.Data = OutVariantData;
		CollectionOutput.Pin = *VariantName;
	}

	return true;
}
