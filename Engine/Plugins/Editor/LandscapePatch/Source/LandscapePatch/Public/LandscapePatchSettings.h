// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/DeveloperSettings.h"

#include "LandscapePatchSettings.generated.h"

/**
 * Project settings for landscape patches.
 *
 * This object intentionally disables auto registration: rather than getting its own page in the
 * project settings, its properties are injected onto the existing "Landscape" settings page via a
 * detail customization in the LandscapePatchEditorOnly module. This keeps related landscape settings
 * grouped together without the Landscape runtime module having to depend on the landscape patch plugin.
 */
UCLASS(config = Engine, defaultconfig, meta = (DisplayName = "Landscape Patches"), MinimalAPI)
class ULandscapePatchSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	/** Returns true if landscape patch edit layer updates should be debounced. */
	bool IsLandscapePatchDebounceEnabled() const { return bEnableLandscapePatchDebounce; }

#if WITH_EDITOR
	// Disable auto registration of the config UI because we use a specific detail customization to add
	// these properties to the Landscape settings page instead.
	virtual bool SupportsAutoRegistration() const override { return false; }
#endif

public:
	/**
	 * When enabled, landscape patch edit layer updates are delayed using the Landscape Edit Layer Update Delay
	 * (see the Landscape settings). Disable to update the landscape patch on every tick instead.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Edit Delay", meta = (DisplayName = "Delay Landscape Patch Updates"))
	bool bEnableLandscapePatchDebounce = true;
};
