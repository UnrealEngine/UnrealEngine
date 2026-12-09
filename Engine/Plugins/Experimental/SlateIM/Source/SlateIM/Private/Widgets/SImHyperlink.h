// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
