// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/Misc/GameSettingSearchBox.h"

#include "Framework/SlateDelegates.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Widgets/Input/SEditableTextBox.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameSettingSearchBox)

#define LOCTEXT_NAMESPACE "GameSetting"

UGameSettingSearchBox::UGameSettingSearchBox(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SetHintText(LOCTEXT("SettingSearchBoxHint", "Search Settings"));
}

void UGameSettingSearchBox::ClearSearch()
{
	if (!GetText().IsEmpty())
	{
		// SetText doesn't broadcast OnTextChanged for programmatic changes, but anything listening for
		// search text (like the owning setting screen) needs to know the search was cleared.
		SetText(FText::GetEmpty());
		OnTextChanged.Broadcast(FText::GetEmpty());
	}
}

TSharedRef<SWidget> UGameSettingSearchBox::RebuildWidget()
{
	TSharedRef<SWidget> Widget = Super::RebuildWidget();

	// Intercept escape so it clears the active search rather than reverting or ending text entry.
	MyEditableTextBlock->SetOnKeyDownHandler(FOnKeyDown::CreateUObject(this, &UGameSettingSearchBox::HandleKeyDown));

	return Widget;
}

FReply UGameSettingSearchBox::HandleKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey() == EKeys::Escape && !GetText().IsEmpty())
	{
		ClearSearch();
		return FReply::Handled();
	}

	return FReply::Unhandled();
}

#undef LOCTEXT_NAMESPACE
