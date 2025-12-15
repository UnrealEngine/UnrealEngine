// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GraphEditAction.h"
#include "EdGraph/EdGraphPin.h"
#include "Widgets/Input/SComboBox.h"

template <typename ItemType> class SListView;

class UCustomizableObjectNode;
struct FEdGraphPinReference;
struct FGuid;


class SMutablePinTypeSelector : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMutablePinTypeSelector) {}
	SLATE_ARGUMENT(FEdGraphPinReference, PinReference)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	
private:
	
	FName GetInitiallySelectedPinType() const;
	bool ShouldVariableTypePropertyBeEnabled() const;
	TSharedRef<SWidget> OnGenerateVariableTypeRow(FName Type);
	void OnTypeDropdownSelectionChange(FName NewTypeName, ESelectInfo::Type Arg) const;
	TSharedRef<SWidget> GenerateCurrentSelectedTypeWidget();

	
	FEdGraphPinReference PinReference;

	TArray<FName> AllowedPinTypes;
	
	/** Weak pointer to the Customizable Object node that contains the pin */
	TWeakObjectPtr<UCustomizableObjectNode> PinOwner;
};