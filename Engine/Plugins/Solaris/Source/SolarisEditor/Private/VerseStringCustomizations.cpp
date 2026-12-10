// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseStringCustomizations.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "DetailWidgetRow.h"

#define LOCTEXT_NAMESPACE "VersePropertyEditor"

TSharedRef<IPropertyTypeCustomization> FVerseStringCustomization::MakeInstance()
{
	return MakeShareable(new FVerseStringCustomization);
}

void FVerseStringCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	VerseStringPropertyHandle = PropertyHandle;

	static const FName NAME_MaxLength = "MaxLength";
	static const FName NAME_MultiLine = "MultiLine";

	bIsMultiLine = VerseStringPropertyHandle->GetBoolMetaData(NAME_MultiLine);
	MaxLength = VerseStringPropertyHandle->GetIntMetaData(NAME_MaxLength);

	FSlateFontInfo FontStyle = FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont"));

	if (bIsMultiLine)
	{
		HeaderRow
		.NameContent()
		[
			PropertyHandle->CreatePropertyNameWidget(PropertyHandle->GetPropertyDisplayName())
		]
		.ValueContent()
		[
			SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				[
					SNew(SMultiLineEditableTextBox)
						.Text(this, &FVerseStringCustomization::GetValueAsText)
						.Font(FontStyle)
						.SelectAllTextWhenFocused(false)
						.ClearKeyboardFocusOnCommit(false)
						.OnTextCommitted(this, &FVerseStringCustomization::OnTextCommitted)
						.MaximumLength(MaxLength)
						.SelectAllTextOnCommit(false)
						.AutoWrapText(true)
						.ModiferKeyForNewLine(EModifierKey::Shift)
						.IsReadOnly(this, &FVerseStringCustomization::IsReadOnly)
				]
		];
	}
	else
	{
		HeaderRow
		.NameContent()
		[
			PropertyHandle->CreatePropertyNameWidget(PropertyHandle->GetPropertyDisplayName())
		]
		.ValueContent()
		[
			SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				[
					SNew(SEditableTextBox)
						.Text(this, &FVerseStringCustomization::GetValueAsText)
						.Font(FontStyle)
						.SelectAllTextWhenFocused(true)
						.ClearKeyboardFocusOnCommit(false)
						.OnTextCommitted(this, &FVerseStringCustomization::OnTextCommitted)
						.MaximumLength(MaxLength)
						.SelectAllTextOnCommit(true)
						.IsReadOnly(this, &FVerseStringCustomization::IsReadOnly)
				]
		];
	}
}

void FVerseStringCustomization::OnTextCommitted(const FText& NewText, ETextCommit::Type CommitInfo)
{
	if (!VerseStringPropertyHandle->GetProperty())
	{
		return;
	}
	FText CurrentText;
	VerseStringPropertyHandle->GetValueAsFormattedText(CurrentText);

	if (!NewText.ToString().Equals(CurrentText.ToString(), ESearchCase::CaseSensitive))
	{
		VerseStringPropertyHandle->NotifyPreChange();

		VerseStringPropertyHandle->SetValueFromFormattedString(NewText.ToString());

		VerseStringPropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
		VerseStringPropertyHandle->NotifyFinishedChangingProperties();
	}
}

FText FVerseStringCustomization::GetValueAsText() const
{
	FText Text;

	if (VerseStringPropertyHandle.IsValid())
	{
		if (VerseStringPropertyHandle->GetValueAsFormattedText(Text) == FPropertyAccess::MultipleValues)
		{
			Text = LOCTEXT("MultipleValues", "Multiple Values");
		}
	}

	return Text;
}

bool FVerseStringCustomization::IsReadOnly() const
{
	return VerseStringPropertyHandle.IsValid() && VerseStringPropertyHandle->IsEditConst();
}


#undef LOCTEXT_NAMESPACE