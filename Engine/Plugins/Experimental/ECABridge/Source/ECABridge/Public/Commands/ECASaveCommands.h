// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Commands/ECACommand.h"

/**
 * Check if an asset has unsaved modifications
 */
class FECACommand_IsAssetDirty : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("is_asset_dirty"); }
	virtual FString GetDescription() const override { return TEXT("Check if an asset has unsaved modifications"); }
	virtual FString GetCategory() const override { return TEXT("Asset"); }
	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("asset_path"), TEXT("string"), TEXT("Path to the asset (e.g. /Game/UI/MyWidget)"), true }
		};
	}
	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;
};

/**
 * Save a single asset to disk
 */
class FECACommand_SaveAsset : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("save_asset"); }
	virtual FString GetDescription() const override { return TEXT("Save a single asset to disk by path"); }
	virtual FString GetCategory() const override { return TEXT("Asset"); }
	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("asset_path"), TEXT("string"), TEXT("Path to the asset to save (e.g. /Game/UI/MyWidget)"), true }
		};
	}
	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;
};

/**
 * Save all dirty (modified) packages to disk
 */
class FECACommand_SaveAllDirty : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("save_all_dirty"); }
	virtual FString GetDescription() const override { return TEXT("Save all modified assets to disk. Pass validate:true to also run UE Data Validation on each saved asset and surface any validator errors in the result."); }
	virtual FString GetCategory() const override { return TEXT("Asset"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("validate"), TEXT("boolean"), TEXT("If true, run UE Data Validation on all saved assets after saving (same checks as Asset Check panel). Errors appear in 'validation_errors', warnings in 'validation_warnings' in the result."), false },
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;
};

/**
 * Compile a Blueprint and save it to disk in one operation
 */
class FECACommand_SaveAndCompileBlueprint : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("save_and_compile_blueprint"); }
	virtual FString GetDescription() const override { return TEXT("Compile a Blueprint and save it to disk in one operation"); }
	virtual FString GetCategory() const override { return TEXT("Blueprint"); }
	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("blueprint_path"), TEXT("string"), TEXT("Path to the Blueprint to compile and save"), true }
		};
	}
	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;
};
