// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialEdit/Widgets/STextureSelectionComboBox.h"

// Engine
#include "Engine/Texture2D.h"

// SlateCore
#include "Input/Reply.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateTypes.h"

// Slate
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "STextureSelectionComboBox"

namespace
{
	/** Edge length, in Slate units, of a thumbnail in the collapsed button. */
	static constexpr float ButtonThumbnailSize = 64.0f;

	/** Edge length, in Slate units, of a thumbnail in the expanded option grid. */
	static constexpr float MenuThumbnailSize = 128.0f;
}

void STextureSelectionComboBox::Construct(const FArguments& InArgs, TConstArrayView<TStrongObjectPtr<UTexture2D>> InThumbnails, TConstArrayView<FText> InOptionLabels)
{
	SelectedIndex = InArgs._SelectedIndex;
	OnSelectionChanged = InArgs._OnSelectionChanged;
	NumColumns = FMath::Max(InArgs._NumColumns, 1);
	OptionLabels.Append(InOptionLabels);

	Thumbnails.Append(InThumbnails);

	ThumbnailBrushes.Reserve(Thumbnails.Num());
	for (const TStrongObjectPtr<UTexture2D>& Thumbnail : Thumbnails)
	{
		FSlateBrush Brush;
		if (Thumbnail)
		{
			Brush.SetResourceObject(Thumbnail.Get());
			Brush.SetImageSize(FVector2f(MenuThumbnailSize, MenuThumbnailSize));
		}
		ThumbnailBrushes.Add(Brush);
	}

	ChildSlot
	[
		SAssignNew(ComboButton, SComboButton)
		.OnGetMenuContent(this, &STextureSelectionComboBox::BuildMenuContent)
		.ContentPadding(FMargin(2.0f))
		.ToolTipText_Lambda([this]() { return GetLabelForIndex(SelectedIndex.Get(0)); })
		.ButtonContent()
		[
			SNew(SBox)
			.WidthOverride(ButtonThumbnailSize)
			.HeightOverride(ButtonThumbnailSize)
			[
				SNew(SOverlay)
				+ SOverlay::Slot()
				[
					SNew(SImage)
					.Image(this, &STextureSelectionComboBox::GetSelectedBrush)
				]
				+ SOverlay::Slot()
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text_Lambda([this]()
					{
						return GetLabelForIndex(SelectedIndex.Get(0));
					})
					.Visibility_Lambda([this]()
					{
						const int32 Index = SelectedIndex.Get(0);
						return Thumbnails.IsValidIndex(Index) && !Thumbnails[Index].IsValid()
							? EVisibility::HitTestInvisible : EVisibility::Collapsed;
					})
					.Justification(ETextJustify::Center)
					.WrapTextAt(ButtonThumbnailSize)
				]
			]
		]
	];
}

TSharedRef<SWidget> STextureSelectionComboBox::BuildMenuContent()
{
	const TSharedRef<SUniformGridPanel> GridPanel =
		SNew(SUniformGridPanel)
		.SlotPadding(FMargin(4.0f));

	for (int32 Index = 0; Index < ThumbnailBrushes.Num(); ++Index)
	{
		const int32 Column = Index % NumColumns;
		const int32 Row = Index / NumColumns;

		GridPanel->AddSlot(Column, Row)
		[
			SNew(SButton)
			.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("SimpleButton"))
			.ToolTipText(GetLabelForIndex(Index))
			.OnClicked_Lambda([this, Index]()
			{
				OnSelectionChanged.ExecuteIfBound(Index);
				if (ComboButton.IsValid())
				{
					ComboButton->SetIsOpen(false);
				}
				return FReply::Handled();
			})
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("PlainBorder"))
				.BorderBackgroundColor_Lambda([this, Index]() -> FSlateColor
				{
					return SelectedIndex.Get(0) == Index
						? FAppStyle::GetSlateColor("SelectionColor")
						: FSlateColor(FLinearColor::Transparent);
				})
				.Padding(2.0f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SBox)
						.WidthOverride(MenuThumbnailSize)
						.HeightOverride(MenuThumbnailSize)
						[
							SNew(SImage)
							.Image(GetBrushForIndex(Index))
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 4.0f, 0.0f, 0.0f)
					[
						SNew(STextBlock)
						.Text(GetLabelForIndex(Index))
						.Justification(ETextJustify::Center)
						.WrapTextAt(MenuThumbnailSize)
					]
				]
			]
		];
	}

	return SNew(SBox)
		.Padding(FMargin(4.0f))
		[
			GridPanel
		];
}

const FSlateBrush* STextureSelectionComboBox::GetBrushForIndex(int32 InIndex) const
{
	return ThumbnailBrushes.IsValidIndex(InIndex) ? &ThumbnailBrushes[InIndex] : FAppStyle::GetNoBrush();
}

const FSlateBrush* STextureSelectionComboBox::GetSelectedBrush() const
{
	return GetBrushForIndex(SelectedIndex.Get(0));
}

FText STextureSelectionComboBox::GetLabelForIndex(int32 InIndex) const
{
	return OptionLabels.IsValidIndex(InIndex) ? OptionLabels[InIndex] : FText::GetEmpty();
}

#undef LOCTEXT_NAMESPACE
