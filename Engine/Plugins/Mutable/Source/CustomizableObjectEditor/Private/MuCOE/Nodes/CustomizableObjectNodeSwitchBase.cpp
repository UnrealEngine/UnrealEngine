// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CustomizableObjectNodeSwitchBase.h"

#include "MuCO/CustomizableObjectCustomVersion.h"
#include "MuCOE/CustomizableObjectPin.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "MuCOE/GraphTraversal.h"
#include "MuCOE/Nodes/CustomizableObjectNodeEnumParameter.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CustomizableObjectNodeSwitchBase)

class UCustomizableObjectNodeRemapPins;

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"



void UCustomizableObjectNodeSwitchBase::PinConnectionListChanged(UEdGraphPin* Pin)
{
	if (Pin == SwitchParameterPinReference.Get())
	{
		LinkPostEditChangePropertyDelegate(*Pin);
	}

	Super::PinConnectionListChanged(Pin);
}


void UCustomizableObjectNodeSwitchBase::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	const UEdGraphSchema_CustomizableObject* Schema = GetDefault<UEdGraphSchema_CustomizableObject>();
	
	CustomCreatePin(EGPD_Output, GetCategory(), FName(UEdGraphSchema_CustomizableObject::GetPinCategoryName(GetCategory()).ToString()), UEdGraphSchema_CustomizableObject::GetPinCategoryFriendlyName(GetCategory()));

	UEdGraphPin* OldEnumPin = SwitchParameterPinReference.Get();
	SwitchParameterPinReference = CustomCreatePin(EGPD_Input, Schema->PC_Enum, TEXT("Switch Parameter"), LOCTEXT("SwitchParameter", "Switch Parameter"));

	SwitchPins.Empty();	
	if (OldEnumPin) // May be null the first time the node is created.
	{
		if (const UEdGraphPin* LinkedPin = FollowInputPin(*OldEnumPin))
		{
			if (UCustomizableObjectNodeEnumParameter* EnumNode = Cast<UCustomizableObjectNodeEnumParameter>(LinkedPin->GetOwningNode()))
			{
				for (int i = 0; i < EnumNode->Values.Num(); ++i)
				{
					const FString OptionName = EnumNode->Values[i].Name;
					SwitchPins.Add(CustomCreatePin(EGPD_Input, GetCategory(), FName(*OptionName), FText::FromString(OptionName)));
				}
			}
		}
	}
}


FText UCustomizableObjectNodeSwitchBase::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return FText::Format(LOCTEXT("Switch_Title", "{0} Switch"), UEdGraphSchema_CustomizableObject::GetPinCategoryFriendlyName(GetCategory()));
}


FLinearColor UCustomizableObjectNodeSwitchBase::GetNodeTitleColor() const
{
	return UEdGraphSchema_CustomizableObject::GetPinTypeColor(GetCategory());
}


FText UCustomizableObjectNodeSwitchBase::GetTooltipText() const
{
	return LOCTEXT("Switch_Tooltip", "Change the resulting value depending on what is currently chosen among a predefined amount of sources.");
}


void UCustomizableObjectNodeSwitchBase::EnumParameterPostEditChangeProperty(FPostEditChangePropertyDelegateParameters& Parameters)
{
	if (const UEdGraphPin* ConnectedPin = FollowInputPin(*SwitchParameterPinReference.Get()); ConnectedPin && ConnectedPin->GetOwningNode() == Parameters.Node)
	{
		Super::ReconstructNode();
	}
	else if (UCustomizableObjectNode* EnumNode = Cast<UCustomizableObjectNode>(Parameters.Node))
	{
		EnumNode->PostEditChangePropertyDelegate.RemoveDynamic(this, &UCustomizableObjectNodeSwitchBase::EnumParameterPostEditChangeProperty);
	}
}


void UCustomizableObjectNodeSwitchBase::PostPasteNode()
{
	Super::PostPasteNode();

	LinkPostEditChangePropertyDelegate(*SwitchParameterPinReference.Get());
}


void UCustomizableObjectNodeSwitchBase::BackwardsCompatibleFixup(int32 CustomizableObjectCustomVersion)
{
	Super::BackwardsCompatibleFixup(CustomizableObjectCustomVersion);

	if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::BugPinsSwitch)
	{
		SwitchParameterPinReference = FindPin(TEXT("Switch Parameter"));	
	}
	
	else if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::ChangedSwitchNodesInputPinsFriendlyNames)
	{
		const FString CategoryFriendlyName = UEdGraphSchema_CustomizableObject::GetPinCategoryFriendlyName(GetCategory()).ToString();
		const FString PinPrefix = UEdGraphSchema_CustomizableObject::GetPinCategoryName(GetCategory()).ToString() + " ";

		int32 NumOptions = 0;
		for (UEdGraphPin* Pin : GetAllNonOrphanPins())
		{
			if (Pin->GetName().StartsWith(PinPrefix))
			{
				NumOptions++;
			}
		}
		
		for (int32 ElementIndex = 0; ElementIndex < NumOptions; ++ElementIndex)
		{
			UEdGraphPin* ElementPin = FindPin(PinPrefix + FString::FromInt(ElementIndex) + TEXT(" "));

			if (ElementPin->PinFriendlyName.ToString().StartsWith(TEXT("Material")))
			{
				ElementPin->PinFriendlyName = FText::FromString(CategoryFriendlyName + TEXT(" ") + FString::FromInt(ElementIndex));
			}
		}
	}
	
	else if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::PassthroughParameter)
	{
		const FString PinPrefix = UEdGraphSchema_CustomizableObject::GetPinCategoryName(GetCategory()).ToString() + " ";

		int32 NumOptions = 0;
		for (UEdGraphPin* Pin : GetAllNonOrphanPins())
		{
			if (Pin->GetName().StartsWith(PinPrefix))
			{
				NumOptions++;
			}
		}
		
		TArray<FString> OptionNames;
		if (const UEdGraphPin* LinkedPin = FollowInputPin(*SwitchParameterPinReference.Get()))
		{
			if (UCustomizableObjectNodeEnumParameter* EnumNode = Cast<UCustomizableObjectNodeEnumParameter>(LinkedPin->GetOwningNode()))
			{
				for (int i = 0; i < EnumNode->Values.Num(); ++i)
				{
					OptionNames.Add(EnumNode->Values[i].Name);
				}
			}
		}
		
		for (int32 ElementIndex = 0; ElementIndex < NumOptions; ++ElementIndex)
		{
			UEdGraphPin* ElementPin = FindPin(PinPrefix + FString::FromInt(ElementIndex) + TEXT(" "));
			if (OptionNames.IsValidIndex(ElementIndex))
			{
				ElementPin->PinName = FName(OptionNames[ElementIndex]);
				ElementPin->PinFriendlyName = FText::FromName(ElementPin->PinName);
				SwitchPins.Add(ElementPin);
			}
			else
			{
				ElementPin->bOrphanedPin = true;
			}
		}
	}
}


void UCustomizableObjectNodeSwitchBase::PostBackwardsCompatibleFixup()
{
	Super::PostBackwardsCompatibleFixup();

	if (UEdGraphPin* SwitchPin = SwitchParameterPinReference.Get()) // New nodes execute AllocateDefaultPins after PostBackwardsCompatibleFixup.
	{
		LinkPostEditChangePropertyDelegate(*SwitchPin);
	}
}


void UCustomizableObjectNodeSwitchBase::LinkPostEditChangePropertyDelegate(const UEdGraphPin& Pin)
{
	if (LastNodeEnumParameterConnected.IsValid())
	{
		LastNodeEnumParameterConnected->PostEditChangePropertyDelegate.RemoveDynamic(this, &UCustomizableObjectNodeSwitchBase::EnumParameterPostEditChangeProperty);
	}

	if (const UEdGraphPin* ConnectedPin = FollowInputPin(Pin))
	{
		LastNodeEnumParameterConnected = Cast<UCustomizableObjectNode>(ConnectedPin->GetOwningNode());

		if (LastNodeEnumParameterConnected.IsValid())
		{
			LastNodeEnumParameterConnected->PostEditChangePropertyDelegate.AddUniqueDynamic(this, &UCustomizableObjectNodeSwitchBase::EnumParameterPostEditChangeProperty);
		}
	}

	Super::ReconstructNode();
}


FString UCustomizableObjectNodeSwitchBase::GetOutputPinName() const
{
	return FString();
}


#undef LOCTEXT_NAMESPACE

