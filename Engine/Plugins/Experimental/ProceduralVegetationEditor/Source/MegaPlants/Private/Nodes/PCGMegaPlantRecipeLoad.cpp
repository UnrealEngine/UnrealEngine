// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGMegaPlantRecipeLoad.h"
#include "PCGContext.h"

TArray<FPCGPinProperties> UPCGMegaPlantRecipeLoadSettings::InputPinProperties() const
{
	return TArray<FPCGPinProperties>();
}

TArray<FPCGPinProperties> UPCGMegaPlantRecipeLoadSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;
	if (RecipeDataAsset)
	{
		for (const auto& [VariantName, VariantData] : RecipeDataAsset->Variants)
		{
			FPCGPinProperties& Pin = Properties.Emplace_GetRef(*VariantName, EPCGDataType::Any);
			Pin.bAllowMultipleData = false;
		}
	}

	return Properties;
}

FPCGElementPtr UPCGMegaPlantRecipeLoadSettings::CreateElement() const
{
	return MakeShared<FPCGMegaPlantRecipeLoadElement>();
}

bool FPCGMegaPlantRecipeLoadElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMegaPlantRecipeLoadElement::ExecuteInternal);

	check(InContext);

	const UPCGMegaPlantRecipeLoadSettings* Settings = InContext->GetInputSettings<UPCGMegaPlantRecipeLoadSettings>();
	check(Settings);

	if (!Settings->RecipeDataAsset)
	{
		PCGLog::LogWarningOnGraph(FText::FromString("Recipe is not set"), InContext);
		return true;
	}

	for (const auto& [VariantName, VariantData] : Settings->RecipeDataAsset->Variants)
	{
		UPCGMegaPlantData* OutVariantData = FPCGContext::NewObject_AnyThread<UPCGMegaPlantData>(InContext);
		OutVariantData->Initialize(CopyTemp(VariantData));

		FPCGTaggedData& CollectionOutput = InContext->OutputData.TaggedData.Emplace_GetRef();
		CollectionOutput.Data = OutVariantData;
		CollectionOutput.Pin = *VariantName;
	}

	return true;
}
