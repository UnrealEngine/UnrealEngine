// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/PropertyViewer/SFieldName.h"

#include "Application/SlateApplicationBase.h"
#include "UObject/UnrealType.h"
#include "UObject/Class.h"
#if WITH_EDITOR
#include "EdGraphSchema_K2.h"
#endif
#include "Widgets/PropertyViewer/SFieldIcon.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"


#define LOCTEXT_NAMESPACE "SFieldName"

namespace UE::PropertyViewer
{

void SFieldName::Construct(const FArguments& InArgs, const UClass* Class)
{
	check(Class);

	TSharedPtr<SWidget> Icon;
	if (InArgs._bShowIcon)
	{
		Icon = SNew(SFieldIcon, Class)
			.OverrideColorSettings(InArgs._OverrideIconColorSettings);
	}

	FText DisplayName;
	if (InArgs._OverrideDisplayName.IsSet())
	{
		DisplayName = InArgs._OverrideDisplayName.GetValue();
	}
	else
	{
#if WITH_EDITORONLY_DATA
		DisplayName = InArgs._bSanitizeName ? Class->GetDisplayNameText() : FText::FromName(Class->GetFName());
#else
		DisplayName = FText::FromName(Class->GetFName());
#endif
	}

	Field = Class;
	Construct(InArgs, DisplayName, Icon);
}


void SFieldName::Construct(const FArguments& InArgs, const UScriptStruct* Struct)
{
	check(Struct);

	TSharedPtr<SWidget> Icon;
	if (InArgs._bShowIcon)
	{
		Icon = SNew(SFieldIcon, Struct)
			.OverrideColorSettings(InArgs._OverrideIconColorSettings);
	}

	FText DisplayName;
	if (InArgs._OverrideDisplayName.IsSet())
	{
		DisplayName = InArgs._OverrideDisplayName.GetValue();
	}
	else
	{
#if WITH_EDITORONLY_DATA
		DisplayName = InArgs._bSanitizeName ? Struct->GetDisplayNameText() : FText::FromName(Struct->GetFName());
#else
		DisplayName = FText::FromName(Struct->GetFName());
#endif
	}

	Field = Struct;
	Construct(InArgs, DisplayName, Icon);
}


void SFieldName::Construct(const FArguments& InArgs, const FProperty* Property)
{
	check(Property);

	TSharedPtr<SWidget> Icon;
	if (InArgs._bShowIcon)
	{
		Icon = SNew(SFieldIcon, Property)
			.OverrideColorSettings(InArgs._OverrideIconColorSettings);
	}
	
	FText DisplayName;
	if (InArgs._OverrideDisplayName.IsSet())
	{
		DisplayName = InArgs._OverrideDisplayName.GetValue();
	}
	else
	{
#if WITH_EDITORONLY_DATA
		DisplayName = InArgs._bSanitizeName ? Property->GetDisplayNameText() : FText::FromName(Property->GetFName());
#else
		DisplayName = FText::FromName(Property->GetFName());
#endif
	}

	Field = Property;
	Construct(InArgs, DisplayName, Icon);
}


void SFieldName::Construct(const FArguments& InArgs, const UFunction* Function)
{
	check(Function);

	TSharedPtr<SWidget> Icon;
	if (InArgs._bShowIcon)
	{
		Icon = SNew(SFieldIcon, Function)
			.OverrideColorSettings(InArgs._OverrideIconColorSettings);
	}

	FText DisplayName;
	if (InArgs._OverrideDisplayName.IsSet())
	{
		DisplayName = InArgs._OverrideDisplayName.GetValue();
	}
	else
	{
#if WITH_EDITORONLY_DATA
		DisplayName = InArgs._bSanitizeName ? Function->GetDisplayNameText() : FText::FromName(Function->GetFName());
#else
		DisplayName = FText::FromName(Function->GetFName());
#endif
	}

	Field = Function;
	Construct(InArgs, DisplayName, Icon);
}


void SFieldName::Construct(const FArguments& InArgs, const FText& DisplayName, TSharedPtr<SWidget> Icon)
{
	if (Icon)
	{
		ChildSlot
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Center)
			[
				Icon.ToSharedRef()
			]
			+ SHorizontalBox::Slot()
			.Padding(4.0f)
			[
				SAssignNew(NameBlock, STextBlock)
				.Text(DisplayName)
				.HighlightText(InArgs._HighlightText)
				.ToolTipText(GetToolTipText())
			]
		];
	}
	else
	{
		ChildSlot
		[
			SAssignNew(NameBlock, STextBlock)
			.Text(DisplayName)
			.HighlightText(InArgs._HighlightText)
			.ToolTipText(GetToolTipText())
		];
	}
}


void SFieldName::SetHighlightText(TAttribute<FText> InHighlightText)
{
	if (NameBlock)
	{
		NameBlock->SetHighlightText(MoveTemp(InHighlightText));
	}
}

#if WITH_EDITORONLY_DATA
FString GetDisplayTypeName(const FProperty* Property)
{
	if (Property == nullptr)
	{
		return FString();
	}

#if WITH_EDITOR
	FEdGraphPinType PinType;
	const UEdGraphSchema_K2* Schema = GetDefault<UEdGraphSchema_K2>();
	if (Schema != nullptr && Schema->ConvertPropertyToPinType(Property, PinType))
	{
		return UEdGraphSchema_K2::TypeToText(PinType).ToString();
	}
#endif

	FString ExtendedTypeText;
	const FString TypeText = Property->GetCPPType(&ExtendedTypeText);
	return TypeText + ExtendedTypeText;
}
#endif // WITH_EDITORONLY_DATA
FText SFieldName::GetToolTipText() const
{
#if WITH_EDITORONLY_DATA
	if (FProperty* PropertyPtr = Field.Get<FProperty>())
	{
		const FText Detail = FText::FormatOrdered(LOCTEXT("PropertyTooltip", "Property: {0} {1}")
			, FText::FromString(GetDisplayTypeName(PropertyPtr))
			, FText::FromString(PropertyPtr->GetName()));
		// Prepend the doc comment only when present, otherwise the tooltip starts with a blank line.
		const FText Doc = PropertyPtr->GetToolTipText();
		return Doc.IsEmpty() ? Detail : FText::FormatOrdered(LOCTEXT("DocAndDetail", "{0}\n{1}"), Doc, Detail);
	}
	if (UFunction* FunctionPtr = Field.Get<UFunction>())
	{
		const FProperty* ReturnType = FunctionPtr->GetReturnProperty();
		const FText Detail = FText::FormatOrdered(LOCTEXT("FunctionTooltip", "Function: {0}\nReturns: {1}")
			, FText::FromString(FunctionPtr->GetName())
			, (ReturnType ? FText::FromString(GetDisplayTypeName(ReturnType)) : FText::GetEmpty()));
		const FText Doc = FunctionPtr->GetToolTipText();
		return Doc.IsEmpty() ? Detail : FText::FormatOrdered(LOCTEXT("DocAndDetail", "{0}\n{1}"), Doc, Detail);
	}
	if (UField* FieldPtr = Field.Get<UField>())
	{
		const FText Detail = FText::FormatOrdered(LOCTEXT("FieldTooltip", "Type: {0}")
			, FText::FromString(FieldPtr->GetName()));
		const FText Doc = FieldPtr->GetToolTipText();
		return Doc.IsEmpty() ? Detail : FText::FormatOrdered(LOCTEXT("DocAndDetail", "{0}\n{1}"), Doc, Detail);
	}
#endif
	return FText::GetEmpty();
}

} //namespace

#undef LOCTEXT_NAMESPACE