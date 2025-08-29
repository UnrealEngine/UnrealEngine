// Copyright Epic Games, Inc. All Rights Reserved.

#include "Nodes/PCGMegaPlantBaseSettings.h"
#include "PCGContext.h"
#include "Helpers/PCGHelpers.h"
#include "PCGMegaPlantData.h"
#include "PCGData.h"

TArray<FPCGPinProperties> UPCGMegaPlantBaseSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;

	FPCGPinProperties& Pin = Properties.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, EPCGDataType::Any);
	Pin.SetRequiredPin();
	Pin.SetAllowMultipleConnections(false);
	Pin.bAllowMultipleData = false;

	return Properties;
}

TArray<FPCGPinProperties> UPCGMegaPlantBaseSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;

	FPCGPinProperties& Pin = Properties.Emplace_GetRef(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Any);
	Pin.SetAllowMultipleConnections(true);
	Pin.bAllowMultipleData = false;

	return Properties;
}

FPCGElementPtr UPCGMegaPlantBaseSettings::CreateElement() const
{
	return MakeShared<FPCGMegaPlantBaseElement>();
}

void FPCGMegaPlantBaseElement::PostExecuteInternal(FPCGContext* InContext) const
{
	IPCGElement::PostExecuteInternal(InContext);

#if WITH_EDITOR
	const UPCGMegaPlantBaseSettings* Settings = InContext->GetInputSettings<UPCGMegaPlantBaseSettings>();
	check(Settings);

	for (FPCGTaggedData& OutputData : InContext->OutputData.TaggedData)
	{
		if (OutputData.Data && OutputData.Data.IsA<UPCGMegaPlantData>())
		{
			if (const UPCGMegaPlantData* MegaPlantData = Cast<UPCGMegaPlantData>(OutputData.Data))
			{
				MegaPlantData->SetRenderType(Settings->GetRenderType());
			}
		}
	}
#endif
}

bool FPCGMegaPlantBaseElement::ExecuteInternal(FPCGContext* Context) const
{
	return true;
}