// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Variables/SVariablePickerCombo.h"
#include "SVariablePicker.h"
#include "UncookedOnlyUtils.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"
#include "Framework/Application/SlateApplication.h"

#define LOCTEXT_NAMESPACE "SVariablePickerCombo"

namespace UE::UAF::Editor
{

void SVariablePickerCombo::Construct(const FArguments& InArgs)
{
	OnGetVariableReferenceDelegate = InArgs._OnGetVariableReference;
	OnGetVariableTypeDelegate = InArgs._OnGetVariableType;
	VariableName = InArgs._VariableName;
	VariableTooltip = InArgs._VariableTooltip;

	FOnVariablePicked OnVariablePicked = InArgs._PickerArgs.OnVariablePicked;
	FOnSubPropertyVariablePicked OnSubPropertyVariablePicked = InArgs._PickerArgs.OnSubPropertyVariablePicked;

	PickerArgs = InArgs._PickerArgs;

	PickerArgs.OnVariablePicked = FOnVariablePicked::CreateSPLambda(this, [this, OnVariablePicked](const FAnimNextSoftVariableReference& InVariableReference, const FAnimNextParamType& InType)
	{
		FSlateApplication::Get().DismissAllMenus();

		// Forward to the original delegate
		OnVariablePicked.ExecuteIfBound(InVariableReference, InType);

		RequestRefresh();
	});

	// A bound delegate makes the picker offer None, so only forward one the caller handles.
	if (InArgs._PickerArgs.OnVariableCleared.IsBound())
	{
		PickerArgs.OnVariableCleared = FSimpleDelegate::CreateSPLambda(this, [this, OnVariableCleared = InArgs._PickerArgs.OnVariableCleared]()
		{
			FSlateApplication::Get().DismissAllMenus();
			OnVariableCleared.ExecuteIfBound();
			RequestRefresh();
		});
	}

	// A bound delegate makes the picker offer struct members, so only forward one the caller handles.
	if (OnSubPropertyVariablePicked.IsBound())
	{
		PickerArgs.OnSubPropertyVariablePicked = FOnSubPropertyVariablePicked::CreateSPLambda(this, [this, OnSubPropertyVariablePicked](const FAnimNextSoftVariableReference& InTopVarRef, const TArray<FName>& InSubPropertyPath, const FAnimNextParamType& InLeafType)
		{
			FSlateApplication::Get().DismissAllMenus();

			// Forward to the original delegate
			OnSubPropertyVariablePicked.ExecuteIfBound(InTopVarRef, InSubPropertyPath, InLeafType);

			RequestRefresh();
		});
	}

	PickerArgs.bFocusSearchWidget = true;

	ChildSlot
	[
		SNew(SComboButton)
		.ToolTipText_Lambda([this]()
		{
			return CachedVariableNameTooltipText;
		})
		.OnGetMenuContent_Lambda([this]()
		{
			return
				SNew(SVariablePicker)
				.Args(PickerArgs);
		})
		.ButtonContent()
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Center)
			.Padding(0.0f, 2.0f, 2.0f, 2.0f)
			[
				SNew(SImage)
				.Image_Lambda([this]()
				{
					return Icon;
				})
				.ColorAndOpacity_Lambda([this]()
				{
					return IconColor;
				})
			]
			+SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Left)
			.Padding(0.0f, 2.0f, 0.0f, 2.0f)
			[
				SNew(STextBlock)
				.TextStyle(&FCoreStyle::Get().GetWidgetStyle<FTextBlockStyle>("SmallText"))
				.Text_Lambda([this]()
				{
					return CachedVariableNameText;
				})
			]
			+SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(4.0f, 2.0f, 0.0f, 2.0f)
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.Warning"))
				.ToolTipText_Lambda([this]()
				{
					return CachedTypeWarningText;
				})
				.Visibility_Lambda([this]()
				{
					return CachedTypeWarningText.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
				})
			]
		]
	];

	RequestRefresh();
}

void SVariablePickerCombo::RequestRefresh()
{
	if(!bRefreshRequested)
	{
		bRefreshRequested = true;
		RegisterActiveTimer(1.0f/60.0f, FWidgetActiveTimerDelegate::CreateLambda([this](double InCurrentTime, float InDeltaTime)
		{
			if(OnGetVariableReferenceDelegate.IsBound())
			{
				CachedVariableReference = OnGetVariableReferenceDelegate.Execute();
			}

			if(OnGetVariableTypeDelegate.IsBound())
			{
				VariableType = OnGetVariableTypeDelegate.Execute();
			}

			CachedVariableNameText = VariableName.IsSet() ? VariableName.Get() : FText::FromName(CachedVariableReference.GetName());
			CachedVariableNameTooltipText = VariableTooltip.IsSet() ? VariableTooltip.Get() : FText::Format(LOCTEXT("VariableTooltipFormat", "{0}\n{1}"), FText::FromName(CachedVariableReference.GetName()), FText::FromString(CachedVariableReference.GetSoftObjectPath().ToString()));
			PinType = UncookedOnly::FUtils::GetPinTypeFromParamType(VariableType);
			Icon = FBlueprintEditorUtils::GetIconFromPin(PinType, true);
			IconColor = GetDefault<UEdGraphSchema_K2>()->GetPinTypeColor(PinType);
			CachedTypeWarningText = MakeTypeWarningText(PickerArgs, VariableType);

			bRefreshRequested = false;
			return EActiveTimerReturnType::Stop;
		}));
	}
}

FText SVariablePickerCombo::MakeTypeWarningText(const FVariablePickerArgs& InPickerArgs, const FAnimNextParamType& InVariableType)
{
	if (!InVariableType.IsValid() || InPickerArgs.IsTypeCompatible(InVariableType))
	{
		return FText::GetEmpty();
	}

	TArray<FString> AllowedTypeNames;
	for (const FAnimNextParamType& AllowedType : InPickerArgs.CompatibleTypes)
	{
		AllowedTypeNames.Add(AllowedType.ToString());
	}

	return FText::Format(LOCTEXT("TypeMismatchWarning", "This variable is {0}, but this field only accepts {1}. Pick a matching variable."),
		FText::FromString(InVariableType.ToString()),
		FText::FromString(FString::Join(AllowedTypeNames, TEXT(", "))));
}

}

#undef LOCTEXT_NAMESPACE