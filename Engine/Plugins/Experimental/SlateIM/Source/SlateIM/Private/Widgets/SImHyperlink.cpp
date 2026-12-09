// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SImHyperlink.h"

#include "Styling/CoreStyle.h"
#include "Widgets/Text/STextBlock.h"

SLATE_IMPLEMENT_WIDGET(SImHyperlink)

void SImHyperlink::PrivateRegisterAttributes(FSlateAttributeInitializer& AttributeInitializer)
{
}

void SImHyperlink::Construct(const FArguments& InArgs)
{
	const FHyperlinkStyle& DefaultStyle = FCoreStyle::Get().GetWidgetStyle<FHyperlinkStyle>("Hyperlink");

	TextBox = SNew(STextBlock)
		.TextStyle(&DefaultStyle.TextStyle);

	SHyperlink::FArguments Args;
	Args
		.Style(&DefaultStyle)
		.OnNavigate(InArgs._OnNavigate)
		.Text(FText::GetEmpty());

	SHyperlink::Construct(Args);

	// Replace the auto-created text block with our retained one so SetText works on subsequent frames.
	this->ChildSlot
	[
		TextBox.ToSharedRef()
	];
}

void SImHyperlink::SetText(const FStringView& InText)
{
	TextBox->SetText(FText::FromStringView(InText));
}

void SImHyperlink::SetHyperlinkStyle(const FHyperlinkStyle* InStyle)
{
	// A null style means no override, so a previous override is replaced by the default rather than kept
	const FHyperlinkStyle& HyperlinkStyle = InStyle != nullptr ? *InStyle : FCoreStyle::Get().GetWidgetStyle<FHyperlinkStyle>("Hyperlink");
	TextBox->SetTextStyle(&HyperlinkStyle.TextStyle);
	SetButtonStyle(&HyperlinkStyle.UnderlineStyle);
	SetContentPadding(HyperlinkStyle.Padding);
}
