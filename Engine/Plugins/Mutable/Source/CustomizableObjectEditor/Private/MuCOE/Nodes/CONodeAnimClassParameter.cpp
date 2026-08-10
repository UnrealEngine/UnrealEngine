// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CONodeAnimClassParameter.h"

#include "MuCO/CustomizableObjectCustomVersion.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CONodeAnimClassParameter)

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


void UCONodeAnimClassParameter::BackwardsCompatibleFixup(int32 CustomizableObjectCustomVersion)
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


FName UCONodeAnimClassParameter::GetCategory() const
{
	return UEdGraphSchema_CustomizableObject::PC_AnimClass;
}

#undef LOCTEXT_NAMESPACE
