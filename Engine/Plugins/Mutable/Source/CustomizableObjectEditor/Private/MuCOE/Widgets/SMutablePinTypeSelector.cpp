// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Widgets/SMutablePinTypeSelector.h"

#include "DetailLayoutBuilder.h"
#include "MuCOE/Nodes/CustomizableObjectNode.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"


#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


void SMutablePinTypeSelector::Construct(const FArguments& InArgs)
{
	PinReference = InArgs._PinReference;

	UEdGraphPin* Pin = PinReference.Get();
	check(Pin);
	
	if (UCustomizableObjectNode* OwningNode = Cast<UCustomizableObjectNode>(Pin->GetOwningNode()))
	{
		AllowedPinTypes = OwningNode->GetPinAllowedTypes(*Pin);
		PinOwner = MakeWeakObjectPtr(OwningNode);
	}
	else
	{
		checkNoEntry();
	}
	
	ChildSlot
	[
		SNew(SComboBox<FName>)
		.OptionsSource(&AllowedPinTypes)
		.InitiallySelectedItem(GetInitiallySelectedPinType())
		.IsEnabled(this, &SMutablePinTypeSelector::ShouldVariableTypePropertyBeEnabled)
		.OnGenerateWidget(this, &SMutablePinTypeSelector::OnGenerateVariableTypeRow)
		.OnSelectionChanged(this, &SMutablePinTypeSelector::OnTypeDropdownSelectionChange)
		.Content()
		[
			GenerateCurrentSelectedTypeWidget()
		]
	];
}


FName SMutablePinTypeSelector::GetInitiallySelectedPinType() const
{
	if (UEdGraphPin* PinPointer = PinReference.Get())
	{
		return PinPointer->PinType.PinCategory;
	}
	else 
	{
		return NAME_Name;
	}
}


bool SMutablePinTypeSelector::ShouldVariableTypePropertyBeEnabled() const
{
	return PinReference.Get()->LinkedTo.Num() == 0;
}


TSharedRef<SWidget> SMutablePinTypeSelector::OnGenerateVariableTypeRow(FName Type)
{
	const FSlateBrush* IconBrush = FAppStyle::GetBrush(TEXT("Kismet.VariableList.TypeIcon"));

	TSharedPtr<SHorizontalBox> RowWidget = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			SNew(SImage)
				.Image(IconBrush)
				.ColorAndOpacity(UEdGraphSchema_CustomizableObject::GetPinTypeColor(Type))
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(7.5f, 0.0f, 0.0f, 0.0f)
		[
			SNew(STextBlock)
				.Text(Type.IsValid() ? GetDefault<UEdGraphSchema_CustomizableObject>()->GetPinCategoryFriendlyName(Type) : FText::FromString("Invalid"))
				.Font(IDetailLayoutBuilder::GetDetailFont())
		];

	return RowWidget.ToSharedRef();
}


void SMutablePinTypeSelector::OnTypeDropdownSelectionChange(FName NewTypeName, ESelectInfo::Type Arg) const
{
	if (UEdGraphPin* Pin = PinReference.Get())
	{
		Pin->PinType.PinCategory = NewTypeName;
		
		if (TStrongObjectPtr<UCustomizableObjectNode> Node = PinOwner.Pin())
		{
			Node->ReconstructNode();
		}
	}
}


TSharedRef<SWidget> SMutablePinTypeSelector::GenerateCurrentSelectedTypeWidget()
{
	const FName InitiallySelectedPinType = GetInitiallySelectedPinType();
	check(AllowedPinTypes.Contains(InitiallySelectedPinType))
	
	return OnGenerateVariableTypeRow(InitiallySelectedPinType);
}

#undef LOCTEXT_NAMESPACE
