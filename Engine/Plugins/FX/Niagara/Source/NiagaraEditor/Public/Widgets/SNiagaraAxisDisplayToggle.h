// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Framework/SlateDelegates.h"
#include "Styling/SlateColor.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

/** Small button that switches a vector value between the editor axis display (e.g. Left/Up/Forward) and its stored components. */
class SNiagaraAxisDisplayToggle : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraAxisDisplayToggle) { }
		SLATE_ATTRIBUTE(bool, ShowAsStored)
		SLATE_EVENT(FOnClicked, OnClicked)
	SLATE_END_ARGS();

	NIAGARAEDITOR_API void Construct(const FArguments& InArgs);

private:
	FText GetLabelText() const;
	FText GetLabelToolTipText() const;
	FSlateColor GetLabelColor() const;

	TAttribute<bool> ShowAsStored;
};
