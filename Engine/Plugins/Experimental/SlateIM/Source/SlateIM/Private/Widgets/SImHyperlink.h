// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/Input/SHyperlink.h"

class STextBlock;

class SImHyperlink : public SHyperlink
{
	SLATE_DECLARE_WIDGET(SImHyperlink, SHyperlink)

public:
	SLATE_BEGIN_ARGS(SImHyperlink) {}
		SLATE_EVENT(FSimpleDelegate, OnNavigate)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	void SetText(const FStringView& InText);
	void SetHyperlinkStyle(const FHyperlinkStyle* InStyle);

private:
	TSharedPtr<STextBlock> TextBox;
};
