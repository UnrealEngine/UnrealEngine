// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGFilterDataBase.h"

#include "PCGCustomVersion.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "Helpers/PCGSettingsHelpers.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGFilterDataBase)

#if WITH_EDITOR
void UPCGFilterDataBaseSettings::ApplyDeprecationBeforeUpdatePins(UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins, TArray<TObjectPtr<UPCGPin>>& OutputPins)
{
	Super::ApplyDeprecationBeforeUpdatePins(InOutNode, InputPins, OutputPins);

	if (DataVersion < FPCGCustomVersion::UpdateFilterNodeOutputPins)
	{
		InOutNode->RenameOutputPin(PCGPinConstants::DefaultOutputLabel, PCGPinConstants::DefaultInFilterLabel);
	}
}

#endif // WITH_EDITOR

TArray<FPCGPinProperties> UPCGFilterDataBaseSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;
	PinProperties.Emplace(PCGPinConstants::DefaultInFilterLabel, EPCGDataType::Any);
	PinProperties.Emplace(PCGPinConstants::DefaultOutFilterLabel, EPCGDataType::Any);

	return PinProperties;
}

void PCGFilterDataBase::InitInactiveOutputPins(FPCGDataCollection& OutCollection, bool bDisableEmptyOutputs)
{
	// At the start all pins are inactive (if we want to disable empty outputs)
	// When a pin has some data, we switch the bit to 0.
	if (bDisableEmptyOutputs)
	{
		OutCollection.MarkAllOutputPinsAsInactive(/*NumPins=*/2);
	}
}

void PCGFilterDataBase::AssignPinLabelToOutput(FPCGDataCollection& OutCollection, FPCGTaggedData& OutData, bool bFilteredIn)
{
	// Implementation note: This fragilely depends on OutputPinProperties to return DefaultInFilterLabel and DefaultOutFilterLabel as index 0 and 1.
	OutData.Pin = bFilteredIn ? PCGPinConstants::DefaultInFilterLabel : PCGPinConstants::DefaultOutFilterLabel;
	OutCollection.MarkOutputPinAsActive(/*InPinIndex=*/ bFilteredIn ? 0 : 1);
}
