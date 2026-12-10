// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UserInterface/PropertyEditor/SPropertyComboBox.h"

#include "Algo/AnyOf.h"
#include "Delegates/Delegate.h"
#include "HAL/PlatformMath.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Internationalization/Text.h"
#include "Misc/AssertionMacros.h"
#include "Templates/TypeHash.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SToolTip.h"
#include "Widgets/Text/STextBlock.h"

class SWidget;
struct FGeometry;

#define LOCTEXT_NAMESPACE "PropertyComboBox"

void SPropertyComboBox::Construct( const FArguments& InArgs )
{
	UpdateOptionsSource(InArgs._PropertyItemList);

	OnSelectionChanged = InArgs._OnSelectionChanged;
	ShowSearchForItemCount = InArgs._ShowSearchForItemCount;
	Font = InArgs._Font;

	// find the initially selected item, if any
	TSharedPtr<FString> InitiallySelectedItem;
	if (const int32* PropertyItemIndex = OptionToPropertyItemIndex.Find(InArgs._VisibleText.Get()))
	{
		SetToolTip(PropertyItemList[*PropertyItemIndex].ToolTip);

		InitiallySelectedItem = OptionsSource[*PropertyItemIndex];
	}

	TSharedRef<SWidget> Content =
		SNew(STextBlock)
		.Text_Lambda([VisibleText = InArgs._VisibleText]()
		{
			return VisibleText.IsSet() ? FText::FromString(VisibleText.Get()) : FText::GetEmpty();
		})
		.Font(Font);

	if (Algo::AnyOf(PropertyItemList, [](const FPropertyItem& PropertyItem) { return PropertyItem.Icon != nullptr; }))
	{
		Content =
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.DesiredSizeOverride(FVector2D(16.0, 16.0))
				.Image(TAttribute<const FSlateBrush*>::CreateSPLambda(this, [this, VisibleText = InArgs._VisibleText]() -> const FSlateBrush*
				{
					if (VisibleText.IsSet())
					{
						if (const int32* PropertyItemIndex = OptionToPropertyItemIndex.Find(VisibleText.Get()))
						{
							return PropertyItemList[*PropertyItemIndex].Icon;
						}
					}
					return nullptr;
				}))
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(TAttribute<FMargin>::CreateSPLambda(this, [this, VisibleText = InArgs._VisibleText]()
			{
				if (VisibleText.IsSet())
				{
					if (const int32* PropertyItemIndex = OptionToPropertyItemIndex.Find(VisibleText.Get()))
					{
						if (PropertyItemList[*PropertyItemIndex].Icon)
						{
							return FMargin(3.0f, 0.0f, 0.0f, 0.0f);
						}
					}
				}
				return FMargin();
			}))
			.VAlign(VAlign_Center)
			[
				Content
			];
	}

	SSearchableComboBox::Construct(SSearchableComboBox::FArguments()
		.Content()
		[
			Content
		]
		.OptionsSource(&OptionsSource)
		.OnGenerateWidget(this, &SPropertyComboBox::OnGenerateComboWidget)
		.OnSelectionChanged(this, &SPropertyComboBox::OnSelectionChangedInternal)
		.OnComboBoxOpening(InArgs._OnComboBoxOpening)
		.InitiallySelectedItem(InitiallySelectedItem)
		.SearchVisibility(this, &SPropertyComboBox::GetSearchVisibility)
		);
}

SPropertyComboBox::~SPropertyComboBox()
{
	if (IsOpen())
	{
		SetIsOpen(false);
	}
}

void SPropertyComboBox::SetSelectedItem( const FString& InSelectedItem )
{
	// Look for the item, due to drag and dropping of Blueprints that may not be in this list.
	if (const int32* PropertyItemIndex = OptionToPropertyItemIndex.Find(InSelectedItem))
	{
		SetToolTip(PropertyItemList[*PropertyItemIndex].ToolTip);

		SSearchableComboBox::SetSelectedItem(OptionsSource[*PropertyItemIndex]);
		return;
	}

	// Clear selection in this case
	SetToolTip(nullptr);
	SSearchableComboBox::ClearSelection();

}

void SPropertyComboBox::SetItemList(TArray<FPropertyItem> InPropertyItemList)
{
	UpdateOptionsSource(MoveTemp(InPropertyItemList));

	RefreshOptions();
}

void SPropertyComboBox::UpdateOptionsSource(TArray<FPropertyItem> InPropertyItemList)
{
	PropertyItemList = MoveTemp(InPropertyItemList);

	OptionsSource.Reset(PropertyItemList.Num());
	OptionToPropertyItemIndex.Reset();
	OptionToPropertyItemIndex.Reserve(PropertyItemList.Num());

	// If we regenerate the entries, let's make sure that the currently selected item has the same shared pointer as
	// the newly generated item with the same value, so that the generation of elements won't immediately result in a
	// value changed event (i.e. at every single `OnComboOpening`).
	TSharedPtr<FString> SelectedValue = GetSelectedItem();

	for (int32 Index = 0; Index < PropertyItemList.Num(); ++Index)
	{
		const int32 PropertyItemIndex = OptionsSource.Add(
			SelectedValue && *SelectedValue == PropertyItemList[Index].Value ?
			MoveTemp(SelectedValue).ToSharedRef() :
			MakeShared<FString>(PropertyItemList[Index].Value));
		OptionToPropertyItemIndex.Add(*OptionsSource[PropertyItemIndex], PropertyItemIndex);
	}
}

void SPropertyComboBox::OnSelectionChangedInternal( TSharedPtr<FString> InSelectedItem, ESelectInfo::Type SelectInfo )
{
	bool bEnabled = true;

	if (!InSelectedItem.IsValid())
	{
		return;
	}

	if (const int32* PropertyItemIndex = OptionToPropertyItemIndex.Find(*InSelectedItem))
	{
		bEnabled = !PropertyItemList[*PropertyItemIndex].bRestricted;
	}

	if( bEnabled )
	{
		OnSelectionChanged.ExecuteIfBound( InSelectedItem, SelectInfo );
		SetSelectedItem(*InSelectedItem);
	}
}

TSharedRef<SWidget> SPropertyComboBox::OnGenerateComboWidget( TSharedPtr<FString> InComboString )
{
	//Find the corresponding tool tip for this combo entry if any
	const FSlateBrush* Icon = nullptr;
	TSharedPtr<SToolTip> RichToolTip = nullptr;
	bool bEnabled = true;
	if (const int32* PropertyItemIndex = OptionToPropertyItemIndex.Find(*InComboString))
	{
		const FPropertyItem& PropertyItem = PropertyItemList[*PropertyItemIndex];

		Icon = PropertyItem.Icon;
		RichToolTip = PropertyItem.ToolTip;
		bEnabled = !PropertyItem.bRestricted;
	}

	TSharedRef<SWidget> Widget =
		SNew(STextBlock)
		.Text(FText::FromString(*InComboString))
		.Font(Font);

	if (Icon)
	{
		Widget =
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.DesiredSizeOverride(FVector2D(16.0, 16.0))
				.Image(Icon)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(3.0f, 0.0f, 0.0f, 0.0f)
			.VAlign(VAlign_Center)
			[
				Widget
			];
	}

	Widget->SetToolTip(RichToolTip);
	Widget->SetEnabled(bEnabled);

	return Widget;
}

EVisibility SPropertyComboBox::GetSearchVisibility() const
{
	if (ShowSearchForItemCount >= 0 && PropertyItemList.Num() >= ShowSearchForItemCount)
	{
		return EVisibility::Visible;
	}

	return EVisibility::Collapsed;
}

FReply SPropertyComboBox::OnKeyDown( const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent )
{
	const FKey Key = InKeyEvent.GetKey();

	if(Key == EKeys::Up)
	{
		const int32* SelectionIndex = GetSelectedItem() ? OptionToPropertyItemIndex.Find(*GetSelectedItem()) : nullptr;
		if (SelectionIndex != nullptr && *SelectionIndex >= 1)
		{
			// find & select the previous unrestricted item
			for(int32 TestIndex = *SelectionIndex - 1; TestIndex >= 0; TestIndex--)
			{
				if(!PropertyItemList[TestIndex].bRestricted)
				{
					SSearchableComboBox::SetSelectedItem(OptionsSource[TestIndex]);
					break;
				}
			}
		}

		return FReply::Handled();
	}
	else if(Key == EKeys::Down)
	{
		const int32* SelectionIndex = GetSelectedItem() ? OptionToPropertyItemIndex.Find(*GetSelectedItem()) : nullptr;
		if (SelectionIndex == nullptr ? !PropertyItemList.IsEmpty() : *SelectionIndex < PropertyItemList.Num() - 1)
		{
			// find & select the next unrestricted item
			for(int32 TestIndex = SelectionIndex ? *SelectionIndex + 1 : 0; TestIndex < PropertyItemList.Num(); TestIndex++)
			{
				if(!PropertyItemList[TestIndex].bRestricted)
				{
					SSearchableComboBox::SetSelectedItem(OptionsSource[TestIndex]);
					break;
				}
			}
		}

		return FReply::Handled();
	}

	return SSearchableComboBox::OnKeyDown( MyGeometry, InKeyEvent );
}

#undef LOCTEXT_NAMESPACE
