// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/EditableTextBox.h"

#include "GameSettingSearchBox.generated.h"

#define UE_API GAMESETTINGS_API

/**
 * A search bar for filtering the settings shown on a game setting screen.
 *
 * Add one named Settings_SearchBox to a UGameSettingScreen derived widget and the screen
 * automatically filters the visible settings by name and description as the user types.
 * Pressing escape while the box has text clears the current search.
 */
UCLASS(MinimalAPI, meta = (Category = "Settings"))
class UGameSettingSearchBox : public UEditableTextBox
{
	GENERATED_BODY()

public:
	UE_API UGameSettingSearchBox(const FObjectInitializer& ObjectInitializer);

	/** Clears the search text, notifying anything bound to OnTextChanged. */
	UFUNCTION(BlueprintCallable, Category = "Widget")
	UE_API void ClearSearch();

protected:
	//~ Begin UWidget interface
	UE_API virtual TSharedRef<SWidget> RebuildWidget() override;
	//~ End UWidget interface

private:
	FReply HandleKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent);
};

#undef UE_API
