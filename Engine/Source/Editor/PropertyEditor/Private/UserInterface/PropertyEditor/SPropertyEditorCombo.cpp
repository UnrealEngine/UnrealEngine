// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UserInterface/PropertyEditor/SPropertyEditorCombo.h"
#include "IDocumentation.h"
#include "Widgets/SToolTip.h"
#include "PropertyEditorHelpers.h"
#include "UserInterface/PropertyEditor/SPropertyComboBox.h"


#define LOCTEXT_NAMESPACE "PropertyEditor"

void SPropertyEditorCombo::GetDesiredWidth( float& OutMinDesiredWidth, float& OutMaxDesiredWidth )
{
	OutMinDesiredWidth = 125.0f;
	OutMaxDesiredWidth = 400.0f;
}

bool SPropertyEditorCombo::Supports( const TSharedRef< class FPropertyEditor >& InPropertyEditor )
{
	const TSharedRef< FPropertyNode > PropertyNode = InPropertyEditor->GetPropertyNode();
	const FProperty* Property = InPropertyEditor->GetProperty();
	int32 ArrayIndex = PropertyNode->GetArrayIndex();

	if(	((Property->IsA(FByteProperty::StaticClass()) && CastField<const FByteProperty>(Property)->Enum)
		||	Property->IsA(FEnumProperty::StaticClass())
		|| (Property->IsA(FStrProperty::StaticClass()) && Property->HasMetaData(TEXT("Enum")))
		|| !PropertyEditorHelpers::GetPropertyOptionsMetaDataKey(Property).IsNone()
		)
		&&	( ( ArrayIndex == -1 && Property->ArrayDim == 1 ) || ( ArrayIndex > -1 && Property->ArrayDim > 0 ) ) )
	{
		return true;
	}

	return false;
}

void SPropertyEditorCombo::Construct( const FArguments& InArgs, const TSharedPtr< class FPropertyEditor >& InPropertyEditor )
{
	PropertyEditor = InPropertyEditor;
	ComboArgs = InArgs._ComboArgs;

	bool bSegmentedDisplay = false;
	if (PropertyEditor.IsValid())
	{
		ComboArgs.PropertyHandle = PropertyEditor->GetPropertyHandle();
		if (ComboArgs.PropertyHandle.IsValid())
		{
			ComboArgs.PropertyHandle->SetOnPropertyResetToDefault(FSimpleDelegate::CreateSP(this, &SPropertyEditorCombo::OnResetToDefault));
			bSegmentedDisplay = ComboArgs.PropertyHandle->GetBoolMetaData(TEXT("SegmentedDisplay"));
		}
	}

	ensureMsgf(ComboArgs.PropertyHandle.IsValid() || ((ComboArgs.OnGetItems.IsBound() ^ ComboArgs.OnGetStrings.IsBound()) && ComboArgs.OnGetValue.IsBound() && ComboArgs.OnValueSelected.IsBound()), TEXT("Either PropertyEditor or ComboArgs.PropertyHandle must be set!"));

	TArray<FPropertyItem> PropertyItemList;

	if (!ComboArgs.Font.HasValidFont())
	{
		ComboArgs.Font = FAppStyle::GetFontStyle(PropertyEditorConstants::PropertyFontStyle);
	}

	GeneratePropertyItemList(PropertyItemList);

	if (bSegmentedDisplay)
	{
		ParameterTextStyle = FTextBlockStyle(FAppStyle::GetWidgetStyle<FTextBlockStyle>("NormalText"))
			.SetFont(ComboArgs.Font);
		
		SAssignNew(SegmentControl, SSegmentedControl<FString>)
			.UniformPadding(FMargin(10, 5))
			.TextStyle(&ParameterTextStyle)
			.Value(this, &SPropertyEditorCombo::GetDisplayValueAsString)
			.OnValueChanged(this, &SPropertyEditorCombo::OnSegmentedControlSelectionChanged);

		for (int ItemIndex = 0; ItemIndex < PropertyItemList.Num(); ItemIndex++)
		{
			const FPropertyItem& ComboItem = PropertyItemList[ItemIndex];
			SSegmentedControl<FString>::FScopedWidgetSlotArguments Slot = SegmentControl->AddSlot(ComboItem.Value);

			FText DisplayName = FText::FromString(ComboItem.Value);
			if (ComboItem.ToolTip && !ComboItem.ToolTip->IsEmpty())
			{
				Slot.ToolTipWidget(ComboItem.ToolTip);
			}
			else
			{
				Slot.ToolTip(DisplayName);
			}
			
			Slot
			  .HAlign(HAlign_Center)
			  .VAlign(VAlign_Center)
			  .Icon(ComboItem.Icon)
			  .Text(DisplayName);
		}
		
		ChildSlot
		[
			SegmentControl.ToSharedRef()
		];
	}
	else
	{
		SAssignNew(ComboBox, SPropertyComboBox)
			.Font( ComboArgs.Font )
			.PropertyItemList( PropertyItemList )
			.OnSelectionChanged( this, &SPropertyEditorCombo::OnComboSelectionChanged )
			.OnComboBoxOpening( this, &SPropertyEditorCombo::OnComboOpening )
			.VisibleText( this, &SPropertyEditorCombo::GetDisplayValueAsString )
			.ToolTipText( this, &SPropertyEditorCombo::GetValueToolTip )
			.ShowSearchForItemCount( ComboArgs.ShowSearchForItemCount );

		ChildSlot
		[
			ComboBox.ToSharedRef()
		];
	}

	SetEnabled( TAttribute<bool>( this, &SPropertyEditorCombo::CanEdit ) );
	SetToolTipText( TAttribute<FText>( this, &SPropertyEditorCombo::GetValueToolTip) );
}

FString SPropertyEditorCombo::GetDisplayValueAsString() const
{
	if (ComboArgs.OnGetValue.IsBound())
	{
		const FString RawValueString = ComboArgs.OnGetValue.Execute();

		if (bUsesAlternateDisplayValues)
		{
			if (const FString* DisplayValue = InternalValueToAlternateDisplayValue.Find(RawValueString))
			{
				return *DisplayValue;
			}
		}

		return RawValueString;
	}
	else if (bUsesAlternateDisplayValues)
	{
		{
			FString RawValueString;
			ComboArgs.PropertyHandle->GetValueAsFormattedString(RawValueString, PPF_None);

			if (const FString* AlternateDisplayValuePtr = InternalValueToAlternateDisplayValue.Find(RawValueString))
			{
				return *AlternateDisplayValuePtr;
			}
		}

		if (PropertyEditor.IsValid())
		{
			return PropertyEditor->GetValueAsDisplayString();
		}

		FString ValueString;
		ComboArgs.PropertyHandle->GetValueAsDisplayString(ValueString);
		return ValueString;
	}
	else
	{
		if (PropertyEditor.IsValid())
		{
			return PropertyEditor->GetValueAsString();
		}

		FString ValueString;
		ComboArgs.PropertyHandle->GetValueAsFormattedString(ValueString);
		return ValueString;
	}
}

FText SPropertyEditorCombo::GetValueToolTip() const
{
	if (bUsesAlternateDisplayValues)
	{
		FString RawValueString;
		if (ComboArgs.OnGetValue.IsBound())
		{
			RawValueString = ComboArgs.OnGetValue.Execute();
		}
		else
		{
			ComboArgs.PropertyHandle->GetValueAsFormattedString(RawValueString, PPF_None);
		}

		if (const FString* AlternateDisplayValuePtr = InternalValueToAlternateDisplayValue.Find(RawValueString))
		{
			return FText::AsCultureInvariant(*AlternateDisplayValuePtr);
		}
	}

	if (PropertyEditor.IsValid())
	{
		return PropertyEditor->GetValueAsText();
	}

	return FText();
}

void SPropertyEditorCombo::GeneratePropertyItemList(TArray<FPropertyItem>& OutPropertyItemList)
{
	bUsesAlternateDisplayValues = false;
	AlternateDisplayValueToInternalValue.Reset();
	InternalValueToAlternateDisplayValue.Reset();

	TArray<FPropertyPossibleValue> PossibleValues;

	if (ComboArgs.OnGetItems.IsBound())
	{
		ComboArgs.OnGetItems.Execute(PossibleValues);
	}
	else if (ComboArgs.OnGetStrings.IsBound())
	{
		TArray<TSharedPtr<FString>> ComboBoxStrings;
		TArray<TSharedPtr<SToolTip>> RichToolTips;
		TArray<bool> RestrictedItems;

		ComboArgs.OnGetStrings.Execute(ComboBoxStrings, RichToolTips, RestrictedItems);

		OutPropertyItemList.Reserve(OutPropertyItemList.Num() + ComboBoxStrings.Num());
		for (int32 Index = 0; Index < ComboBoxStrings.Num(); ++Index)
		{
			OutPropertyItemList.Emplace(
				ComboBoxStrings[Index] ? *ComboBoxStrings[Index] : FString(),
				nullptr,
				RichToolTips.IsValidIndex(Index) ? MoveTemp(RichToolTips[Index]) : TSharedPtr<SToolTip>(),
				RestrictedItems.IsValidIndex(Index) ? RestrictedItems[Index] : false);
		}
		return;
	}
	else
	{
		ComboArgs.PropertyHandle->GeneratePossibleValues(PossibleValues);
	}

	OutPropertyItemList.Reserve(OutPropertyItemList.Num() + PossibleValues.Num());

	for (FPropertyPossibleValue& PossibleValue : PossibleValues)
	{
		if (!PossibleValue.DisplayName.IsEmpty())
		{
			if (!bUsesAlternateDisplayValues)
			{
				bUsesAlternateDisplayValues = true;
				AlternateDisplayValueToInternalValue.Reserve(PossibleValues.Num());
				InternalValueToAlternateDisplayValue.Reserve(PossibleValues.Num());
			}

			AlternateDisplayValueToInternalValue.Emplace(PossibleValue.DisplayName.ToString(), PossibleValue.Value);
			InternalValueToAlternateDisplayValue.Emplace(MoveTemp(PossibleValue.Value), PossibleValue.DisplayName.ToString());

			OutPropertyItemList.Emplace(PossibleValue.DisplayName.ToString(), PossibleValue.Icon, MoveTemp(PossibleValue.ToolTip), PossibleValue.bRestricted);
		}
		else
		{
			OutPropertyItemList.Emplace(MoveTemp(PossibleValue.Value), PossibleValue.Icon, MoveTemp(PossibleValue.ToolTip), PossibleValue.bRestricted);
		}
	}
}

void SPropertyEditorCombo::OnComboSelectionChanged( TSharedPtr<FString> NewValue, ESelectInfo::Type SelectInfo )
{
	if ( NewValue.IsValid() )
	{
		SendToObjects( *NewValue );
	}
}

void SPropertyEditorCombo::OnSegmentedControlSelectionChanged(FString NewValue)
{
	SendToObjects(NewValue);
}

void SPropertyEditorCombo::OnResetToDefault()
{
	FString CurrentDisplayValue = GetDisplayValueAsString();
	if (ComboBox)
	{
		ComboBox->SetSelectedItem(CurrentDisplayValue);
	}
	if (SegmentControl)
	{
		SegmentControl->SetValue(CurrentDisplayValue);
	}
}

void SPropertyEditorCombo::OnComboOpening()
{
	TArray<FPropertyItem> PropertyItemList;
	GeneratePropertyItemList(PropertyItemList);

	ComboBox->SetItemList(MoveTemp(PropertyItemList));

	// try and re-sync the selection in the combo list in case it was changed since Construct was called
	// this would fail if the displayed value doesn't match the equivalent value in the combo list
	FString CurrentDisplayValue = GetDisplayValueAsString();
	ComboBox->SetSelectedItem(CurrentDisplayValue);
}

void SPropertyEditorCombo::SendToObjects( const FString& NewValue )
{
	FString Value = NewValue;
	if (bUsesAlternateDisplayValues)
	{
		if (const FString* InternalValuePtr = AlternateDisplayValueToInternalValue.Find(Value))
		{
			Value = *InternalValuePtr;
		}
	}

	if (ComboArgs.OnValueSelected.IsBound())
	{
		ComboArgs.OnValueSelected.Execute(Value);
	}
	else if (ComboArgs.PropertyHandle.IsValid())
	{
		ComboArgs.PropertyHandle->SetValueFromFormattedString(Value);
	}
}

bool SPropertyEditorCombo::CanEdit() const
{
	if (ComboArgs.PropertyHandle.IsValid())
	{
		return ComboArgs.PropertyHandle->IsEditable();
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
