// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "PlayCheckSessionTypes.h"
#include "PlayCheckSessionPreset.generated.h"

/**
 * A person's own PlayCheck layout for a plain Play: each client's render mode and floating-window rect,
 * applied as its window is created whenever Play starts without StartSession. Stored per user and per project
 * (EditorPerProjectUserSettings), off until someone saves one with `playcheck.preset save`; `playcheck.preset clear`
 * turns it off again and `playcheck.preset show` logs it. Nothing is applied on Play while bApplyOnPlay is false.
 */
UCLASS(MinimalAPI, config = EditorPerProjectUserSettings, meta = (DisplayName = "PlayCheck Session Preset"))
class UPlayCheckSessionPreset : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	/** Apply Clients to every plain Play session. Off by default; `playcheck.preset save` turns it on. */
	UPROPERTY(config, EditAnywhere, Category = "PlayCheck")
	bool bApplyOnPlay = false;

	/** Each client's setup, by the number its PIE window title shows. A client without one renders Full with the engine's placement. */
	UPROPERTY(config, EditAnywhere, Category = "PlayCheck")
	TArray<FPlayCheckSessionClient> Clients;

	// Editor Preferences, beside the other per-user settings, not Project Settings.
	virtual FName GetContainerName() const override { return TEXT("Editor"); }
	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }
};
