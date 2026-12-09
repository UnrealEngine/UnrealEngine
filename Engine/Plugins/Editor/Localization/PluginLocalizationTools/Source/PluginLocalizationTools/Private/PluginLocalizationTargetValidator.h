// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditorValidatorBase.h"

#include "PluginLocalizationTargetValidator.generated.h"

/**
 * Data Validation version of the PIE check: warns when an asset has localizable text but the plugin
 * that owns it has no localization targets. Off unless bEnableDataValidator is set in Project Settings > Plugins > Plugin Localization Tools.
 * Validation can be further enabled/disabled using the console variable PluginLocalization.AllowPluginLocalization.
 */
UCLASS()
class UPluginLocalizationTargetValidator : public UEditorValidatorBase
{
	GENERATED_BODY()

public:
	virtual bool IsEnabled() const override;
	virtual void PostAssetValidation(TArray<TSharedRef<FTokenizedMessage>>& OutMessages) override;

protected:
	virtual bool CanValidateAsset_Implementation(const FAssetData& InAssetData, UObject* InObject, FDataValidationContext& InContext) const override;
	virtual EDataValidationResult ValidateLoadedAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& Context) override;

private:
	TSet<FString> PluginsTested;
	TSet<FName> PluginMountPointsTested;
};
