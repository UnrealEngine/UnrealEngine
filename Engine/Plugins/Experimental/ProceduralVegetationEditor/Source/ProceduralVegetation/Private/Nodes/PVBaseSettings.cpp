// Copyright Epic Games, Inc. All Rights Reserved.

#include "Nodes/PVBaseSettings.h"
#include "PCGContext.h"
#include "Helpers/PCGHelpers.h"
#include "DataTypes/PVData.h"
#include "PCGData.h"

UPVBaseSettings::UPVBaseSettings()
{
	if (PCGHelpers::IsNewObjectAndNotDefault(this))
	{
		
	}
}

#if WITH_EDITOR
void UPVBaseSettings::SetCurrentRenderType(TArray<EPVRenderType> InRenderTypes)
{
	CurrentRenderType = InRenderTypes;

	PostEditChange();
}
#endif

TArray<FPCGPinProperties> UPVBaseSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;

	FPCGPinProperties& Pin = Properties.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, GetInputPinTypeIdentifier());
	Pin.SetRequiredPin();
	Pin.SetAllowMultipleConnections(false);
	Pin.bAllowMultipleData = false;

	return Properties;
}

TArray<FPCGPinProperties> UPVBaseSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;

	FPCGPinProperties& Pin = Properties.Emplace_GetRef(PCGPinConstants::DefaultOutputLabel, GetOutputPinTypeIdentifier());
	Pin.SetAllowMultipleConnections(true);
	Pin.bAllowMultipleData = false;

	return Properties;
}

FPCGDataTypeIdentifier UPVBaseSettings::GetInputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ EPCGDataType::Any };
}

FPCGDataTypeIdentifier UPVBaseSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ EPCGDataType::Any };
}

FPCGElementPtr UPVBaseSettings::CreateElement() const
{
	return MakeShared<FPVBaseElement>();
}

void FPVBaseElement::PostExecuteInternal(FPCGContext* InContext) const
{
	IPCGElement::PostExecuteInternal(InContext);

#if WITH_EDITOR
	const UPVBaseSettings* Settings = InContext->GetInputSettings<UPVBaseSettings>();
	check(Settings);

	for (FPCGTaggedData& OutputData : InContext->OutputData.TaggedData)
	{
		if (OutputData.Data && OutputData.Data.IsA<UPVData>())
		{
			if (const UPVData* ProceduralVegetationData = Cast<UPVData>(OutputData.Data))
			{
				ProceduralVegetationData->SetDebugSettings(Settings->GetDebugVisualizationSettings());
			}
		}
	}
#endif
}

bool FPVBaseElement::ExecuteInternal(FPCGContext* Context) const
{
	return true;
}