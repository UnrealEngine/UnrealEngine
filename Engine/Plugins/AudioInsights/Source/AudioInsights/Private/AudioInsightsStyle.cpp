// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioInsightsStyle.h"

#include "Widgets/Images/SImage.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::Audio::Insights
{
	FSlateStyle& FSlateStyle::Get()
	{
		static FSlateStyle InsightsStyle;
		return InsightsStyle;
	}

	TSharedRef<SBox> FSlateStyle::CreateButtonContentWidget(const FName& IconName /*= FName()*/, const FText& Label /*= FText::GetEmpty()*/, const FName& TextStyle /*= TEXT("ButtonText")*/, const float HeightOverride /*= 16.0f*/) const
	{
		TSharedRef<SHorizontalBox> ButtonContainerWidget = SNew(SHorizontalBox);

		// Button icon (optional)
		if (!IconName.IsNone())
		{
			ButtonContainerWidget->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(FSlateStyle::Get().GetBrush(IconName))
			];
		}

		// Button text (optional)
		if (!Label.IsEmpty())
		{
			const float LeftPadding = IconName.IsNone() ? 0.0f : 4.0f;

			ButtonContainerWidget->AddSlot()
				.VAlign(VAlign_Center)
				.Padding(LeftPadding, 0.0f, 0.0f, 0.0f)
				.AutoWidth()
				[
					SNew(STextBlock)
					.TextStyle(&FSlateStyle::Get().GetWidgetStyle<FTextBlockStyle>(TextStyle))
					.Justification(ETextJustify::Center)
					.Text(Label)
				];
		}

		return SNew(SBox)
		.HeightOverride(HeightOverride)
		[
			ButtonContainerWidget
		];
	};

	TSharedRef<SBox> FSlateStyle::CreateToggleButtonContent(const FName& IconName, const FName& TextStyle, TFunction<FSlateColor()> ColorFunction, TFunction<FText()> TextFunction, const float HeightOverride /*= 16.0f*/) const
	{
		TSharedRef<SHorizontalBox> ButtonContainerWidget = SNew(SHorizontalBox);

		if (!IconName.IsNone())
		{
			ButtonContainerWidget->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SImage)
				.ColorAndOpacity_Lambda([ColorFunction]()
				{ 
					return ColorFunction();
				})
				.Image(FSlateStyle::Get().GetBrush(IconName))
			];
		}

		const float LeftPadding = IconName.IsNone() ? 0.0f : 4.0f;

		ButtonContainerWidget->AddSlot()
		.VAlign(VAlign_Center)
		.Padding(LeftPadding, 0.0f, 0.0f, 0.0f)
		.AutoWidth()
		[
			SNew(STextBlock)
			.TextStyle(&FSlateStyle::Get().GetWidgetStyle<FTextBlockStyle>(TextStyle))
			.Justification(ETextJustify::Center)
			.Text_Lambda([TextFunction]()
			{ 
				return TextFunction();
			})
			.ColorAndOpacity_Lambda([ColorFunction]()
			{
				return ColorFunction();
			})
		];

		return SNew(SBox)
		.HeightOverride(HeightOverride)
		[
			ButtonContainerWidget
		];
	};
}
