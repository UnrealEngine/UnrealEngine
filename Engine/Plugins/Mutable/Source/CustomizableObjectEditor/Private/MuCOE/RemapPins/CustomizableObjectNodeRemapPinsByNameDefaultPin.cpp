// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/RemapPins/CustomizableObjectNodeRemapPinsByNameDefaultPin.h"

#include "EdGraph/EdGraphPin.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CustomizableObjectNodeRemapPinsByNameDefaultPin)


void UCustomizableObjectNodeRemapPinsByNameDefaultPin::RemapPins(const UCustomizableObjectNode& Node, const TArray<UEdGraphPin*>& OldPins, const TArray<UEdGraphPin*>& NewPins, TMap<UEdGraphPin*, UEdGraphPin*>& PinsToRemap, TArray<UEdGraphPin*>& PinsToOrphan)
{
	Super::RemapPins(Node, OldPins, NewPins, PinsToRemap, PinsToOrphan);

	if (DefaultPin && DefaultPin->LinkedTo.Num() && !PinsToRemap.Contains(DefaultPin))
	{
		for (UEdGraphPin* NewPin : NewPins)
		{
			if (NewPin->Direction == EGPD_Output && NewPin->PinType == DefaultPin->PinType)
			{
				PinsToRemap.Add(DefaultPin, NewPin);
				break;
			}
		}

		// The byname pass may have added the default pin to the to orphan set but we are remapping it.
		PinsToOrphan.Remove(DefaultPin); 
	}
}

