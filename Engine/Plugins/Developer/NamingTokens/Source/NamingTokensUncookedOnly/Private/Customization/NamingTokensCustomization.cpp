// Copyright Epic Games, Inc. All Rights Reserved.

#include "NamingTokensCustomization.h"

#include "NamingTokenData.h"
#include "NamingTokens.h"
#include "Utils/NamingTokenUtils.h"
#include "Utils/NamingTokensEditorUtils.h"

#include "DetailWidgetRow.h"
#include "Engine/Blueprint.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailPropertyRow.h"
#include "IPropertyUtilities.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NamingTokensCustomization"

void FNamingTokensCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow,
                                                 IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	CustomizationUtilsPtr = &CustomizationUtils;

	if (const UNamingTokens* OwningTokens = GetOwningNamingTokens())
	{
		OwningBlueprint = UBlueprint::GetBlueprintFromClass(OwningTokens->GetClass());
		if (OwningBlueprint.IsValid())
		{
			FunctionNameHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FNamingTokenData, FunctionName));
			check(FunctionNameHandle.IsValid());

			TokenKeyHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FNamingTokenData, TokenKey));
			check(TokenKeyHandle.IsValid());
		}
	}

	// If owning blueprint is null, then we may not be customizing the naming tokens directly, such as a settings object.
	// or the tokens are predefined and can't be extended in BP.
	
	HeaderRow
	.NameContent()
	[
		PropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		PropertyHandle->CreatePropertyValueWidget(/* bDisplayDefaultPropertyButtons (adds identical options) */ false)
	];
}

void FNamingTokensCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder,
	IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	const bool bShouldApplyCustomization = OwningBlueprint.IsValid();

	if (bShouldApplyCustomization)
	{
		const TArray<UFunction*> Functions = GetAvailableFunctions();
		for (const UFunction* Function : Functions)
		{
			FunctionNames.Add(MakeShared<FString>(Function->GetName()));
		}

		FString CurrentValue;
		FunctionNameHandle->GetValue(CurrentValue);

		// Default selected function
		for (const TSharedPtr<FString>& Name : FunctionNames)
		{
			if (*Name == CurrentValue)
			{
				SelectedFunctionName = Name;
				break;
			}
		}

		FunctionNameHandle->MarkHiddenByCustomization();
	}
	
	uint32 NumChildren = 0;
	PropertyHandle->GetNumChildren(NumChildren);
	
	for (uint32 ChildNum = 0; ChildNum < NumChildren; ++ChildNum)
	{
		const TSharedPtr<IPropertyHandle> ChildHandle = PropertyHandle->GetChildHandle(ChildNum);
		if (!ChildHandle.IsValid() || (bShouldApplyCustomization && ChildHandle->GetProperty() == FunctionNameHandle->GetProperty()))
		{
			continue;
		}
		ChildBuilder.AddProperty(ChildHandle.ToSharedRef());
	}

	if (!bShouldApplyCustomization)
	{
		return;
	}
	
	FDetailWidgetRow& HeaderRow = ChildBuilder.AddProperty(FunctionNameHandle.ToSharedRef()).CustomWidget();
	HeaderRow.NameContent()
	[
		FunctionNameHandle->CreatePropertyNameWidget()
	];
	HeaderRow.ValueContent()
	[
		SNew(SHorizontalBox)
		+SHorizontalBox::Slot()
		[
			SNew(SComboBox<TSharedPtr<FString>>)
			.OptionsSource(&FunctionNames)
			.OnGenerateWidget(this, &FNamingTokensCustomization::MakeComboBoxWidget)
			.OnSelectionChanged(this, &FNamingTokensCustomization::OnFunctionSelected, FunctionNameHandle)
			.InitiallySelectedItem(SelectedFunctionName)
			[
				SNew(STextBlock)
				.Text(this, &FNamingTokensCustomization::GetSelectedFunctionText)
			]
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SButton)
			[
				SNew(SImage)
				.Image(FAppStyle::Get().GetBrush("PListEditor.Button_AddToArray"))
			]
			.ButtonStyle(FAppStyle::Get(), "HoverHintOnly")
			.ToolTipText(LOCTEXT("AddFunction", "Create and assign a new function graph for evaluating tokens.\nThis requires a valid Token Key entered."))
			.OnClicked(this, &FNamingTokensCustomization::OnAddFunctionClicked)
			.IsEnabled(this, &FNamingTokensCustomization::CanAddFunction)
		]
	];
}

UNamingTokens* FNamingTokensCustomization::GetOwningNamingTokens() const
{
	if (CustomizationUtilsPtr)
	{
		const TSharedPtr<IPropertyUtilities> PropertyUtilities = CustomizationUtilsPtr->GetPropertyUtilities();
		if (PropertyUtilities.IsValid())
		{
			const TArray<TWeakObjectPtr<UObject>> ObjectsBeingCustomized = PropertyUtilities->GetSelectedObjects();

			if (ObjectsBeingCustomized.Num() == 1)
			{
				if (UNamingTokens* Tokens = Cast<UNamingTokens>(ObjectsBeingCustomized[0]))
				{
					return Tokens;
				}
			}
		}
	}
	return nullptr;
}

TArray<UFunction*> FNamingTokensCustomization::GetAvailableFunctions() const
{
	TArray<UFunction*> Result;
	if (OwningBlueprint.IsValid())
	{
		for (TFieldIterator<UFunction> It(OwningBlueprint->SkeletonGeneratedClass ?
			OwningBlueprint->SkeletonGeneratedClass : OwningBlueprint->GeneratedClass,
			EFieldIteratorFlags::IncludeSuper); It; ++It)
		{
			if (UE::NamingTokens::Utils::ValidateTokenFunction(*It))
			{
				Result.Add(*It);
			}
		}
	}

	return Result;
}

TSharedRef<SWidget> FNamingTokensCustomization::MakeComboBoxWidget(TSharedPtr<FString> InItem)
{
	return SNew(STextBlock)
		.Text(FText::FromString(*InItem));
}

void FNamingTokensCustomization::OnFunctionSelected(TSharedPtr<FString> NewValue, ESelectInfo::Type SelectInfo,
	TSharedPtr<IPropertyHandle> InFunctionNameHandle)
{
	if (NewValue.IsValid())
	{
		SelectedFunctionName = NewValue;
		InFunctionNameHandle->SetValue(*NewValue);
	}
}

FText FNamingTokensCustomization::GetSelectedFunctionText() const
{
	return SelectedFunctionName.IsValid() ? FText::FromString(*SelectedFunctionName) : FText::FromString(TEXT("Select Function"));
}

FReply FNamingTokensCustomization::OnAddFunctionClicked()
{
	if (UBlueprint* Blueprint = OwningBlueprint.Get())
	{
		FString TokenKey;
		TokenKeyHandle->GetValue(TokenKey);

		const FName NewFunctionName = UE::NamingTokens::Utils::Editor::Private::CreateNewTokenGraph(Blueprint, TokenKey);
		FunctionNameHandle->SetValue(NewFunctionName);
	}
	
	return FReply::Handled();
}

bool FNamingTokensCustomization::CanAddFunction() const
{
	FString TokenKey;
	if (TokenKeyHandle.IsValid())
	{
		TokenKeyHandle->GetValue(TokenKey);
		
		const FString BaseFunctionName = UE::NamingTokens::Utils::Editor::Private::CreateBaseTokenFunctionName(TokenKey);

		// Make sure the name isn't already being used.
		for (const TSharedPtr<FString>& FunctionName : FunctionNames)
		{
			if (FunctionName.IsValid() && **FunctionName == BaseFunctionName)
			{
				return false;
			}
		}
	}
	
	return !TokenKey.IsEmpty();
}

#undef LOCTEXT_NAMESPACE
