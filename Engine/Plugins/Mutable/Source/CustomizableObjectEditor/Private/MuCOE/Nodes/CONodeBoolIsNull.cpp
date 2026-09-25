// Copyright Epic Games, Inc. All Rights Reserved.

#include "CONodeBoolIsNull.h"

#include "CustomizableObjectNodeExposePin.h"
#include "CustomizableObjectNodeMaterialParameter.h"
#include "CustomizableObjectNodeReroute.h"
#include "CustomizableObjectNodeSkeletalMeshParameter.h"
#include "CustomizableObjectNodeTexture.h"
#include "CustomizableObjectNodeTextureParameter.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "MuCOE/GraphTraversal.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CONodeBoolIsNull)

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


void UCONodeBoolIsNull::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	Super::AllocateDefaultPins(RemapPins);
	
	ResourcePin = CustomCreatePin(EGPD_Input, PinType, FName("Resource"), FText(LOCTEXT("NodeBoolIsNull_ResourcePinName","Resource")));
	
	CustomCreatePin(EGPD_Output, UEdGraphSchema_CustomizableObject::PC_Bool);
}


FText UCONodeBoolIsNull::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return FText::Format(LOCTEXT("NodeBoolIsNull_NodeTitle", "{0} Is Null"), UEdGraphSchema_CustomizableObject::GetPinCategoryFriendlyName(PinType));
}


FLinearColor UCONodeBoolIsNull::GetNodeTitleColor() const
{
	return UEdGraphSchema_CustomizableObject::GetPinTypeColor(PinType);
}


FText UCONodeBoolIsNull::GetTooltipText() const
{
	return LOCTEXT("NodeBoolIsNull_NodeTooltipText", "Returns true/false based on the value currently set for a given . Will return true if the value is not set (null) and false otherwise.");
}


bool UCONodeBoolIsNull::CanConnect(const UEdGraphPin* InInputPin, const UEdGraphPin* InOutputPin, bool& bOutIsOtherNodeBlocklisted, bool& bOutArePinsCompatible) const
{
	check(InOutputPin);
	if (UEdGraphNode* ConnectedNode = InOutputPin->GetOwningNode())
	{
		const FName OtherPinCategory = InOutputPin->PinType.PinCategory;
		
		if (ConnectedNode->IsA(UCustomizableObjectNodeSkeletalMeshParameter::StaticClass()) ||
			ConnectedNode->IsA(UCustomizableObjectNodeTextureParameter::StaticClass()) ||
			ConnectedNode->IsA(UCustomizableObjectNodeMaterialParameter::StaticClass()))
		{
			bOutIsOtherNodeBlocklisted = false;
			bOutArePinsCompatible = OtherPinCategory == PinType;
		}
		else if (ConnectedNode->IsA(UCustomizableObjectNodeReroute::StaticClass()))
		{
			bOutIsOtherNodeBlocklisted = false;
			bOutArePinsCompatible = OtherPinCategory == PinType || OtherPinCategory == UEdGraphSchema_CustomizableObject::PC_Wildcard;
		}
		else
		{
			bOutIsOtherNodeBlocklisted = true;
			bOutArePinsCompatible = OtherPinCategory == PinType;
		}
	}
	
	return bOutArePinsCompatible && !bOutIsOtherNodeBlocklisted;
}

#undef LOCTEXT_NAMESPACE
