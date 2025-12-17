// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SToolTip.h"

#include "HAL/IConsoleManager.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"

static TAutoConsoleVariable<float> StaticToolTipWrapWidth(
	TEXT( "Slate.ToolTipWrapWidth" ),
	1000.0f,
	TEXT( "Width of Slate tool-tips before we wrap the tool-tip text" ) );

float SToolTip::GetToolTipWrapWidth()
{
	return StaticToolTipWrapWidth.GetValueOnAnyThread();
}

void SToolTip::Construct( const FArguments& InArgs )
{
	TextContent = InArgs._Text;
	bIsInteractive = InArgs._IsInteractive;
	Font = InArgs._Font;
	TextMargin = InArgs._TextMargin;
	TextColor = InArgs._TextColor;
	TextBorderImage = InArgs._TextBorderImage;
	BorderImage = InArgs._BorderImage;
	OnSetInteractiveWindowLocationDelegate = InArgs._OnSetInteractiveWindowLocation;
	
	SetContentWidget(InArgs._Content.Widget);
}

void SToolTip::SetContentWidget(const TSharedRef<SWidget>& InContentWidget)
{
	if (InContentWidget != SNullWidget::NullWidget)
	{
		// Widget content argument takes precedence over the text content.
		WidgetContent = InContentWidget;
	}

	if (const TSharedPtr<SWidget> PinnedWidgetContent = WidgetContent.Pin())
	{
		ToolTipContent = PinnedWidgetContent;
		
		ChildSlot
		[
			SNew(SBorder)
			.BorderImage(BorderImage)
			.Padding(TextMargin)
			[
				ToolTipContent.ToSharedRef()
			]
		];
	}
	else
	{
		ToolTipContent = SNew(STextBlock)
			.Text(TextContent)
			.Font(Font)
			.ColorAndOpacity(TextColor)
			.WrapTextAt_Static(&SToolTip::GetToolTipWrapWidth);

		ChildSlot
		[
			SNew(SBorder)
			.BorderImage(TextBorderImage)
			.Padding(TextMargin)
			[
				ToolTipContent.ToSharedRef()
			]
		];
	}
}

void SToolTip::ResetContentWidget()
{
	WidgetContent.Reset();
	SetContentWidget(SNullWidget::NullWidget);
}

bool SToolTip::IsEmpty() const
{
	return !WidgetContent.IsValid() && TextContent.Get().IsEmpty();
}

bool SToolTip::IsInteractive() const
{
	return bIsInteractive.Get();
}

void SToolTip::OnSetInteractiveWindowLocation(FVector2D& InOutDesiredLocation) const
{
	if (OnSetInteractiveWindowLocationDelegate.IsBound())
	{
		OnSetInteractiveWindowLocationDelegate.Execute(InOutDesiredLocation);
	}
}