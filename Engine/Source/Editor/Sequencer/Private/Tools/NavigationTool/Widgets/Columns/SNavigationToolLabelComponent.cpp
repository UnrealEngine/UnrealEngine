// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNavigationToolLabelComponent.h"
#include "Fonts/SlateFontInfo.h"
#include "Styling/CoreStyle.h"
#include "Tools/NavigationTool/Items/NavigationToolComponent.h"

#define LOCTEXT_NAMESPACE "SNavigationToolLabelComponent"

namespace UE::Sequencer::NavigationTool
{

void SNavigationToolLabelComponent::Construct(const FArguments& InArgs
	, const TSharedRef<FNavigationToolComponent>& InItem
	, const TSharedRef<SNavigationToolTreeRow>& InRowWidget)
{
	SNavigationToolLabelItem::Construct(SNavigationToolLabelItem::FArguments(), InItem, InRowWidget);
}

const FInlineEditableTextBlockStyle* SNavigationToolLabelComponent::GetTextBlockStyle() const
{
	static FInlineEditableTextBlockStyle Style = *SNavigationToolLabelItem::GetTextBlockStyle();
	static bool bFontSet = false;

	if (!bFontSet)
	{
		Style.TextStyle.Font = FSlateFontInfo(FCoreStyle::GetDefaultFont(), 10, TEXT("Italic"));
		bFontSet = true;
	}

	return &Style;
}

}

#undef LOCTEXT_NAMESPACE
