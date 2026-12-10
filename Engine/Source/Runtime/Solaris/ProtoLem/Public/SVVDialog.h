// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Widgets/SCompoundWidget.h"

enum class EButtons : uint8_t
{
	None       = 1 << 0,
	Yes        = 1 << 1,
	No         = 1 << 2,
	YesAll     = 1 << 3,
	NoAll      = 1 << 4,
	Ok         = 1 << 5,
	Cancel     = 1 << 6,
	Retry      = 1 << 7
};
ENUM_CLASS_FLAGS(EButtons);

class SVVDialog : public SCompoundWidget
{
public:
	static EButtons ShowModal(const FText& Message, const EButtons ButtonsToShow, const FText& WindowTitle, TSharedPtr<SWidget> ParentWidget);
	
	SLATE_BEGIN_ARGS(SVVDialog) {}
	SLATE_ARGUMENT(TSharedPtr<SWindow>, ParentWindow)
	SLATE_ARGUMENT(FText, Message)
	SLATE_ARGUMENT(EButtons, ButtonsToShow)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	
private:
	EButtons GetChoice();
	FReply OnClickedCallback(const EButtons InChoice);
	TSharedPtr<SWindow> ParentWindow;
	FText Message;
	EButtons Choice;
};
