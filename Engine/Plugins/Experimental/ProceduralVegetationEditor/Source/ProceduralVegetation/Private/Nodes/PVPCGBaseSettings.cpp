// Copyright Epic Games, Inc. All Rights Reserved.

#include "Nodes/PVPCGBaseSettings.h"
#include "PCGContext.h"
#include "Helpers/PCGHelpers.h"
#include "PVPCGData.h"
#include "PCGData.h"

TArray<FPCGPinProperties> UPVPCGBaseSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;

	FPCGPinProperties& Pin = Properties.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, EPCGDataType::Any);
	Pin.SetRequiredPin();
	Pin.SetAllowMultipleConnections(false);
	Pin.bAllowMultipleData = false;

	return Properties;
}

TArray<FPCGPinProperties> UPVPCGBaseSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;

	FPCGPinProperties& Pin = Properties.Emplace_GetRef(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Any);
	Pin.SetAllowMultipleConnections(true);
	Pin.bAllowMultipleData = false;

	return Properties;
}

FPCGElementPtr UPVPCGBaseSettings::CreateElement() const
{
	return MakeShared<FPVPCGBaseElement>();
}

void FPVPCGBaseElement::PostExecuteInternal(FPCGContext* InContext) const
{
	IPCGElement::PostExecuteInternal(InContext);

#if WITH_EDITOR
	const UPVPCGBaseSettings* Settings = InContext->GetInputSettings<UPVPCGBaseSettings>();
	check(Settings);

	for (FPCGTaggedData& OutputData : InContext->OutputData.TaggedData)
	{
		if (OutputData.Data && OutputData.Data.IsA<UPVPCGData>())
		{
			if (const UPVPCGData* ProceduralVegetationData = Cast<UPVPCGData>(OutputData.Data))
			{
				ProceduralVegetationData->SetRenderType(Settings->GetRenderType());

#if PV_SHOW_DEBUG_VISUALIZATION
				ProceduralVegetationData->SetDebugSettings(Settings->GetDebugVisualizationSettings());
#endif
			}
		}
	}
#endif
}

bool FPVPCGBaseElement::ExecuteInternal(FPCGContext* Context) const
{
	return true;
}