// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CONodeAnimClassVariation.h"

#include "MuCO/CustomizableObjectCustomVersion.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"


void UCONodeAnimClassVariation::BackwardsCompatibleFixup(int32 CustomizableObjectCustomVersion)
{
	Super::BackwardsCompatibleFixup(CustomizableObjectCustomVersion);

	if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::AnimClassPinCategory)
	{
		for (UEdGraphPin* Pin : Pins)
		{
			if (Pin->PinType.PinCategory == UEdGraphSchema_CustomizableObject::PC_AnimClass_Passthrough)
			{
				Pin->PinType.PinCategory = UEdGraphSchema_CustomizableObject::PC_AnimClass;
			}
		}
	}
}


FName UCONodeAnimClassVariation::GetCategory() const
{
	return UEdGraphSchema_CustomizableObject::PC_AnimClass;
}
