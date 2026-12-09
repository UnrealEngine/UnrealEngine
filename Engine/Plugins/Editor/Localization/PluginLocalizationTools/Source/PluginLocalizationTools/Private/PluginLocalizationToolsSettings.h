// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/DeveloperSettings.h"

#include "PluginLocalizationToolsSettings.generated.h"

/** Project-wide settings, shown under Project Settings > Plugins > Plugin Localization Tools. */
UCLASS(Config = Editor, DefaultConfig, meta = (DisplayName = "Plugin Localization Tools"))
class UPluginLocalizationToolsSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	virtual FName GetCategoryName() const override
	{
		return TEXT("Plugins"); 
	}

	/** 
	* A list of paths (each a subdirectory of the project path) where each plugin that is in one of their subdirectories must have a localization target(s).
	* An empty array means that ALL plugins should potentialy have a localization target.
	* ex. /Plugins/GameFeatures
	*/
	UPROPERTY(Config, EditAnywhere, Category = "Data Validation")
	TArray<FString> ForceLocalizationRootPaths;

	/** Run the same check as part of Data Validation (Save or PreSubmit validation). */
	UPROPERTY(Config, EditAnywhere, Category = "Data Validation")
	bool bEnableDataValidator = false;

	/** Validation failure for Plugins/Game Feature Plugins should beI wan t treated as an error, not a warning. */
	UPROPERTY(Config, EditAnywhere, Category = "Data Validation")
	bool bValidationMustFail = false;

	/** Include engine plugins in the check. Off by default: engine plugins are usually localized by the engine's own targets. */
	UPROPERTY(Config, EditAnywhere, Category = "Detection")
	bool bIncludeEnginePlugins = false;

	/** Include only game feature plugins in the check. On by default. */
	UPROPERTY(Config, EditAnywhere, Category = "Detection")
	bool bUseGameFeaturePluginsOnly = true;

	/**
	 * Scan FText properties on every checked package instead of relying on the flag written at save time.
	 * Dirty packages are always scanned. Slower.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Detection")
	bool bDeepScan = false;
};
